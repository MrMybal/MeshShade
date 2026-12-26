// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/photo.hpp"
#include "meshshade/surface.hpp"
#include "dense.hpp"
#include "parallel.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <numbers>
#include <tuple>

namespace meshshade {
namespace {
using cymcp::Error;
using cymcp::Json;
using glm::dmat3;
using glm::dvec2;
using glm::dvec3;
using glm::vec3;

// The three turns, and their derivatives when one of the angles is asked for.
dmat3 turn(double pitch, double yaw, double roll, int derivative = -1) {
    const auto pair = [&](double angle, bool derived) {
        return derived ? std::array{-std::sin(angle), std::cos(angle), 0.} : std::array{std::cos(angle), std::sin(angle), 1.};
    };
    const auto [cx, sx, ox] = pair(pitch, derivative == 0);
    const auto [cz, sz, oz] = pair(yaw, derivative == 1);
    const auto [cy, sy, oy] = pair(roll, derivative == 2);
    // glm lists columns.
    const dmat3 z(cz, sz, 0, -sz, cz, 0, 0, 0, oz), x(ox, 0, 0, 0, cx, sx, 0, -sx, cx), y(cy, 0, -sy, 0, oy, 0, sy, 0, cy);
    return y * x * z;
}

dvec3 vec3_from(const Json& value) {
    if (!value.is_array() || value.size() != 3) throw Error("PhotoFile", "Expected three coordinates");
    dvec3 v;
    for (int i = 0; i < 3; ++i) {
        v[i] = value[i].get<double>();
        if (!std::isfinite(v[i]) || std::abs(v[i]) > 1e9) throw Error("PhotoFile", "Coordinate out of range");
    }
    return v;
}
// The tools count 128 characters, which take up to four bytes each.
constexpr std::size_t max_name_bytes = 512;

dvec2 pixel_from(const Json& value, double limit = 1e6) {
    if (!value.is_array() || value.size() != 2) throw Error("PhotoFile", "Expected a pixel");
    const dvec2 v(value[0].get<double>(), value[1].get<double>());
    if (!std::isfinite(v.x + v.y) || std::max(std::abs(v.x), std::abs(v.y)) > limit) throw Error("PhotoFile", "Pixel out of range");
    return v;
}
double number_in(const Json& entry, const char* key, double fallback, double low, double high) {
    const double value = entry.contains(key) ? entry.at(key).get<double>() : fallback;
    if (!(value >= low && value <= high)) throw Error("PhotoFile", std::string("Out of range: ") + key);
    return value;
}
std::string text_in(const Json& entry, const char* key, std::size_t limit) {
    auto value = entry.at(key).get<std::string>();
    if (value.empty() || value.size() > limit) throw Error("PhotoFile", std::string("Invalid ") + key);
    return value;
}
Json pixel(dvec2 v) { return {v.x, v.y}; }

constexpr std::array<std::pair<const char*, dvec2>, 4> sides{{{"left", {-1, 0}}, {"right", {1, 0}}, {"up", {0, -1}}, {"down", {0, 1}}}};

// Best turn, scale and centre when the perspective is ignored. Empty when the landmarks do not span the three directions.
std::optional<PhotoCamera> affine_guess(std::span<const dvec3> points, std::span<const dvec2> pixels, PhotoCamera camera) {
    dvec3 middle(0);
    dvec2 centre(0);
    for (std::size_t i = 0; i < points.size(); ++i) middle += points[i], centre += pixels[i];
    middle /= double(points.size());
    centre /= double(points.size());
    dmat3 spread(0);
    dvec3 right(0), up(0);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto p = points[i] - middle;
        const auto y = pixels[i] - centre;
        spread += glm::outerProduct(p, p);
        right += p * y.x;
        up -= p * y.y;
    }
    const double size = spread[0][0] + spread[1][1] + spread[2][2];
    if (!(size > 0) || glm::determinant(spread) < 1e-6 * size * size * size) return {};
    const auto inverse = glm::inverse(spread);
    right = inverse * right;
    up = inverse * up;
    const double a = glm::length(right), b = glm::length(up);
    if (!(a > 0) || !(b > 0)) return {};
    // Share the error of the right angle between both directions.
    auto x = right / a, z = up / b;
    const auto sum = glm::normalize(x + z), difference = glm::normalize(x - z);
    x = (sum + difference) * std::numbers::sqrt2 / 2.;
    z = (sum - difference) * std::numbers::sqrt2 / 2.;
    const auto y = glm::cross(z, x);
    if (!std::isfinite(x.x + z.x)) return {};
    camera.scale = (a + b) / 2;
    camera.pitch = std::asin(std::clamp(-y.z, -1., 1.));
    camera.yaw = std::atan2(y.x, y.y);
    camera.roll = std::atan2(x.z, z.z);
    camera.centre = centre - camera.scale * dvec2(glm::dot(x, middle), -glm::dot(z, middle));
    return camera;
}
} // namespace

