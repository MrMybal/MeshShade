// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/retopology.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <limits>
#include <set>
#include <unordered_map>

namespace meshshade {
namespace {
using glm::vec3;
using cymcp::Error;
using Index = std::uint32_t;

std::uint64_t edge_key(Index a, Index b) {
    return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
}

vec3 face_normal(const Retopology& draft, const MeshFace& face) {
    const auto at = [&](int i) { return draft.points.at(face.vertices[i]).position; };
    const auto a = at(0), b = at(1), c = at(2);
    auto first = glm::cross(b - a, c - a);
    const auto edge = glm::dot(b - a, b - a) + glm::dot(c - a, c - a);
    const auto min_area = std::max(1e-20f, edge * edge * 1e-12f);
    if (glm::dot(first, first) <= min_area)
        throw Error("RetopoFace", "The points do not span a face");
    if (face.size == 4) {
        const auto second = glm::cross(c - a, at(3) - a);
        if (glm::dot(second, second) <= min_area || glm::dot(first, second) <= 0)
            throw Error("RetopoFace", "Choose the four corners in perimeter order");
        first += second;
    }
    return first;
}

struct Edge {
    Index first, second;
    unsigned count;
};

class Topology {
public:
    void insert(const Retopology& draft, MeshFace& face, bool orient) {
        if (face.size != 3 && face.size != 4) throw Error("RetopoFace", "Choose three or four points");
        auto key = face.vertices;
        std::sort(key.begin(), key.begin() + face.size);
        if (key[face.size - 1] >= draft.points.size() ||
            std::adjacent_find(key.begin(), key.begin() + face.size) != key.begin() + face.size)
            throw Error("RetopoFace", "The face contains an invalid or repeated point");
        if (face.size == 3) key[3] = std::numeric_limits<Index>::max();
        if (polygons_.contains(key)) throw Error("RetopoFace", "That face already exists");
        const auto normal = face_normal(draft, face);
        std::optional<bool> flip;
        for (unsigned i = 0; i < face.size; ++i) {
            const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size];
            const auto previous = edges.find(edge_key(a, b));
            if (previous == edges.end()) continue;
            if (previous->second.count >= 2)
                throw Error("RetopoEdge", "A shared edge already has two faces");
            const bool reversed = previous->second.first == a;
            if ((flip && *flip != reversed) || (!orient && reversed))
                throw Error("RetopoWinding", "Adjacent faces have incompatible winding");
            flip = reversed;
        }
        vec3 target(0);
        for (unsigned i = 0; i < face.size; ++i) target += draft.points[face.vertices[i]].normal;
        if (orient && flip.value_or(glm::dot(normal, target) < 0))
            std::reverse(face.vertices.begin() + 1, face.vertices.begin() + face.size);
        polygons_.insert(key);
        for (unsigned i = 0; i < face.size; ++i) {
            const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size];
            ++edges.try_emplace(edge_key(a, b), Edge{a, b, 0}).first->second.count;
        }
    }

    std::unordered_map<std::uint64_t, Edge> edges;
private:
    std::set<std::array<Index, 4>> polygons_;
};
}

void append_retopology_faces(Retopology& draft, std::span<const MeshFace> faces) {
    if (draft.faces.size() + faces.size() > retopo_limit) throw Error("RetopoLimit", "Too many cage faces");
    Topology topology;
    for (auto face : draft.faces) topology.insert(draft, face, false);
    for (auto face : faces) {
        face.material = 0; // The finished cage has one material, whatever mesh it started from.
        topology.insert(draft, face, true);
        draft.faces.push_back(face);
    }
}

void check_retopology(const Retopology& draft) {
    if (draft.points.size() > retopo_limit || draft.faces.size() > retopo_limit)
        throw Error("RetopoLimit", "The cage exceeds the topology limit");
    Topology topology;
    for (auto face : draft.faces) topology.insert(draft, face, false);
}

void relax_retopology(Retopology& draft, const MeshSurface& surface, std::span<const Index> points,
                      unsigned iterations, float factor, bool keep_boundary, const cymcp::Cancellation& cancellation) {
    Topology topology;
    for (auto face : draft.faces) topology.insert(draft, face, false);
    std::vector<std::vector<Index>> neighbors(draft.points.size());
    std::vector<bool> border(draft.points.size());
    std::vector<bool> enabled(draft.points.size(), points.empty());
    for (const auto point : points) enabled.at(point) = true;
    for (const auto& [key, edge] : topology.edges) {
        neighbors[edge.first].push_back(edge.second);
        neighbors[edge.second].push_back(edge.first);
        if (edge.count == 1) border[edge.first] = border[edge.second] = true;
    }
    for (auto& list : neighbors) std::ranges::sort(list);
    for (unsigned step = 0; step < iterations; ++step) {
        cancellation.check();
        auto next = draft.points;
        for (std::size_t i = 0; i < draft.points.size(); ++i) {
            if (!enabled[i] || neighbors[i].empty() || (keep_boundary && border[i])) continue;
            vec3 center(0);
            for (const auto neighbor : neighbors[i]) center += draft.points[neighbor].position;
            center /= static_cast<float>(neighbors[i].size());
            const auto desired = glm::mix(draft.points[i].position, center, factor);
            if (const auto projected = surface.nearest(desired, glm::length(desired - draft.points[i].position) + .02f))
                next[i] = projected->vertex;
        }
        draft.points = std::move(next);
    }
    check_retopology(draft);
}

Mesh retopology_mesh(const Retopology& draft) {
    if (draft.faces.empty()) throw Error("RetopoEmpty", "Create at least one face before finishing the cage");
    check_retopology(draft);
    Mesh mesh;
    std::vector<Index> remap(draft.points.size(), std::numeric_limits<Index>::max());
    for (auto face : draft.faces) {
        for (unsigned i = 0; i < face.size; ++i) {
            const auto at = face.vertices[i];
            if (remap[at] == std::numeric_limits<Index>::max()) {
                remap[at] = static_cast<Index>(mesh.vertices.size());
                auto point = draft.points[at];
                point.position += point.normal * draft.offset;
                mesh.vertices.push_back(point);
            }
            face.vertices[i] = remap[at];
        }
        append_face(mesh, face);
    }
    calculate_normals(mesh);
    return mesh;
}

} // namespace meshshade
