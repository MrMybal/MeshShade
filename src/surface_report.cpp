// SPDX-License-Identifier: GPL-3.0-or-later
// Texture stretching and material borders, located on the mesh.
#include "meshshade/session.hpp"
#include "weld.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <map>

namespace meshshade {
namespace {
using cymcp::Json;
using glm::dvec2;
using glm::dvec3;
using Id = std::uint32_t;

Json place(dvec3 p) { return Json::array({p.x, p.y, p.z}); }

std::vector<Id> triangle_faces(const Mesh& mesh) {
    std::vector<Id> result;
    result.reserve(mesh.indices.size() / 3);
    for (Id face = 0; face < mesh.face_count(); ++face) result.insert(result.end(), mesh.face_width(face) / 3, face);
    return result;
}
} // namespace

Json uv_stretch(const Mesh& mesh, std::span<const UvTransform> transforms, const std::vector<glm::vec2>* channel, double threshold,
                std::size_t limit, const cymcp::Cancellation& cancellation) {
    struct Entry { double ratio, area, density; Id triangle; };
    std::map<Id, std::vector<Entry>> slots;
    std::map<Id, std::pair<std::size_t, double>> flat;
    const auto faces = triangle_faces(mesh);
    const auto corner = [&](std::size_t i) {
        const auto v = mesh.indices[i];
        return dvec2(channel ? channel->at(v) : mesh.vertices[v].uv);
    };
    const auto point = [&](std::size_t i) { return dvec3(mesh.vertices[mesh.indices[i]].position); };
    for (Id t = 0; t < faces.size(); ++t) {
        if (!(t & 0xFFFF)) cancellation.check();
        const auto slot = mesh.slot(faces[t]);
        const auto& transform = transforms[slot];
        const auto apply = [&](dvec2 uv) {
            uv *= transform.scale;
            const auto c = std::cos(transform.rotation), s = std::sin(transform.rotation);
            return dvec2(c * uv.x + s * uv.y, c * uv.y - s * uv.x);
        };
        const auto a = point(3 * t), e = point(3 * t + 1) - a, f = point(3 * t + 2) - a;
        const double area = glm::length(glm::cross(e, f)) * .5;
        if (!(area > 0)) continue;
        const auto o = apply(corner(3 * t)), u = apply(corner(3 * t + 1)) - o, v = apply(corner(3 * t + 2)) - o;
        const double determinant = u.x * v.y - u.y * v.x;
        if (std::abs(determinant) <= 1e-14 * std::max(glm::dot(u, u), glm::dot(v, v)) || determinant == 0) {
            auto& [count, total] = flat[slot];
            ++count;
            total += area;
            slots[slot].push_back({std::numeric_limits<double>::infinity(), area, 0, t});
            continue;
        }
        // Directions of one texture unit on the surface, then the ratio of the singular values.
        const auto x = (e * v.y - f * u.y) / determinant, y = (f * u.x - e * v.x) / determinant;
        const double half = (glm::dot(x, x) + glm::dot(y, y)) * .5, size = glm::length(glm::cross(x, y));
        const double q = std::max(1., half / size);
        slots[slot].push_back({q + std::sqrt(q * q - 1), area, 1 / std::sqrt(size), t});
    }
    auto materials = Json::array();
    for (auto& [slot, entries] : slots) {
        std::ranges::sort(entries, [](const Entry& a, const Entry& b) { return a.ratio != b.ratio ? a.ratio < b.ratio : a.triangle < b.triangle; });
        double total = 0, over = 0, sum = 0;
        for (const auto& e : entries) { total += e.area; if (e.ratio >= threshold) over += e.area; }
        const auto finite = [](double v) { return std::isfinite(v) ? Json(v) : Json(nullptr); };
        const auto percentile = [&](double part) {
            sum = 0;
            for (const auto& e : entries) if ((sum += e.area) >= total * part) return finite(e.ratio);
            return finite(entries.back().ratio);
        };
        Json item{{"slot", slot}, {"triangles", entries.size()}, {"area_m2", total}, {"stretched_share", over / total},
                  {"median", percentile(.5)}, {"p95", percentile(.95)}, {"p99", percentile(.99)}, {"max", finite(entries.back().ratio)}};
        if (flat.contains(slot)) item["collapsed"] = {{"triangles", flat[slot].first}, {"area_m2", flat[slot].second}};
        std::vector<std::pair<double, double>> density;
        for (const auto& e : entries) if (std::isfinite(e.ratio)) density.push_back({e.density, e.area});
        if (!density.empty()) {
            std::ranges::sort(density);
            double all = 0;
            for (const auto& d : density) all += d.second;
            const auto at = [&](double part) {
                double running = 0;
                for (const auto& d : density) if ((running += d.second) >= all * part) return d.first;
                return density.back().first;
            };
            item["tiles_per_m"] = {{"p5", at(.05)}, {"median", at(.5)}, {"p95", at(.95)}};
        }
        // Largest stretched triangles first, a sliver is rarely what shows.
        std::vector<Entry> worst;
        for (const auto& e : entries) if (e.ratio >= threshold) worst.push_back(e);
        const auto count = std::min(limit, worst.size());
        std::partial_sort(worst.begin(), worst.begin() + std::ptrdiff_t(count), worst.end(),
                          [](const Entry& a, const Entry& b) { return a.area != b.area ? a.area > b.area : a.triangle < b.triangle; });
        auto samples = Json::array();
        for (std::size_t i = 0; i < count; ++i) {
            const auto t = worst[i].triangle;
            samples.push_back({{"triangle", t}, {"face", faces[t]}, {"ratio", finite(worst[i].ratio)}, {"area_m2", worst[i].area},
                               {"position", place((point(3 * t) + point(3 * t + 1) + point(3 * t + 2)) / 3.)}});
        }
        item["samples"] = std::move(samples);
        materials.push_back(std::move(item));
    }
    return materials;
}

Json clean_material_borders(Mesh& mesh, double angle, std::size_t limit, const cymcp::Cancellation& cancellation) {
    Json report{{"border_edges", 0}, {"saw_edges", 0}, {"samples", Json::array()}};
    if (mesh.face_materials.empty()) return report;
    const auto faces = triangle_faces(mesh);
    const auto points = coincident_vertices(mesh);
    const auto position = [&](Id v) { return dvec3(mesh.vertices[v].position); };
    const auto id = [&](std::size_t corner) { return points[mesh.indices[corner]]; };
    struct Edge { Id low, high, corner; };
    std::vector<Edge> edges;
    edges.reserve(mesh.indices.size());
    for (Id c = 0; c < mesh.indices.size(); ++c) {
        const auto a = id(c), b = id(c % 3 == 2 ? c - 2 : c + 1);
        edges.push_back({std::min(a, b), std::max(a, b), c});
    }
    std::ranges::sort(edges, [](const Edge& a, const Edge& b) { return std::tie(a.low, a.high, a.corner) < std::tie(b.low, b.high, b.corner); });
    cancellation.check();
    std::vector<Id> across(mesh.indices.size(), UINT32_MAX);
    for (std::size_t i = 0, end; i < edges.size(); i = end) {
        for (end = i + 1; end < edges.size() && edges[end].low == edges[i].low && edges[end].high == edges[i].high;) ++end;
        if (end == i + 2) { across[edges[i].corner] = edges[i + 1].corner; across[edges[i + 1].corner] = edges[i].corner; }
    }
    const auto slot = [&](Id t) { return mesh.face_materials[faces[t]]; };
    const auto normal = [&](Id t) {
        const auto a = position(id(3 * t));
        const auto n = glm::cross(position(id(3 * t + 1)) - a, position(id(3 * t + 2)) - a);
        return n / std::max(1e-300, glm::length(n));
    };
    const auto length = [&](Id c) { return glm::distance(position(id(c)), position(id(c % 3 == 2 ? c - 2 : c + 1))); };
    const auto longest = [&](Id c) {
        const auto t = c / 3 * 3;
        for (Id k = 0; k < 3; ++k) if (t + k != c && length(t + k) >= length(c) * .9999) return false;
        return true;
    };
    std::map<Id, std::vector<Id>> border; // Point to the opposite ends of its border edges.
    std::vector<Id> diagonals;
    std::size_t total = 0;
    for (Id c = 0; c < across.size(); ++c) {
        const auto other = across[c];
        if (other == UINT32_MAX || other < c || slot(c / 3) == slot(other / 3)) continue;
        ++total;
        const auto a = id(c), b = id(c % 3 == 2 ? c - 2 : c + 1);
        border[a].push_back(b);
        border[b].push_back(a);
        if (mesh.face_width(faces[c / 3]) == 3 && mesh.face_width(faces[other / 3]) == 3 && longest(c) && longest(other) &&
            glm::dot(normal(c / 3), normal(other / 3)) > std::cos(glm::radians(angle))) diagonals.push_back(c);
    }
    // A diagonal is a tooth only when the border turns at one of its ends. A straight cut is left alone.
    std::vector<Id> teeth;
    for (const auto c : diagonals) {
        const auto a = id(c), b = id(c % 3 == 2 ? c - 2 : c + 1);
        const auto turns = [&](Id from, Id to) {
            const auto direction = glm::normalize(position(to) - position(from));
            const auto& next = border[to];
            return next.size() == 2 && std::ranges::all_of(next, [&](Id p) {
                return p == from || glm::dot(glm::normalize(position(p) - position(to)), direction) < std::cos(glm::radians(20.));
            });
        };
        if (turns(a, b) || turns(b, a)) teeth.push_back(c);
    }
    std::vector<std::pair<Id, Id>> changes;
    for (const auto c : teeth) {
        const auto s = c / 3, t = across[c] / 3;
        // Give both halves the material sharing the longer outline with their neighbours.
        double first = 0, second = 0;
        for (const auto [tri, skip] : {std::pair{s, c}, std::pair{t, across[c]}})
            for (Id k = 3 * tri; k < 3 * tri + 3; ++k) {
                if (k == skip || across[k] == UINT32_MAX) continue;
                const auto neighbour = slot(across[k] / 3);
                if (neighbour == slot(s)) first += length(k);
                if (neighbour == slot(t)) second += length(k);
            }
        const bool keep = first != second ? first > second : slot(s) < slot(t);
        changes.push_back({faces[keep ? t : s], slot(keep ? s : t)});
        if (report["samples"].size() < limit) {
            const auto a = position(id(c)), b = position(id(c % 3 == 2 ? c - 2 : c + 1));
            report["samples"].push_back({{"faces", {faces[s], faces[t]}}, {"slots", {slot(s), slot(t)}}, {"position", place((a + b) * .5)}, {"length_m", glm::distance(a, b)}});
        }
    }
    for (const auto& [face, value] : changes) mesh.face_materials[face] = value;
    report["border_edges"] = total;
    report["saw_edges"] = teeth.size();
    report["faces_changed"] = changes.size();
    return report;
}

} // namespace meshshade
