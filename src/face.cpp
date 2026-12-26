// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/face.hpp"
#include "meshshade/raster.hpp"
#include "meshshade/surface.hpp"
#include "face_dome.hpp"
#include "parallel.hpp"
#include "weld.hpp"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <numbers>
#include <numeric>
#include <stdexcept>

namespace meshshade {
using glm::dvec3;
using glm::vec3;

namespace {
constexpr auto none = UINT32_MAX;

Face::Patch patch_of(const std::vector<std::uint32_t>& corners) {
    Face::Patch patch;
    patch.vertices = corners;
    std::ranges::sort(patch.vertices);
    patch.vertices.erase(std::unique(patch.vertices.begin(), patch.vertices.end()), patch.vertices.end());
    patch.indices.reserve(corners.size());
    for (const auto v : corners) patch.indices.push_back(static_cast<std::uint32_t>(std::ranges::lower_bound(patch.vertices, v) - patch.vertices.begin()));
    return patch;
}

// Least squares sphere, with the spread of the radius around its mean.
struct Ball { dvec3 centre; double radius{}, spread = 1; };
Ball fit_ball(const Mesh& mesh, std::span<const std::uint32_t> vertices) {
    dvec3 middle(0);
    for (const auto v : vertices) middle += dvec3(mesh.vertices[v].position);
    middle /= double(vertices.size());
    double m[4][5]{};
    for (const auto v : vertices) {
        const auto d = dvec3(mesh.vertices[v].position) - middle;
        const double p[4]{d.x, d.y, d.z, 1}, r = glm::dot(d, d);
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) m[i][j] += p[i] * p[j];
            m[i][4] += p[i] * r;
        }
    }
    for (int k = 0; k < 4; ++k) for (int i = 0; i < 4; ++i) if (i != k) {
        if (!(std::abs(m[k][k]) > 1e-30)) return {};
        const double f = m[i][k] / m[k][k];
        for (int j = k; j < 5; ++j) m[i][j] -= f * m[k][j];
    }
    Ball ball{middle + .5 * dvec3(m[0][4] / m[0][0], m[1][4] / m[1][1], m[2][4] / m[2][2])};
    double sum = 0, square = 0;
    for (const auto v : vertices) {
        const double r = glm::distance(dvec3(mesh.vertices[v].position), ball.centre);
        sum += r;
        square += r * r;
    }
    ball.radius = sum / double(vertices.size());
    ball.spread = std::sqrt(std::max(0., square / double(vertices.size()) - ball.radius * ball.radius)) / ball.radius;
    return ball;
}

// The lining goes back under the lid, or closes the orbit behind the front of the eyeball, often in several steps. In both
// cases the edge of the lid is the top of the last sudden rise of the skin before the eyeball disappears behind it.
void find_edge(Face::Eye& eye, std::span<const vec3> positions, double side, const cymcp::Cancellation& cancellation);

std::array<dvec3, 2> beside(dvec3 forward) {
    const dvec3 up = std::abs(forward.z) < .9 ? dvec3(0, 0, 1) : dvec3(0, 1, 0);
    const auto right = glm::normalize(glm::cross(forward, up));
    return {right, glm::cross(right, forward)};
}