dmat3 photo_rotation(const PhotoCamera& camera) { return turn(camera.pitch, camera.yaw, camera.roll); }

PhotoProjection::PhotoProjection(const PhotoSet& set, const PhotoCamera& camera)
    : set_{set.origin, set.pivot, set.front_y, {}}, camera_(camera), rotation_(photo_rotation(camera)) {}

ScreenPoint PhotoProjection::project(dvec3 q) const {
    const auto r = rotation_ * q;
    const double depth = camera_.distance - r.y;
    if (!(depth > 1e-3)) return dvec3(std::numeric_limits<double>::quiet_NaN());
    const double k = camera_.scale * camera_.distance / depth;
    return {camera_.centre.x + k * r.x, camera_.centre.y - k * r.z, 1 / depth};
}

std::array<dvec3, 2> PhotoProjection::derivative(vec3 point) const {
    const auto r = rotation_ * set_.to_photo(point);
    const double near = 1 / (camera_.distance - r.y), k = camera_.scale * camera_.distance * near;
    const auto rows = glm::transpose(rotation_);
    const auto dk = rows[1] * k * near;
    auto u = k * rows[0] + r.x * dk, v = -(k * rows[2] + r.z * dk);
    if (!set_.front_y) u.y = -u.y, v.y = -v.y;
    return {u * 100., v * 100.};
}

std::vector<ScreenPoint> PhotoProjection::all(const Mesh& mesh) const {
    std::vector<ScreenPoint> result(mesh.vertices.size());
    parallel_blocks(result.size(), 4096, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) result[i] = (*this)(mesh.vertices[i].position);
    });
    return result;
}

glm::mat4 photo_clip(const PhotoSet& set, const PhotoCamera& camera, std::array<double, 4> window) {
    const double width = window[2] - window[0], height = window[3] - window[1], focal = camera.scale * camera.distance;
    constexpr double near = .02, far = 1500;
    // Rows over x, y, z and one, in metres.
    const auto rows = glm::transpose(photo_rotation(camera));
    const auto start = photo_rotation(camera) * ((set.origin.value_or(dvec3(0)) + set.pivot) * .01);
    const auto row = [&](int i) { return glm::dvec4(rows[i].x, set.front_y ? rows[i].y : -rows[i].y, rows[i].z, -start[i]); };
    const auto depth = glm::dvec4(0, 0, 0, camera.distance * .01) - row(1);
    const std::array<glm::dvec4, 4> clip{
        2 * focal / width * row(0) + (2 * (camera.centre.x - window[0]) / width - 1) * depth,
        -2 * focal / height * row(2) + (2 * (camera.centre.y - window[1]) / height - 1) * depth,
        -near / (far - near) * depth + glm::dvec4(0, 0, 0, near * far / (far - near)), depth};
    glm::mat4 result;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) result[j][i] = static_cast<float>(clip[i][j]);
    return result;
}

vec3 photo_eye(const PhotoSet& set, const PhotoCamera& camera) {
    return vec3(set.to_model(glm::transpose(photo_rotation(camera))[1] * camera.distance));
}

vec3 anchor_position(const Mesh& mesh, const SurfaceAnchor& anchor) {
    vec3 result(0);
    for (int k = 0; k < 3; ++k) if (anchor.weights[k] != 0) result += anchor.weights[k] * mesh.vertices.at(anchor.vertices[k]).position;
    return result;
}

std::vector<LandmarkError> landmark_errors(const PhotoSet& set, const PhotoView& view, const Mesh& mesh) {
    const PhotoProjection projection(set, view.camera);
    std::vector<LandmarkError> result;
    for (const auto& mark : view.landmarks) {
        const auto p = projection(anchor_position(mesh, mark.point));
        result.push_back({mark.name, glm::length(dvec2(p) - mark.pixel) / view.camera.scale * 10, dvec2(p)});
    }
    return result;
}

double rms(std::span<const LandmarkError> errors) {
    double sum = 0;
    for (const auto& e : errors) sum += e.mm * e.mm;
    return errors.empty() ? 0 : std::sqrt(sum / double(errors.size()));
}

