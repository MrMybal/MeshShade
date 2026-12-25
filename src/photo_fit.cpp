// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/photo.hpp"
#include "dense.hpp"
#include "parallel.hpp"
#include "smooth_field.hpp"
#include "weld.hpp"
#include <cymcp/mcp.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <sstream>

namespace meshshade {
using cymcp::Error;
using glm::dvec2;
using glm::dvec3;
using glm::vec3;

namespace {
// Displacement asked for along one direction, at one place of the surface.
struct Pull {
    std::size_t place{};
    dvec3 gradient{};      // Millimetres on the photo for one centimetre of the model.
    double missing{};      // Millimetres.
    double weight{};
    std::size_t view{};
    std::string name;
};

double quadratic_mean(const ContourGap& gap) {
    double sum = 0;
    std::size_t count = 0;
    for (const auto& s : gap.samples) if (s.found) sum += s.gap * s.gap, ++count;
    return count ? std::sqrt(sum / double(count)) : 0;
}

// Faces turned over by the displacement.
std::vector<std::size_t> turned_faces(const Mesh& before, const Mesh& after) {
    std::vector<std::size_t> found;
    std::mutex merge;
    parallel_blocks(before.indices.size() / 3, 65536, [&](std::size_t begin, std::size_t end) {
        std::vector<std::size_t> own;
        for (auto i = 3 * begin; i < 3 * end; i += 3) {
            const auto normal = [&](const Mesh& mesh) {
                const auto at = [&](int k) { return dvec3(mesh.vertices[mesh.indices[i + k]].position); };
                return glm::cross(at(1) - at(0), at(2) - at(0));
            };
            if (glm::dot(normal(before), normal(after)) < 0) own.push_back(i);
        }
        std::lock_guard lock(merge);
        found.insert(found.end(), own.begin(), own.end());
    });
    std::ranges::sort(found);
    return found;
}

// A nearly flat triangle, a few micrometres high, turns over with the slightest bend. Its corners then move together.
std::size_t keep_facing(const Mesh& before, Mesh& after, std::vector<vec3>& moves, std::span<const float> freedom) {
    auto turned = turned_faces(before, after);
    if (turned.empty()) return 0;
    const auto points = coincident_vertices(before);
    std::vector<unsigned char> held(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) if (!(freedom[i] > 0)) held[points[i]] = 1;
    for (int turn = 0; turn < 30 && !turned.empty(); ++turn) {
        for (const auto i : turned) {
            const std::array t{points[before.indices[i]], points[before.indices[i + 1]], points[before.indices[i + 2]]};
            const auto together = held[t[0]] || held[t[1]] || held[t[2]] ? vec3(0) : (moves[t[0]] + moves[t[1]] + moves[t[2]]) / 3.f;
            for (const auto v : t) moves[v] = together;
        }
        for (std::size_t i = 0; i < points.size(); ++i) {
            moves[i] = moves[points[i]];
            after.vertices[i].position = before.vertices[i].position + moves[i];
        }
        turned = turned_faces(before, after);
    }
    return turned.size();
}
} // namespace

PhotoFit fit_photos(PhotoSet& set, std::span<const std::size_t> chosen, const Mesh& mesh, std::span<const float> freedom,
                    const std::function<std::vector<float>(const std::string&)>& zone_of, const PhotoFitOptions& options,
                    const cymcp::Cancellation& cancellation) {
    PhotoFit result;
    SmoothField field(mesh, freedom, cancellation);
    field.prepare(options.stiffness, .004);
    const auto n = field.size();
    result.nodes = n;
    result.spacing_mm = field.spacing() * 1000;

    const auto listed = [](const std::vector<std::string>& names, const std::string& name) { return std::ranges::find(names, name) != names.end(); };
    struct Traced { const PhotoContour* contour; std::vector<float> zone; };
    std::vector<std::vector<Traced>> traced(chosen.size());
    std::vector<std::vector<unsigned char>> marks(chosen.size());
    for (std::size_t v = 0; v < chosen.size(); ++v) {
        const auto& view = set.views[chosen[v]];
        auto& report = result.views.emplace_back();
        report.name = view.name;
        for (const auto& contour : view.contours) if (options.contours.empty() || listed(options.contours, contour.name)) {
            traced[v].push_back({&contour, contour.zone.empty() ? std::vector<float>{} : zone_of(contour.zone)});
            report.contours.push_back({contour.name});
        }
        for (const auto& mark : view.landmarks) marks[v].push_back(!options.landmarks || listed(*options.landmarks, mark.name));
    }

    // The other side of each free node. One without an equal partner keeps its own displacement.
    struct Partner { SmoothField::Shares shares; double amount{}; };
    std::vector<Partner> partners;
    if (options.keep_asymmetry < 1) {
        const MeshSurface surface(std::shared_ptr<const Mesh>(std::shared_ptr<void>{}, &mesh));
        partners.resize(n);
        parallel_blocks(n, 256, [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                auto p = mesh.vertices[field.vertex(i)].position;
                p[options.mirror_axis] = 2 * options.plane - p[options.mirror_axis];
                const auto hit = surface.nearest(p, .02f);
                if (!hit) continue;
                const auto* t = mesh.indices.data() + 3 * std::size_t(hit->triangle);
                const double there = hit->weights.x * freedom[t[0]] + hit->weights.y * freedom[t[1]] + hit->weights.z * freedom[t[2]];
                partners[i] = {field.shares(hit->triangle, dvec3(hit->weights)), std::min(1., there / std::max(1e-6, double(freedom[field.vertex(i)])))};
            }
        });
    }