void find_edge(Face::Eye& eye, std::span<const vec3> positions, double side, const cymcp::Cancellation& cancellation) {
    constexpr int size = Dome::size;
    const char* closed = "The zone of the eyelids must surround each eye, with the lids open at rest";
    const auto away = [&](vec3 p) { return glm::distance(dvec3(p), eye.centre); };
    dvec3 forward(0);
    eye.lids = eye.zone;
    eye.edge.clear();
    eye.lining.clear();
    for (const auto v : eye.lids.vertices) forward += dvec3(positions[v]) - eye.centre;
    // The bridge of the nose and the brow hide the corners of the eye. Only the skin close to the eyeball counts.
    {
        std::vector<std::uint32_t> near;
        for (std::size_t i = 0; i < eye.lids.indices.size(); i += 3) {
            const auto at = [&](int k) { return eye.lids.vertices[eye.lids.indices[i + k]]; };
            if (std::min({away(positions[at(0)]), away(positions[at(1)]), away(positions[at(2)])}) < 1.4 * eye.radius) near.insert(near.end(), {at(0), at(1), at(2)});
        }
        eye.lids = patch_of(near);
    }
    RasterBuffer skin;
    std::vector<unsigned char> open;
    for (int turn = 0; turn < 3; ++turn) {
        // Look through the middle of the opening.
        eye.forward = glm::normalize(forward);
        const auto [right, up] = beside(eye.forward);
        eye.right = right;
        eye.up = up;
        const Dome dome(eye);
        skin = dome.draw(eye.lids, positions, cancellation);
        const auto ball = dome.draw(eye.ball, positions, cancellation);
        auto hidden = skin;
        for (std::size_t i = 0; i < hidden.triangle.size(); ++i) if (ball.covered(i) && ball.depth[i] > skin.depth[i]) hidden.triangle[i] = RasterBuffer::none;
        open = largest(enclosed(hidden), size);
        const auto middle = [&](const std::vector<unsigned char>& region) {
            dvec3 sum(0);
            for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) if (region[std::size_t(y) * size + x]) sum += dome.direction(x + .5, y + .5);
            return sum;
        };
        forward = middle(open);
        if (glm::length(forward) < 20) throw std::invalid_argument(closed);
        // A lid that went under the eyeball shows it as far as the brow. The slit is then where no lid lies just below.
        const auto lid = [&](std::size_t i) { return skin.covered(i) && ball.covered(i) && ball.depth[i] - skin.depth[i] < .0025f; };
        const auto at = dome.at(eye.centre + glm::normalize(forward));
        if (std::isfinite(at.z) && at.x >= 0 && at.y >= 0 && at.x < size && at.y < size && lid(std::size_t(at.y) * size + std::size_t(at.x))) {
            auto slit = open;
            for (std::size_t i = 0; i < slit.size(); ++i) slit[i] = slit[i] && !lid(i);
            if (const auto sum = middle(largest(std::move(slit), size)); glm::length(sum) >= 20) forward = sum;
        }
    }
    const Dome dome(eye);
    {
        int low = size, high = 0;
        for (int i = 0; i < size * size; ++i) if (open[std::size_t(i)]) low = std::min(low, i % size), high = std::max(high, i % size);
        const auto front = dome.draw(eye.zone, positions, cancellation);
        eye.open = open;
        eye.judged.resize(open.size());
        for (int i = 0; i < size * size; ++i) {
            const double across = double(i % size - low) / std::max(1, high - low);
            eye.judged[std::size_t(i)] = across > .15 && across < .85 && front.depth[std::size_t(i)] < skin.depth[std::size_t(i)] + .001f;
        }
    }
    constexpr int rays = 720;
    const double width = std::max(2., .0004 / dome.pixel());
    std::vector<double> found(rays);
    for (int k = 0; k < rays; ++k) {
        const double turn = 2 * std::numbers::pi * k / rays, dx = std::cos(turn), dy = std::sin(turn);
        const auto pixel = [&](double t) { return std::size_t(std::clamp(int(size / 2 + t * dy), 0, size - 1)) * size + std::size_t(std::clamp(int(size / 2 + t * dx), 0, size - 1)); };
        const auto depth = [&](double t) { const auto i = pixel(t); return skin.covered(i) ? double(skin.depth[i]) : -1.; };
        double last = 0;
        for (double t = 0; t < size / 2; t += .5) if (open[pixel(t)]) last = t;
        double edge = last + .5;
        for (double t = last + 1; t >= 0; t -= .5) if (depth(t + width) - depth(t) >= .0005) {
            // Climb to the top of this rise, where the skin starts to follow the eyeball.
            double best = 0;
            for (double s = t; s < t + width; s += .5) if (const double rise = depth(s + .5) - depth(s); rise > best) best = rise, edge = s + .5;
            while (edge < last + 12 * width && depth(edge + 2) - depth(edge) > 8 * dome.pixel()) edge += .5;
            break;
        }
        found[k] = edge;
    }
    const auto edge_at = [&](double x, double y) {
        const int k = int(std::lround(std::atan2(y, x) / (2 * std::numbers::pi) * rays));
        std::array<double, 7> near{};
        for (int i = 0; i < 7; ++i) near[std::size_t(i)] = found[std::size_t((k + i - 3 + 2 * rays) % rays)];
        std::ranges::nth_element(near, near.begin() + 3);
        return near[3];
    };
    // Keep the outer side: beyond the edge, and turned away from the eyeball.
    std::vector<double> beyond(eye.lids.vertices.size());
    for (std::size_t i = 0; i < beyond.size(); ++i) {
        const auto p = dome.at(dvec3(positions[eye.lids.vertices[i]]));
        beyond[i] = std::isfinite(p.z) ? std::hypot(p.x - size / 2, p.y - size / 2) - edge_at(p.x - size / 2, p.y - size / 2) : 1e9;
    }
    std::vector<std::uint32_t> outer;
    std::vector<unsigned char> kept(beyond.size());
    const auto& corners = eye.lids.indices;
    for (std::size_t i = 0; i < corners.size(); i += 3) {
        const auto at = [&](int k) { return dvec3(positions[eye.lids.vertices[corners[i + k]]]); };
        const bool far = std::min({beyond[corners[i]], beyond[corners[i + 1]], beyond[corners[i + 2]]}) >= -.75;
        if (!far) continue;
        const auto middle = (at(0) + at(1) + at(2)) / 3.;
        const auto screen = dome.at(middle);
        // The lining of a folded edge turns towards the eyeball, under the skin.
        if (std::isfinite(screen.z) && screen.x >= 0 && screen.y >= 0 && screen.x < size && screen.y < size &&
            side * glm::dot(glm::cross(at(1) - at(0), at(2) - at(0)), middle - eye.centre) <= 0 &&
            screen.z < skin.depth[std::size_t(screen.y) * size + std::size_t(screen.x)] - 2e-4) continue;
        for (int k = 0; k < 3; ++k) outer.push_back(eye.lids.vertices[corners[i + k]]), kept[corners[i + k]] = 1;
    }
    if (outer.empty()) throw std::invalid_argument(closed);
    const auto all = eye.lids;
    eye.cover = all;
    eye.lids = patch_of(outer);
    std::vector<unsigned char> edge(beyond.size());
    for (std::size_t i = 0; i < corners.size(); i += 3) for (int k = 0; k < 3; ++k) {
        const auto a = corners[i + k], b = corners[i + (k + 1) % 3];
        if (kept[a] != kept[b]) edge[kept[a] ? a : b] = 1;
    }
    for (std::size_t i = 0; i < beyond.size(); ++i) {
        if (!kept[i]) eye.lining.push_back(all.vertices[i]);
        else if (edge[i] && beyond[i] < .001 / dome.pixel()) eye.edge.push_back(all.vertices[i]);
    }
}
} // namespace