std::vector<double> solve_photos(PhotoSet& set, std::span<const std::size_t> chosen, const Mesh& mesh,
                                 std::span<const MorphTarget* const> identity, double pull,
                                 const cymcp::Cancellation& cancellation) {
    if (chosen.empty()) throw Error("Photo", "Choose at least one photo");
    if (!set.origin) {
        dvec3 sum(0);
        std::size_t count = 0;
        PhotoSet plain = set;
        plain.pivot = {};
        for (const auto i : chosen) for (const auto& mark : set.views[i].landmarks) sum += plain.to_photo(anchor_position(mesh, mark.point)), ++count;
        if (count) set.origin = sum / double(count) - set.pivot;
    }
    struct Mark { std::size_t view; dvec3 point; dvec2 pixel; double weight; std::vector<dvec3> moves; };
    std::vector<Mark> marks;
    std::vector<PhotoCamera> cameras;
    std::vector<double> size;
    const auto shapes = identity.size();
    for (std::size_t v = 0; v < chosen.size(); ++v) {
        const auto& view = set.views[chosen[v]];
        if (view.landmarks.size() < 4) throw Error("Photo", view.name + " needs at least four landmarks, better twenty");
        std::vector<dvec3> points;
        std::vector<dvec2> pixels;
        for (const auto& mark : view.landmarks) {
            points.push_back(set.to_photo(anchor_position(mesh, mark.point)));
            pixels.push_back(mark.pixel);
            Mark row{v, points.back(), mark.pixel, mark.weight, std::vector<dvec3>(shapes)};
            for (std::size_t s = 0; s < shapes; ++s) for (int k = 0; k < 3; ++k) {
                const auto& deltas = *identity[s]->deltas;
                const auto d = std::ranges::lower_bound(deltas, mark.point.vertices[k], {}, &MorphDelta::vertex);
                if (d == deltas.end() || d->vertex != mark.point.vertices[k]) continue;
                const auto move = dvec3(d->position) * double(mark.point.weights[k]) * 100.;
                row.moves[s] += dvec3(move.x, set.front_y ? move.y : -move.y, move.z);
            }
            marks.push_back(std::move(row));
        }
        // Start from the closed form without perspective, or from the expected direction when it fits better.
        const auto start = [&](PhotoCamera camera) {
            dvec3 middle(0);
            dvec2 centre(0);
            for (std::size_t i = 0; i < points.size(); ++i) middle += points[i], centre += pixels[i];
            middle /= double(points.size());
            centre /= double(points.size());
            const auto m = photo_rotation(camera);
            double across = 0, square = 0;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const auto r = m * (points[i] - middle);
                const dvec2 flat(r.x, -r.z);
                across += glm::dot(flat, pixels[i] - centre);
                square += glm::dot(flat, flat);
            }
            camera.scale = std::max(1e-3, across / std::max(square, 1e-9));
            const auto r = m * middle;
            camera.centre = centre - camera.scale * dvec2(r.x, -r.z);
            return camera;
        };
        PhotoCamera camera;
        camera.distance = view.expected_distance;
        const auto cost = [&](const PhotoCamera& c) {
            const PhotoProjection projection(set, c);
            double sum = 0;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const auto p = projection.project(points[i]);
                sum += std::isfinite(p.z) ? glm::dot(dvec2(p) - pixels[i], dvec2(p) - pixels[i]) : 1e12;
            }
            return sum;
        };
        const auto guess = affine_guess(points, pixels, camera);
        if (view.expected_yaw) {
            camera.yaw = *view.expected_yaw;
            camera = start(camera);
            // A free guess may turn the head around. It only helps near the expected direction.
            if (guess && std::abs(std::remainder(guess->yaw - *view.expected_yaw, 2 * std::numbers::pi)) < .6 && cost(*guess) < cost(camera))
                camera = *guess;
        } else if (guess) camera = *guess;
        else {
            auto best = start(camera);
            for (int k = 1; k < 24; ++k) {
                camera.yaw = k * std::numbers::pi / 12;
                if (const auto other = start(camera); cost(other) < cost(best)) best = other;
            }
            camera = best;
        }
        cameras.push_back(camera);
        size.push_back(camera.scale);
    }
    // Seven unknowns a view: pitch, yaw, roll, scale, centre, inverse distance per metre. Then one weight a shape.
    // The distance stays below 10 km, the longest one a project can hold.
    const auto n = 7 * chosen.size() + shapes;
    std::vector<double> x(n);
    for (std::size_t v = 0; v < cameras.size(); ++v) {
        const auto& c = cameras[v];
        const std::array values{c.pitch, c.yaw, c.roll, c.scale, c.centre.x, c.centre.y, 100 / c.distance};
        std::ranges::copy(values, x.begin() + std::ptrdiff_t(7 * v));
    }
    const auto yaw_start = [&](std::size_t v) { return set.views[chosen[v]].expected_yaw.value_or(cameras[v].yaw); };
    // Returns the cost, and adds to the normal equations when they are given.
    const auto evaluate = [&](const std::vector<double>& at, DenseSystem* system) {
        double total = 0;
        std::vector<double> row(n);
        const auto add = [&](double residual, double weight, std::span<const std::size_t> used) {
            total += weight * residual * residual;
            if (system) system->add(row, residual, weight, used);
        };
        std::vector<std::array<dmat3, 4>> turns;
        for (std::size_t v = 0; v < chosen.size(); ++v) {
            const auto* c = at.data() + 7 * v;
            if (!(c[3] > 0) || !(c[6] >= 1e-4)) return std::numeric_limits<double>::infinity();
            turns.push_back({turn(c[0], c[1], c[2]), turn(c[0], c[1], c[2], 0), turn(c[0], c[1], c[2], 1), turn(c[0], c[1], c[2], 2)});
        }
        std::vector<std::size_t> used;
        for (const auto& mark : marks) {
            const auto* c = at.data() + 7 * mark.view;
            const auto& m = turns[mark.view];
            auto q = mark.point;
            for (std::size_t s = 0; s < shapes; ++s) q += at[7 * chosen.size() + s] * mark.moves[s];
            const auto r = m[0] * q;
            const double near = 1 - r.y * c[6] * .01, k = c[3] / near, unit = 10 / size[mark.view];
            if (!(near > 1e-3)) return std::numeric_limits<double>::infinity();
            const dvec2 off(c[4] + k * r.x - mark.pixel.x, c[5] - k * r.z - mark.pixel.y);
            const double weight = mark.weight * mark.weight;
            used.clear();
            for (std::size_t i = 0; i < 7; ++i) used.push_back(7 * mark.view + i);
            for (std::size_t s = 0; s < shapes; ++s) used.push_back(7 * chosen.size() + s);
            for (int axis = 0; axis < 2; ++axis) {
                if (system) {
                    const auto change = [&](dvec3 d, double dk) {
                        dk += k * k / c[3] * d.y * c[6] * .01;
                        return unit * (axis ? -(dk * r.z + k * d.z) : dk * r.x + k * d.x);
                    };
                    for (int a = 0; a < 3; ++a) row[used[a]] = change(m[a + 1] * q, 0);
                    row[used[3]] = change(dvec3(0), k / c[3]);
                    row[used[4]] = axis ? 0 : unit;
                    row[used[5]] = axis ? unit : 0;
                    row[used[6]] = change(dvec3(0), k * k / c[3] * r.y * .01);
                    for (std::size_t s = 0; s < shapes; ++s) row[used[7 + s]] = change(m[0] * mark.moves[s], 0);
                }
                add(off[axis] * unit, weight, used);
            }
            for (const auto i : used) row[i] = 0;
        }
        const auto prior = [&](std::size_t i, double wanted, double tolerance, double weight) {
            row[i] = 1 / tolerance;
            add((at[i] - wanted) / tolerance, weight, std::array{i});
            row[i] = 0;
        };
        for (std::size_t v = 0; v < chosen.size(); ++v) {
            const auto& view = set.views[chosen[v]];
            prior(7 * v, 0, .5, 1);
            prior(7 * v + 1, yaw_start(v), view.yaw_tolerance, 1);
            prior(7 * v + 2, 0, .5, 1);
            prior(7 * v + 6, 100 / view.expected_distance, .15, 3);
        }
        for (std::size_t s = 0; s < shapes; ++s) prior(7 * chosen.size() + s, 0, 1, pull);
        return total;
    };
    double damping = 1e-3;
    DenseSystem system(n);
    double cost = evaluate(x, &system);
    if (!std::isfinite(cost)) throw Error("Photo", "The landmarks do not describe a camera. Check their places");
    for (int round = 0; round < 200 && damping < 1e12; ++round) {
        cancellation.check();
        auto step = system.solve(damping);
        std::vector<double> next = x;
        for (std::size_t i = 0; i < n; ++i) next[i] -= step[i];
        const double value = evaluate(next, nullptr);
        if (!(value < cost)) {
            damping *= 8;
            continue;
        }
        const bool settled = cost - value < 1e-10 * cost;
        x = std::move(next);
        system.clear();
        cost = evaluate(x, &system);
        damping = std::max(1e-12, damping / 8);
        if (settled) break;
    }
    for (std::size_t v = 0; v < chosen.size(); ++v) {
        const auto* c = x.data() + 7 * v;
        auto& view = set.views[chosen[v]];
        view.camera = {c[0], std::remainder(c[1], 2 * std::numbers::pi), c[2], c[3], {c[4], c[5]}, 100 / c[6]};
        view.solved = true;
    }
    return {x.begin() + std::ptrdiff_t(7 * chosen.size()), x.end()};
}