    auto moved = mesh;
    std::vector<dvec3> nodes(n);
    const auto mirrored = [&](dvec3 d) { d[options.mirror_axis] = -d[options.mirror_axis]; return d; };
    // First, during and last write a different part of the report.
    enum class Turn { first, during, last };
    const auto measure = [&](Turn turn, std::vector<Pull>* pulls, std::vector<SmoothField::Shares>* places, std::vector<dvec3>* spots) {
        for (std::size_t v = 0; v < chosen.size(); ++v) {
            cancellation.check();
            const auto& view = set.views[chosen[v]];
            const PhotoProjection projection(set, view.camera);
            auto& report = result.views[v];
            double sum = 0;
            std::size_t used = 0;
            const auto errors = landmark_errors(set, view, moved);
            for (std::size_t m = 0; m < errors.size(); ++m) if (marks[v][m]) {
                sum += errors[m].mm * errors[m].mm;
                ++used;
                if (!pulls) continue;
                const auto& mark = view.landmarks[m];
                SmoothField::Shares shares;
                for (int k = 0; k < 3; ++k) if (mark.point.weights[k] != 0)
                    for (const auto& s : field.vertex_shares(mark.point.vertices[k])) shares.push_back({s.node, s.weight * mark.point.weights[k]});
                if (shares.empty()) continue;
                const auto at = anchor_position(moved, mark.point);
                const auto slope = projection.derivative(at);
                const double mm = 10 / view.camera.scale;
                const auto missing = (mark.pixel - errors[m].model) * mm;
                for (int k = 0; k < 2; ++k) pulls->push_back({places->size(), slope[k] * .01 * mm, missing[k], mark.weight, v, mark.name});
                places->push_back(std::move(shares));
                spots->push_back(at);
            }
            const auto note = [&](double& before, double& after, double value) {
                if (turn == Turn::first) before = value;
                if (turn == Turn::last) after = value;
            };
            note(report.landmarks_before, report.landmarks_after, used ? std::sqrt(sum / double(used)) : 0);
            if (traced[v].empty()) continue;
            const auto points = projection.all(moved);
            for (std::size_t c = 0; c < traced[v].size(); ++c) {
                const auto& [contour, zone] = traced[v][c];
                const auto gap = measure_contour(moved, points, projection, *contour, zone, {.spacing = 2}, cancellation);
                note(report.contours[c].before, report.contours[c].after, quadratic_mean(gap));
                if (pulls) for (const auto& s : gap.samples) if (s.found) {
                    auto shares = field.shares(s.triangle, dvec3(s.weights));
                    if (shares.empty()) continue;
                    const auto* t = moved.indices.data() + 3 * std::size_t(s.triangle);
                    const auto at = s.weights.x * moved.vertices[t[0]].position + s.weights.y * moved.vertices[t[1]].position + s.weights.z * moved.vertices[t[2]].position;
                    const auto slope = projection.derivative(at);
                    const double mm = 10 / projection.scale_at(projection(at));
                    // The usual weight belongs to one point every four millimetres.
                    pulls->push_back({places->size(), (s.normal.x * slope[0] + s.normal.y * slope[1]) * .01 * mm, -s.gap, .8 * std::sqrt(s.length / 4), v, contour->name});
                    places->push_back(std::move(shares));
                    spots->push_back(at);
                }
            }
        }
    };