std::vector<vec3> positions_of(const Mesh& mesh) {
    std::vector<vec3> result(mesh.vertices.size());
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = mesh.vertices[i].position;
    return result;
}

Face::Face(const Mesh& rest, const Options& options, const cymcp::Cancellation& cancellation) {
    const auto n = rest.vertices.size();
    const auto place = [&](std::uint32_t v) { return dvec3(rest.vertices[v].position); };
    const auto points = coincident_vertices(rest);
    std::vector<std::uint32_t> part(points);
    const auto root = [&](std::uint32_t a) {
        while (part[a] != a) a = part[a] = part[part[a]];
        return a;
    };
    std::vector<unsigned char> chosen; // Vertices of the material of the eyeballs.
    if (options.eyes) {
        chosen.resize(n);
        for (std::size_t f = 0, i = 0; f < rest.face_count(); i += rest.face_width(f++))
            if (rest.slot(f) == *options.eyes) for (std::size_t k = 0; k < rest.face_width(f); ++k) chosen[points[rest.indices[i + k]]] = 1;
    }
    const auto same = [&](std::uint32_t a, std::uint32_t b) { return chosen.empty() || chosen[a] == chosen[b]; };
    for (std::size_t i = 0; i < rest.indices.size(); i += 3) for (int k = 1; k < 3; ++k) {
        const auto a = points[rest.indices[i]], b = points[rest.indices[i + k]];
        if (!same(a, b)) continue;
        const auto ra = root(a), rb = root(b);
        part[std::max(ra, rb)] = std::min(ra, rb);
    }
    for (auto& p : part) p = root(p);
    std::vector<std::uint32_t> size(n), start(n + 1);
    for (std::size_t i = 0; i < rest.indices.size(); i += 3) ++size[part[points[rest.indices[i]]]];
    cancellation.check();

    // The skin holds the zones. A zone painted through a dense eyeball has more vertices there, on a much smaller part.
    const auto skin_of = [&](std::span<const float> zone) {
        std::vector<double> votes(n);
        std::vector<dvec3> low(n, dvec3(1e30)), high(n, dvec3(-1e30));
        for (std::uint32_t v = 0; v < n; ++v) {
            const auto p = part[points[v]];
            votes[p] += zone[v] > 0;
            low[p] = glm::min(low[p], place(v));
            high[p] = glm::max(high[p], place(v));
        }
        for (std::uint32_t p = 0; p < n; ++p) if (votes[p] > 0) {
            const auto extent = high[p] - low[p];
            votes[p] *= std::max(glm::dot(extent, extent), 1e-30);
        }
        return static_cast<std::uint32_t>(std::ranges::max_element(votes) - votes.begin());
    };
    const auto skin = !options.lids.empty() ? skin_of(options.lids) : !options.lips.empty() ? skin_of(options.lips)
        : static_cast<std::uint32_t>(std::ranges::max_element(size) - size.begin());

    {
        dvec3 middle(0);
        double count = 0, volume = 0;
        for (std::uint32_t v = 0; v < n; ++v) if (points[v] == v && part[v] == skin) middle += place(v), ++count;
        middle /= count;
        for (std::size_t i = 0; i < rest.indices.size(); i += 3) if (const auto* t = rest.indices.data() + i; part[points[t[0]]] == skin)
            volume += glm::dot(place(t[0]) - middle, glm::cross(place(t[1]) - middle, place(t[2]) - middle));
        side_ = volume < 0 ? -1 : 1;
    }

    // Corners of the triangles inside a zone.
    const auto inside = [&](std::span<const float> zone) {
        std::vector<std::uint32_t> corners;
        for (std::size_t i = 0; i < rest.indices.size(); i += 3) {
            const auto* t = rest.indices.data() + i;
            if (part[points[t[0]]] == skin && zone[t[0]] > 0 && zone[t[1]] > 0 && zone[t[2]] > 0) corners.insert(corners.end(), t, t + 3);
        }
        return corners;
    };

    if (!options.lids.empty()) {
        const auto corners = inside(options.lids);
        if (corners.empty()) throw std::invalid_argument("The zone of the eyelids holds no face");
        auto lid_mesh = std::make_shared<Mesh>();
        lid_mesh->vertices = rest.vertices;
        lid_mesh->indices = corners;
        const MeshSurface lids(lid_mesh);
        // Round separate parts right behind the lids. Shells of one eye share its centre.
        std::vector<std::vector<std::uint32_t>> members(n);
        for (std::uint32_t v = 0; v < n; ++v) if (points[v] == v && part[v] != skin && size[part[v]] >= 20 && (chosen.empty() || chosen[v])) members[part[v]].push_back(v);
        std::vector<std::vector<std::uint32_t>> shells;
        for (std::uint32_t p = 0; p < n; ++p) if (!members[p].empty()) {
            const auto ball = fit_ball(rest, members[p]);
            if (!(ball.spread < (options.eyes ? .3 : .12)) || !lids.nearest(vec3(ball.centre), float(1.35 * ball.radius))) continue;
            const auto near = std::ranges::find_if(eyes_, [&](const Eye& eye) { return glm::distance(eye.centre, ball.centre) < std::max(eye.radius, ball.radius); });
            const auto k = std::size_t(near - eyes_.begin());
            if (near == eyes_.end()) eyes_.push_back({}), shells.emplace_back();
            shells[k].push_back(p);
            if (ball.radius > eyes_[k].radius) eyes_[k].centre = ball.centre, eyes_[k].radius = ball.radius;
        }
        if (eyes_.empty()) throw std::invalid_argument("No eyeball behind the eyelids. Pass the material slot of the eyes");
        std::vector<std::size_t> order(eyes_.size());
        std::iota(order.begin(), order.end(), std::size_t{});
        std::ranges::sort(order, {}, [&](std::size_t k) { return eyes_[k].centre.x; });
        std::vector<Eye> sorted;
        for (const auto k : order) {
            std::vector<std::uint32_t> ball;
            for (std::size_t i = 0; i < rest.indices.size(); i += 3)
                if (std::ranges::find(shells[k], part[points[rest.indices[i]]]) != shells[k].end())
                    ball.insert(ball.end(), rest.indices.begin() + std::ptrdiff_t(i), rest.indices.begin() + std::ptrdiff_t(i + 3));
            auto eye = eyes_[k];
            eye.ball = patch_of(ball);
            std::vector<std::uint32_t> own;
            for (std::size_t i = 0; i < corners.size(); i += 3) {
                const auto middle = (place(corners[i]) + place(corners[i + 1]) + place(corners[i + 2])) / 3.;
                const double away = glm::distance(middle, eye.centre);
                if (away < 4 * eye.radius && std::ranges::none_of(eyes_, [&](const Eye& other) { return glm::distance(middle, other.centre) < away; }))
                    own.insert(own.end(), corners.begin() + std::ptrdiff_t(i), corners.begin() + std::ptrdiff_t(i + 3));
            }
            eye.zone = patch_of(own);
            sorted.push_back(std::move(eye));
        }
        eyes_ = std::move(sorted);
        search(positions_of(rest), cancellation);
    }
    if (!options.lips.empty()) {
        const auto corners = inside(options.lips);
        if (corners.empty()) throw std::invalid_argument("The zone of the lips holds no face");
        lips_ = patch_of(corners);
        // The inner side cancels out. The outline of the zone gives the front.
        dvec3 forward(0);
        for (std::size_t i = 0; i < corners.size(); i += 3)
            forward += glm::cross(place(corners[i + 1]) - place(corners[i]), place(corners[i + 2]) - place(corners[i]));
        if (!(glm::length(forward) > 0)) throw std::invalid_argument("The zone of the lips has no front");
        lips_forward_ = side_ * glm::normalize(forward);
        const auto [right, up] = beside(lips_forward_);
        lips_right_ = right;
        lips_up_ = up;
        dvec3 low(1e30), high(-1e30);
        for (const auto v : lips_.vertices) low = glm::min(low, place(v)), high = glm::max(high, place(v));
        std::vector<std::uint32_t> around;
        for (std::size_t i = 0; i < rest.indices.size(); i += 3) {
            const auto* t = rest.indices.data() + i;
            const auto p = part[points[t[0]]];
            const auto within = [&](double margin) {
                return std::any_of(t, t + 3, [&](auto v) { return glm::all(glm::greaterThan(place(v), low - margin)) && glm::all(glm::lessThan(place(v), high + margin)); });
            };
            if (p == skin && within(.04)) around.insert(around.end(), t, t + 3);
            if (p != skin && within(.002)) inner_.insert(inner_.end(), t, t + 3);
        }
        mouth_ = patch_of(around);
        for (const auto v : mouth_.vertices) lip_.push_back(options.lips[v] > 0);
    }

    // Pairs of skin faces along an edge.
    for (std::size_t i = 0; i < rest.indices.size(); i += 3) if (part[points[rest.indices[i]]] == skin)
        skin_.insert(skin_.end(), rest.indices.begin() + std::ptrdiff_t(i), rest.indices.begin() + std::ptrdiff_t(i + 3));
    const auto edge = [&](std::size_t c) {
        const auto a = points[skin_[c]], b = points[skin_[c % 3 == 2 ? c - 2 : c + 1]];
        return std::pair{std::min(a, b), std::max(a, b)};
    };
    std::ranges::fill(start, 0u);
    for (std::size_t c = 0; c < skin_.size(); ++c) ++start[edge(c).first + 1];
    std::partial_sum(start.begin(), start.end(), start.begin());
    std::vector<std::array<std::uint32_t, 2>> sides(skin_.size());
    auto next = start;
    for (std::size_t c = 0; c < skin_.size(); ++c) {
        const auto [a, b] = edge(c);
        sides[next[a]++] = {b, static_cast<std::uint32_t>(c / 3)};
    }
    for (std::size_t v = 0; v < n; ++v) {
        const std::span around(sides.data() + start[v], start[v + 1] - start[v]);
        std::ranges::sort(around);
        for (std::size_t i = 0, end; i < around.size(); i = end) {
            for (end = i + 1; end < around.size() && around[end][0] == around[i][0];) ++end;
            if (end - i == 2) hinges_.push_back({around[i][1], around[i + 1][1]});
        }
    }
}