ContourGap measure_contour(const Mesh& mesh, std::span<const ScreenPoint> points, const PhotoProjection& projection,
                           const PhotoContour& contour, std::span<const float> zone, const ContourOptions& options,
                           const cymcp::Cancellation& cancellation) {
    ContourGap result;
    const auto& line = contour.points;
    if (line.size() < 2) throw Error("PhotoContour", contour.name + " needs at least two points");
    std::vector<double> along(line.size());
    for (std::size_t i = 1; i < line.size(); ++i) along[i] = along[i - 1] + glm::length(line[i] - line[i - 1]);
    const double total = along.back(), scale = projection.scale();
    if (!(total > 0)) throw Error("PhotoContour", contour.name + " has no length");
    const auto point_at = [&](double s) {
        const auto i = std::clamp<std::ptrdiff_t>(std::ranges::upper_bound(along, s) - along.begin(), 1, std::ptrdiff_t(line.size()) - 1);
        const double span = along[i] - along[i - 1];
        return glm::mix(line[i - 1], line[i], span > 0 ? std::clamp((s - along[i - 1]) / span, 0., 1.) : 0.);
    };
    const double wanted = std::max(1., options.spacing * scale / 10);
    const auto count = static_cast<std::size_t>(std::clamp(std::ceil(total / wanted), 1., 20000.));
    const double step = total / double(count);
    double side = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const double s = (double(i) + .5) * step;
        ContourSample sample;
        sample.pixel = point_at(s);
        const auto tangent = point_at(std::min(total, s + step)) - point_at(std::max(0., s - step));
        const double length = glm::length(tangent);
        if (!(length > 0)) continue;
        sample.normal = dvec2(tangent.y, -tangent.x) / length;
        side += glm::dot(sample.normal, contour.from_inside ? sample.pixel - contour.outside : contour.outside);
        result.samples.push_back(sample);
    }
    if (result.samples.empty()) throw Error("PhotoContour", contour.name + " has no direction");
    if (side < 0) for (auto& s : result.samples) s.normal = -s.normal;
    const double reach = options.reach * scale / 10, skin = contour.thickness * scale / 10;
    // Coarse grid over the measured lines. A triangle only meets the lines of the cells under it.
    const double cell = std::max(4., reach / 8);
    dvec2 low(std::numeric_limits<double>::max()), high(std::numeric_limits<double>::lowest());
    const auto on_line = [&](const ContourSample& s, double t) { return s.pixel + (t - skin) * s.normal; };
    for (const auto& s : result.samples) for (const double t : {-reach, reach}) {
        low = glm::min(low, on_line(s, t));
        high = glm::max(high, on_line(s, t));
    }
    const auto columns = static_cast<std::size_t>((high.x - low.x) / cell) + 1, rows = static_cast<std::size_t>((high.y - low.y) / cell) + 1;
    if (columns * rows > (std::size_t(1) << 26)) throw Error("PhotoContour", contour.name + " is too long for its scale");
    std::vector<std::vector<std::uint32_t>> grid(columns * rows);
    const auto cells = static_cast<int>(std::ceil(4 * reach / cell));
    for (std::uint32_t i = 0; i < result.samples.size(); ++i) for (int k = 0; k <= cells; ++k) {
        const auto p = (on_line(result.samples[i], -reach + 2 * reach * k / cells) - low) / cell;
        auto& list = grid[std::min(rows - 1, std::size_t(std::max(0., p.y))) * columns + std::min(columns - 1, std::size_t(std::max(0., p.x)))];
        if (list.empty() || list.back() != i) list.push_back(i);
    }
    struct Cut {
        double start{}, end{}, near_start{}, near_end{};
        std::uint32_t triangle{};
        dvec3 weights{}; // At the end.
        double near(double at) const { return end > start ? glm::mix(near_start, near_end, std::clamp((at - start) / (end - start), 0., 1.)) : near_end; }
    };
    std::vector<std::vector<Cut>> cuts(result.samples.size());
    std::mutex merge;
    parallel_blocks(mesh.indices.size() / 3, 4096, [&](std::size_t begin, std::size_t end) {
        std::vector<std::pair<std::uint32_t, Cut>> found;
        for (auto i = begin; i < end; ++i) {
            if (!(i % 65536)) cancellation.check();
            const auto* t = mesh.indices.data() + 3 * i;
            if (!zone.empty() && zone[t[0]] + zone[t[1]] + zone[t[2]] < 1.5f) continue;
            const std::array p{points[t[0]], points[t[1]], points[t[2]]};
            if (!std::isfinite(p[0].z + p[1].z + p[2].z)) continue;
            const auto a = (dvec2(glm::min(p[0], glm::min(p[1], p[2]))) - low) / cell - .5, b = (dvec2(glm::max(p[0], glm::max(p[1], p[2]))) - low) / cell + .5;
            if (b.x < 0 || b.y < 0 || a.x >= double(columns) || a.y >= double(rows)) continue;
            const auto x0 = std::size_t(std::max(0., a.x)), x1 = std::min(columns - 1, std::size_t(b.x));
            const auto y0 = std::size_t(std::max(0., a.y)), y1 = std::min(rows - 1, std::size_t(b.y));
            const auto first = found.size();
            for (auto y = y0; y <= y1; ++y) for (auto x = x0; x <= x1; ++x) for (const auto s : grid[y * columns + x]) {
                if (std::any_of(found.begin() + std::ptrdiff_t(first), found.end(), [&](const auto& f) { return f.first == s; })) continue;
                const auto& sample = result.samples[s];
                const auto origin = on_line(sample, 0);
                std::array<double, 3> across, t_at;
                for (int k = 0; k < 3; ++k) {
                    const auto d = dvec2(p[k]) - origin;
                    across[k] = sample.normal.x * d.y - sample.normal.y * d.x;
                    t_at[k] = glm::dot(sample.normal, d);
                }
                Cut cut{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest(), 0, 0, static_cast<std::uint32_t>(i), {}};
                const auto visit = [&](double at, dvec3 weights) {
                    const double near = weights.x * p[0].z + weights.y * p[1].z + weights.z * p[2].z;
                    if (at < cut.start) cut.start = at, cut.near_start = near;
                    if (at > cut.end) cut.end = at, cut.near_end = near, cut.weights = weights;
                };
                for (int k = 0; k < 3; ++k) {
                    const int o = (k + 1) % 3;
                    dvec3 weights(0);
                    if (across[k] == 0) {
                        weights[k] = 1;
                        visit(t_at[k], weights);
                    }
                    if (across[k] * across[o] < 0) {
                        weights[o] = across[k] / (across[k] - across[o]);
                        weights[k] = 1 - weights[o];
                        visit(weights[k] * t_at[k] + weights[o] * t_at[o], weights);
                    }
                }
                if (cut.start <= cut.end && cut.start <= reach && cut.end >= -reach) found.push_back({s, cut});
            }
        }
        std::lock_guard lock(merge);
        for (const auto& [s, cut] : found) cuts[s].push_back(cut);
    });
    const double sample_mm = step / scale * 10;
    double sum = 0, sizes = 0;
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        auto& list = cuts[i];
        std::ranges::sort(list, [](const Cut& a, const Cut& b) { return std::tie(a.start, a.triangle) < std::tie(b.start, b.triangle); });
        // A visible edge has nothing in front of it and, just outside, nothing or a surface much further away: the
        // jaw ends on the background or over the neck. The one closest to the traced line counts.
        constexpr double hidden = .05, jump = .8; // Centimetres.
        const Cut* best = nullptr;
        for (const auto& cut : list) {
            if (std::abs(cut.end) > reach || (best && std::abs(cut.end) >= std::abs(best->end))) continue;
            const double depth = 1 / cut.near_end, from = cut.end + .02, to = cut.end + .25;
            const bool edge = std::ranges::none_of(list, [&](const Cut& other) {
                if (other.end < cut.end || other.start > to) return false;
                if (other.start <= cut.end && 1 / other.near(cut.end) < depth - hidden) return true;
                return other.end >= from && 1 / other.near(std::max(from, other.start)) < depth + jump;
            });
            if (edge) best = &cut;
        }
        auto& sample = result.samples[i];
        sample.length = sample_mm;
        if (!best) {
            ++result.missed;
            continue;
        }
        const auto* t = mesh.indices.data() + 3 * std::size_t(best->triangle);
        dvec3 weights(0);
        double near = 0;
        for (int k = 0; k < 3; ++k) near += weights[k] = best->weights[k] * points[t[k]].z;
        sample.found = true;
        sample.gap = best->end / projection.scale_at({0, 0, near}) * 10;
        sample.edge = on_line(sample, best->end);
        sample.triangle = best->triangle;
        sample.weights = vec3(weights / near);
        sum += sample.gap;
        sizes += std::abs(sample.gap);
        if (std::abs(sample.gap) > std::abs(result.worst)) result.worst = sample.gap;
    }
    if (const auto found = result.samples.size() - result.missed) {
        result.mean = sum / double(found);
        result.mean_size = sizes / double(found);
    }
    return result;
}