    for (int pass = 0; pass < options.passes; ++pass) {
        std::vector<Pull> pulls;
        std::vector<SmoothField::Shares> places;
        std::vector<dvec3> spots;
        measure(pass ? Turn::during : Turn::first, &pulls, &places, &spots);
        if (pulls.empty()) throw Error("PhotoFit", "No landmark or contour touches the part that can move");
        result.constraints = pulls.size();
        // The large matrix never changes. Each pass only solves a system of the size of the constraints.
        std::vector<double> response(places.size() * n);
        parallel_blocks(places.size(), 4, [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                cancellation.check();
                const std::span row(response.data() + i * n, n);
                for (const auto& s : places[i]) row[s.node] += s.weight;
                field.solve(row);
            }
        });
        const auto m = pulls.size();
        std::vector<double> matrix(m * m), right(m);
        parallel_blocks(m, 16, [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                const auto& a = pulls[i];
                dvec3 now(0);
                for (const auto& s : places[a.place]) now += double(s.weight) * nodes[s.node];
                right[i] = a.weight * (a.missing + glm::dot(a.gradient, now));
                for (std::size_t j = 0; j <= i; ++j) {
                    const auto& b = pulls[j];
                    const double g = glm::dot(a.gradient, b.gradient) * a.weight * b.weight;
                    double sum = 0;
                    if (g != 0) for (const auto& s : places[a.place]) sum += s.weight * response[b.place * n + s.node];
                    matrix[i * m + j] = g * sum + (i == j);
                }
            }
        });
        if (!cholesky(matrix, m)) throw Error("PhotoFit", "The landmarks and contours contradict each other");
        cholesky_solve(matrix, m, right);
        std::ranges::fill(nodes, dvec3(0));
        for (std::size_t i = 0; i < m; ++i) {
            const auto force = pulls[i].gradient * (pulls[i].weight * right[i]);
            const auto* row = response.data() + pulls[i].place * n;
            for (std::size_t k = 0; k < n; ++k) nodes[k] += force * row[k];
        }
        if (!partners.empty()) {
            const auto own = nodes;
            for (std::size_t i = 0; i < n; ++i) if (partners[i].amount > 0) {
                dvec3 other(0);
                for (const auto& s : partners[i].shares) other += double(s.weight) * own[s.node];
                nodes[i] += (mirrored(other) - own[i]) * ((.5 - .5 * options.keep_asymmetry) * partners[i].amount);
            }
        }
        auto metres = nodes;
        for (auto& d : metres) d *= .01;
        result.moves = field.spread(metres);
        std::size_t furthest = 0;
        for (std::size_t i = 0; i < result.moves.size(); ++i) {
            moved.vertices[i].position = mesh.vertices[i].position + result.moves[i];
            if (glm::length(result.moves[i]) > glm::length(result.moves[furthest])) furthest = i;
        }
        result.max_move_mm = 1000 * glm::length(result.moves[furthest]);
        if (!(result.max_move_mm <= options.max_move)) {
            const Pull* nearest = &pulls.front();
            const auto away = [&](const Pull& p) { return glm::distance(spots[p.place], dvec3(moved.vertices[furthest].position)); };
            for (const auto& p : pulls) if (away(p) < away(*nearest)) nearest = &p;
            std::ostringstream text;
            text.precision(1);
            text << std::fixed << "The model moves by " << result.max_move_mm << " mm near " << nearest->name << " on photo " << result.views[nearest->view].name
                 << ". Check where it is placed, or raise max_move_mm";
            throw Error("PhotoFit", text.str());
        }
        std::vector<std::size_t> refined;
        for (const auto v : chosen) if (set.views[v].landmarks.size() >= 6) refined.push_back(v);
        if (!refined.empty()) solve_photos(set, refined, moved, {}, 0, cancellation);
    }
    result.flipped_faces = keep_facing(mesh, moved, result.moves, freedom);
    measure(Turn::last, nullptr, nullptr, nullptr);
    double sum = 0;
    std::size_t count = 0;
    for (const auto& d : result.moves) if (d != vec3(0)) sum += glm::length(d), ++count;
    result.mean_move_mm = count ? 1000 * sum / double(count) : 0;
    return result;
}
} // namespace meshshade