void Face::search(std::span<const vec3> positions, const cymcp::Cancellation& cancellation) {
    for (auto& eye : eyes_) {
        find_edge(eye, positions, side_, cancellation);
        eye.front = glm::normalize(dvec3(eye.forward.x, eye.forward.y, 0) + 1e-9 * eye.forward);
    }
    if (eyes_.size() != 2) return;
    auto front = glm::cross(dvec3(0, 0, 1), eyes_[1].centre - eyes_[0].centre);
    if (glm::dot(front, eyes_[0].forward + eyes_[1].forward) < 0) front = -front;
    if (glm::length(front) > 0) for (auto& eye : eyes_) eye.front = glm::normalize(front);
}

Face::Lids Face::lids(std::size_t which, std::span<const vec3> positions, const cymcp::Cancellation& cancellation, LidFaults* faults) const {
    const auto& eye = eyes_.at(which);
    const Dome dome(eye);
    // The outer side says where the lids are. A fold that opens in an expression may show other faces there.
    const auto skin = dome.draw(eye.lids, positions, cancellation), layer = dome.draw(eye.cover, positions, cancellation);
    const auto globe = dome.draw(eye.ball, positions, cancellation);
    Lids result;
    {
        constexpr int size = Dome::size;
        const int height = std::max(2, int(.001 / dome.pixel()));
        std::vector<double> edge, column(size), tops(2 * size, 1e30);
        std::vector<int> upper(size), lower(size);
        double lowest = 1e30, along = 1e30;
        std::vector<ScreenPoint> points;
        if (faults) for (const auto v : eye.cover.vertices) points.push_back(dome.at(dvec3(positions[v])));
        const auto place = [&](int x, int y, double gap) {
            LidFaults::Place result{{}, dome.direction(x + .5, y + .5), gap, x, y};
            const auto* corner = eye.cover.indices.data() + 3 * std::size_t(layer.triangle[std::size_t(y) * size + x]);
            for (std::size_t k = 0; k < 3; ++k) result.spot.vertices[k] = eye.cover.vertices[corner[k]];
            result.spot.weights = screen_weights(points[corner[0]], points[corner[1]], points[corner[2]], x + .5, y + .5);
            return result;
        };
        for (int x = 0; x < size; ++x) {
            constexpr double nothing = 1e30;
            const auto at = [&](int y) { return std::size_t(y) * size + x; };
            for (int y = 0; y < size; ++y)
                column[y] = eye.judged[at(y)] && skin.covered(at(y)) && globe.covered(at(y)) ? 1000 * (double(layer.depth[at(y)]) - globe.depth[at(y)]) : nothing;
            // A closed eye keeps a thin slit between the lids. Its sides do not count.
            int last = -1;
            for (int y = 0; y + height <= size; ++y) {
                const auto best = std::max_element(column.begin() + y, column.begin() + y + height);
                lowest = std::min(lowest, *best);
                if (faults && *best < faults->low && int(best - column.begin()) != last) last = int(best - column.begin()), faults->sunk.push_back(place(x, last, *best));
            }
            for (int y = 0; y < size;) {
                if (skin.covered(at(y))) { ++y; continue; }
                const int start = y;
                bool open = false;
                for (; y < size && !skin.covered(at(y)); ++y) open = open || eye.open[at(y)];
                for (const int way : {-1, 1}) if (const int side = way < 0 ? start - 1 : y; open && side >= 0 && side < size && column[side] < nothing) {
                    edge.push_back(column[side]);
                    if (faults) faults->edge.push_back(place(x, side, column[side]));
                    // Top of the edge, over the step.
                    int top = side;
                    for (int k = 1; k <= height / 4; ++k) if (const int near = side + k * way; near >= 0 && near < size && column[near] < nothing && column[near] > column[top]) top = near;
                    (way < 0 ? upper : lower)[std::size_t(x)] = top;
                    tops[std::size_t(x) * 2 + (way > 0)] = column[top];
                }
            }
        }
        // A lid may sink by its edge alone, on a strip too narrow for the test above. It counts over one millimetre of edge.
        for (const int side : {0, 1}) for (int x = 0; x + height <= size; ++x) {
            int best = x;
            for (int k = x; k < x + height; ++k) if (tops[std::size_t(k) * 2 + side] > tops[std::size_t(best) * 2 + side]) best = k;
            const double top = tops[std::size_t(best) * 2 + side];
            along = std::min(along, top);
            if (faults && faults->along && top < faults->low) faults->sunk.push_back(place(best, (side ? lower : upper)[std::size_t(best)], top));
        }
        if (lowest < 1e29) result.lowest = lowest;
        result.sunk_edge = along < 1e29 ? along : result.lowest;
        if (!edge.empty()) {
            std::ranges::nth_element(edge, edge.begin() + std::ptrdiff_t(edge.size() / 2));
            result.edge = edge[edge.size() / 2];
        }
    }

    const FrontView view(eye);
    RasterBuffer cover;
    const auto open = view.open(positions, cover, cancellation);
    int most = 0;
    for (int x = 0; x < FrontView::size; ++x) {
        int height = 0;
        for (int y = 0; y < FrontView::size; ++y) height += open[std::size_t(y) * FrontView::size + x];
        most = std::max(most, height);
    }
    result.opening = 1000 * most * view.pixel();
    return result;
}