Json describe_photos(const PhotoSet& set) {
    Json out{{"schema", "meshshade.photo_views.v1"}, {"units", "cm"}, {"pivot", {set.pivot.x, set.pivot.y, set.pivot.z}},
             {"axes", {{"x", "left of the subject, right of a front picture"}, {"y", "front"}, {"z", "up"}}},
             {"front", set.front_y ? "+y" : "-y"}, {"views", Json::array()}};
    if (set.origin) out["origin"] = {set.origin->x, set.origin->y, set.origin->z};
    for (const auto& view : set.views) {
        Json entry{{"name", view.name}, {"image", view.image}, {"size_px", {view.size.x, view.size.y}},
                   {"expected_distance_cm", view.expected_distance}, {"yaw_tolerance", view.yaw_tolerance}};
        if (view.expected_yaw) entry["expected_yaw"] = *view.expected_yaw;
        if (view.solved) {
            const auto& c = view.camera;
            entry.update({{"pitch", c.pitch}, {"yaw", c.yaw}, {"roll", c.roll}, {"px_per_cm", c.scale}, {"centre_px", pixel(c.centre)},
                          {"distance_cm", c.distance}});
        }
        auto& marks = entry["landmarks"] = Json::object();
        for (const auto& mark : view.landmarks) {
            Json item{{"px", pixel(mark.pixel)}};
            if (mark.point.weights == vec3(1, 0, 0)) item["vertex"] = mark.point.vertices[0];
            else {
                item["vertices"] = mark.point.vertices;
                item["weights"] = {mark.point.weights.x, mark.point.weights.y, mark.point.weights.z};
            }
            if (mark.weight != 1) item["weight"] = mark.weight;
            marks[mark.name] = std::move(item);
        }
        auto& contours = entry["contours"] = Json::array();
        for (const auto& contour : view.contours) {
            Json item{{"name", contour.name}, {"px", Json::array()}};
            for (const auto& p : contour.points) item["px"].push_back(pixel(p));
            const auto named = std::ranges::find(sides, contour.outside, &std::pair<const char*, dvec2>::second);
            if (contour.from_inside) item["inside_px"] = pixel(contour.outside);
            else if (named != sides.end()) item["outside"] = named->first;
            else item["outside"] = pixel(contour.outside);
            if (contour.thickness) item["thickness_mm"] = contour.thickness;
            if (!contour.zone.empty()) item["zone"] = contour.zone;
            contours.push_back(std::move(item));
        }
        out["views"].push_back(std::move(entry));
    }
    return out;
}

PhotoSet read_photos(const Json& data, std::size_t vertices) {
    if (!data.is_object() || data.value("schema", "") != "meshshade.photo_views.v1" || data.value("units", "cm") != "cm")
        throw Error("PhotoFile", "Expected a meshshade.photo_views.v1 file in centimetres");
    PhotoSet set;
    if (data.contains("origin")) set.origin = vec3_from(data.at("origin"));
    if (data.contains("pivot")) set.pivot = vec3_from(data.at("pivot"));
    const auto front = data.value("front", "+y");
    if (front != "+y" && front != "-y") throw Error("PhotoFile", "Front is +y or -y");
    set.front_y = front == "+y";
    const auto& views = data.at("views");
    if (!views.is_array() || views.size() > max_photo_views) throw Error("PhotoFile", "Expected at most 32 views");
    for (const auto& entry : views) {
        PhotoView view;
        view.name = text_in(entry, "name", max_name_bytes);
        if (std::ranges::find(set.views, view.name, &PhotoView::name) != set.views.end()) throw Error("PhotoFile", "Duplicate view name");
        view.image = text_in(entry, "image", 32768);
        const auto size = pixel_from(entry.at("size_px"));
        if (size != glm::floor(size) || size.x < 1 || size.y < 1) throw Error("PhotoFile", "Invalid image size");
        view.size = glm::ivec2(size);
        view.expected_distance = number_in(entry, "expected_distance_cm", number_in(entry, "distance_cm", 167, 1, 1e6), 1, 1e6);
        view.yaw_tolerance = number_in(entry, "yaw_tolerance", .3, 1e-4, 10);
        if (entry.contains("expected_yaw")) view.expected_yaw = number_in(entry, "expected_yaw", 0, -10, 10);
        if (entry.contains("px_per_cm")) {
            view.solved = true;
            view.camera = {number_in(entry, "pitch", 0, -10, 10), number_in(entry, "yaw", 0, -10, 10), number_in(entry, "roll", 0, -10, 10),
                           number_in(entry, "px_per_cm", 0, 1e-6, 1e6), pixel_from(entry.at("centre_px"), 1e12),
                           number_in(entry, "distance_cm", 167, 1, 1e6)};
        }
        const auto check = [&](const Json& index) {
            if (!index.is_number_integer() || index.get<std::int64_t>() < 0 || index.get<std::uint64_t>() >= vertices)
                throw Error("PhotoFile", "A landmark names a vertex this model does not have");
            return index.get<std::uint32_t>();
        };
        const auto marks = entry.value("landmarks", Json::object());
        if (!marks.is_object() || marks.size() > max_photo_marks) throw Error("PhotoFile", "Too many landmarks");
        for (const auto& [name, item] : marks.items()) {
            PhotoLandmark mark{name, pixel_from(item.at("px")), {}, number_in(item, "weight", 1, 0, 100)};
            if (name.empty() || name.size() > max_name_bytes) throw Error("PhotoFile", "Invalid landmark name");
            if (item.contains("vertices")) {
                const auto weights = vec3_from(item.at("weights"));
                if (item.at("vertices").size() != 3 || std::abs(weights.x + weights.y + weights.z - 1) > 1e-3)
                    throw Error("PhotoFile", "Landmark weights add up to one");
                for (int k = 0; k < 3; ++k) mark.point.vertices[k] = check(item.at("vertices")[k]);
                mark.point.weights = vec3(weights);
            } else mark.point.vertices.fill(check(item.at("vertex")));
            view.landmarks.push_back(std::move(mark));
        }
        const auto contours = entry.value("contours", Json::array());
        if (!contours.is_array() || contours.size() > max_photo_marks) throw Error("PhotoFile", "Too many contours");
        for (const auto& item : contours) {
            PhotoContour contour;
            contour.name = text_in(item, "name", max_name_bytes);
            if (std::ranges::find(view.contours, contour.name, &PhotoContour::name) != view.contours.end())
                throw Error("PhotoFile", "Duplicate contour name");
            const auto& line = item.at("px");
            if (!line.is_array() || line.size() < 2 || line.size() > max_contour_points) throw Error("PhotoFile", "A contour needs two points");
            for (const auto& p : line) contour.points.push_back(pixel_from(p));
            if (item.contains("inside_px")) {
                contour.from_inside = true;
                contour.outside = pixel_from(item.at("inside_px"));
            } else if (item.at("outside").is_string()) {
                const auto side = item.at("outside").get<std::string>();
                const auto named = std::ranges::find_if(sides, [&](const auto& s) { return side == s.first; });
                if (named == sides.end()) throw Error("PhotoFile", "Outside is left, right, up or down");
                contour.outside = named->second;
            } else contour.outside = pixel_from(item.at("outside"));
            contour.thickness = number_in(item, "thickness_mm", 0, -100, 100);
            contour.zone = item.value("zone", "");
            view.contours.push_back(std::move(contour));
        }
        // A camera without an origin was found around zero. Solving another photo must not move it.
        if (view.solved && !set.origin) set.origin = dvec3(0);
        set.views.push_back(std::move(view));
    }
    return set;
}

PhotoSet transfer_photos(const Mesh& before, const Mesh& after, const PhotoSet& set) {
    auto result = set;
    if (std::ranges::all_of(set.views, [](const PhotoView& v) { return v.landmarks.empty(); })) return result;
    if (after.indices.empty()) {
        for (auto& view : result.views) view.landmarks.clear();
        return result;
    }
    const MeshSurface surface(std::shared_ptr<const Mesh>(std::shared_ptr<void>(), &after));
    for (auto& view : result.views) for (auto& mark : view.landmarks) {
        const auto hit = surface.nearest(anchor_position(before, mark.point), std::numeric_limits<float>::infinity());
        if (!hit) continue;
        const auto* t = after.indices.data() + 3 * std::size_t(hit->triangle);
        mark.point = {{t[0], t[1], t[2]}, hit->weights};
        for (int k = 0; k < 3; ++k) if (hit->weights[k] == 1) mark.point = {{t[k], t[k], t[k]}, {1, 0, 0}};
    }
    return result;
}
} // namespace meshshade