Face::Lips Face::lips(std::span<const vec3> positions, const cymcp::Cancellation& cancellation, LipFaults* faults) const {
    Lips result;
    // Seen from the front, a slit lies between two sudden steps in depth.
    const auto flat = [&](std::uint32_t v) { const dvec3 p(positions[v]); return dvec3(glm::dot(p, lips_right_), glm::dot(p, lips_up_), glm::dot(p, lips_forward_)); };
    dvec3 low(1e30), high(-1e30);
    for (const auto v : lips_.vertices) low = glm::min(low, flat(v)), high = glm::max(high, flat(v));
    const double pixel = std::max(high.x - low.x, high.y - low.y) / 800;
    const int width = 1 + int((high.x - low.x) / pixel), height = 1 + int((high.y - low.y) / pixel);
    std::vector<ScreenPoint> screen;
    std::vector<std::uint32_t> indices(lips_.indices);
    const auto project = [&](std::uint32_t v) { const auto p = flat(v); return ScreenPoint((p.x - low.x) / pixel, (high.y - p.y) / pixel, p.z - high.z); };
    for (const auto v : lips_.vertices) screen.push_back(project(v));
    for (const auto v : inner_) indices.push_back(static_cast<std::uint32_t>(screen.size())), screen.push_back(project(v));
    const auto image = rasterize(screen, indices, width, height, cancellation);
    // The outline of the zone may be hollow. What lies outside it is no slit.
    const auto zone = rasterize(screen, lips_.indices, width, height, cancellation);
    const auto hole = enclosed(zone);
    constexpr double step = .001;
    for (int x = 0; x < width; ++x) {
        int entered = -1;
        bool on_lip = false, outside = false;
        double before = -1e30, level = 0, worst = 0;
        LipFaults::Slit slit;
        for (int y = 0; y < height; ++y) {
            const auto i = std::size_t(y) * width + x;
            const double depth = image.covered(i) ? image.depth[i] : -1e30;
            const bool lip = image.covered(i) && image.triangle[i] < lips_.indices.size() / 3;
            // From one lip to the other, over teeth or nothing.
            if (entered < 0) {
                if (on_lip && depth < before - step) level = before, entered = y, outside = false;
            } else if (lip && depth > before + step) {
                if (const double tall = (y - entered) * pixel * 1000; !outside && tall > worst) {
                    worst = tall;
                    const auto spot = [&](int row) {
                        const auto triangle = image.triangle[std::size_t(row) * width + x];
                        Spot s;
                        for (int k = 0; k < 3; ++k) s.vertices[std::size_t(k)] = lips_.vertices[lips_.indices[3 * std::size_t(triangle) + k]];
                        const auto at = [&](int k) { return screen[lips_.indices[3 * std::size_t(triangle) + k]]; };
                        s.weights = screen_weights(at(0), at(1), at(2), x + .5, row + .5);
                        return s;
                    };
                    slit = {spot(entered - 1), spot(y), tall};
                }
                entered = -1;
            } else if (lip && depth > level - step) entered = -1;
            outside = outside || (!zone.covered(i) && !hole[i]);
            before = depth;
            on_lip = lip;
        }
        result.opening = std::max(result.opening, worst);
        if (faults && worst > 0) faults->slits.push_back(slit);
    }

    // A point of a lip lies inside the other one when the skin ahead shows its back.
    auto mesh = std::make_shared<Mesh>();
    mesh->indices = mouth_.indices;
    mesh->vertices.resize(mouth_.vertices.size());
    for (std::size_t i = 0; i < mouth_.vertices.size(); ++i) mesh->vertices[i].position = positions[mouth_.vertices[i]];
    std::vector<dvec3> normals(mesh->vertices.size());
    const auto points = coincident_vertices(*mesh);
    const auto normal_of = [&](std::uint32_t triangle) {
        const auto at = [&](int k) { return dvec3(mesh->vertices[mesh->indices[3 * std::size_t(triangle) + k]].position); };
        return side_ * glm::cross(at(1) - at(0), at(2) - at(0));
    };
    for (std::uint32_t t = 0; t < mesh->indices.size() / 3; ++t) for (int k = 0; k < 3; ++k) normals[points[mesh->indices[3 * std::size_t(t) + k]]] += normal_of(t);
    for (std::size_t i = 0; i < normals.size(); ++i) mesh->vertices[i].normal = vec3(glm::normalize(normals[points[i]] + dvec3(0, 0, 1e-30)));
    const MeshSurface surface(mesh);
    std::mutex merge;
    parallel_blocks(mouth_.vertices.size(), 512, [&](std::size_t begin, std::size_t end) {
        double deepest = 0;
        std::vector<LipFaults::Crossing> own;
        for (auto i = begin; i < end; ++i) if (lip_[i] && points[i] == i) {
            if (!(i % 1024)) cancellation.check();
            const auto& v = mesh->vertices[i];
            const auto ahead = surface.ray(v.position + 1e-6f * v.normal, v.normal);
            if (!ahead || glm::dot(normal_of(ahead->triangle), dvec3(v.normal)) <= 0) continue;
            const auto other = surface.nearest(v.position, .01f, -v.normal, .3f);
            if (!other) continue;
            const auto n = glm::normalize(normal_of(other->triangle));
            const double depth = std::min(glm::dot(n, dvec3(other->vertex.position) - dvec3(v.position)), double(glm::distance(other->vertex.position, v.position)));
            deepest = std::max(deepest, depth);
            if (faults && depth > 0) own.push_back({mouth_.vertices[i], dvec3(v.normal), depth * 1000});
        }
        std::lock_guard lock(merge);
        if (faults) faults->crossings.insert(faults->crossings.end(), own.begin(), own.end());
        result.crossing = std::max(result.crossing, deepest * 1000);
    });
    return result;
}

std::size_t Face::folds(std::span<const vec3> positions) const {
    std::vector<vec3> normals(skin_.size() / 3);
    parallel_blocks(normals.size(), 32768, [&](std::size_t begin, std::size_t end) {
        for (auto f = begin; f < end; ++f) {
            const auto a = positions[skin_[3 * f]], b = positions[skin_[3 * f + 1]], c = positions[skin_[3 * f + 2]];
            const auto n = glm::cross(dvec3(b) - dvec3(a), dvec3(c) - dvec3(a));
            const double length = glm::length(n);
            // Slivers have no reliable side.
            normals[f] = length > 2e-10 ? vec3(n / length) : vec3(0);
        }
    });
    std::atomic_size_t count{};
    parallel_blocks(hinges_.size(), 32768, [&](std::size_t begin, std::size_t end) {
        std::size_t own = 0;
        for (auto i = begin; i < end; ++i) own += glm::dot(normals[hinges_[i][0]], normals[hinges_[i][1]]) < -.5f;
        count += own;
    });
    return count;
}
} // namespace meshshade
