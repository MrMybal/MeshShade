// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/geometry.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace meshshade {

// Classify signed dihedrals on welded positions so UV islands, hard normals and
// material boundaries do not split the adjacency graph. Keep source indices intact.
Mesh edge_wear_mesh(const Mesh& source, bool support_edges) {
    using glm::vec3;
    const auto& verts = source.vertices;
    if (verts.empty()) return source;
    vec3 lo = verts[0].position, hi = lo;
    for (const auto& v : verts) {
        lo = glm::min(lo, v.position);
        hi = glm::max(hi, v.position);
    }
    const float scale = 1.e6f / std::max(1.e-6f, glm::length(hi - lo));
    std::vector<std::array<int, 3>> cells;
    cells.reserve(verts.size());
    for (const auto& v : verts) {
        const vec3 p = glm::round((v.position - lo) * scale);
        cells.push_back({int(p.x), int(p.y), int(p.z)});
    }
    std::vector<std::uint32_t> order(verts.size()), welded(verts.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](auto a, auto b) { return cells[a] < cells[b]; });
    auto first = order.front();
    for (auto v : order) {
        if (cells[v] != cells[first]) first = v;
        welded[v] = first;
    }

    struct Edge { std::uint32_t a, b, face, side; };
    const auto faces = mesh_faces(source);
    std::vector<Edge> edges;
    edges.reserve(source.indices.size());
    std::vector<vec3> normals(faces.size(), vec3(0));
    std::vector<std::array<float, 4>> weights(faces.size());
    for (std::uint32_t i = 0; i < faces.size(); ++i) {
        const auto& f = faces[i];
        const auto origin = verts[f.vertices[0]].position;
        vec3 n(0);
        for (unsigned j = 0; j < f.size; ++j) {
            const auto v = f.vertices[j], w = f.vertices[(j + 1) % f.size];
            n += glm::cross(verts[v].position - origin, verts[w].position - origin);
            if (welded[v] != welded[w]) edges.push_back({welded[v], welded[w], i, j});
        }
        if (glm::length(n) > 1e-18f) normals[i] = glm::normalize(n);
    }
    const auto key = [](const Edge& e) {
        return (std::uint64_t(std::min(e.a, e.b)) << 32) | std::max(e.a, e.b);
    };
    std::ranges::sort(edges, {}, key);
    std::vector<float> vertex(verts.size());
    for (std::size_t i = 0; i < edges.size();) {
        const auto& a = edges[i];
        auto end = i + 1;
        while (end < edges.size() && key(edges[end]) == key(a)) ++end;
        // Boundaries, inconsistent winding and non-manifold junctions have no reliable sign.
        if (end == i + 2 && a.a == edges[i + 1].b) {
            const auto& b = edges[i + 1];
            const vec3 u = normals[a.face], v = normals[b.face];
            const auto axis = verts[a.b].position - verts[a.a].position;
            if (glm::dot(glm::cross(u, v), axis) > 0) {
                // Ignore smooth tessellation below 10 degrees, reach full strength near 75.
                const float value = 1.f - glm::smoothstep(.258819f, .984808f, glm::dot(u, v));
                weights[a.face][a.side] = weights[b.face][b.side] = value;
                vertex[a.a] = std::max(vertex[a.a], value);
                vertex[a.b] = std::max(vertex[a.b], value);
            }
        }
        i = end;
    }

    std::size_t count = verts.size(), indices = source.indices.size();
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (*std::ranges::max_element(weights[i]) <= 0) continue;
        count += 3 * faces[i].size;
        indices += 6 * faces[i].size;
    }
    // A sparse cube has only corner samples. A matching inner ring keeps its
    // center clean. Never change skinned topology or overshoot the mesh budget.
    if (!support_edges || !fits_generation(count, indices)) {
        auto mesh = source;
        for (std::size_t i = 0; i < verts.size(); ++i) mesh.vertices[i].wear = vertex[welded[i]];
        return mesh;
    }
    Mesh out;
    out.vertices.reserve(count);
    out.vertices = verts;
    out.uv_present = source.uv_present;
    out.colors = source.colors;
    for (const auto layer : Mesh::extra_uvs()) out.*layer = source.*layer;
    out.indices.reserve(indices);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto& f = faces[i];
        if (*std::ranges::max_element(weights[i]) <= 0) {
            append_face(out, f);
            continue;
        }
        Vertex center{};
        for (unsigned j = 0; j < f.size; ++j) {
            const auto& v = verts[f.vertices[j]];
            center.position += v.position / float(f.size);
            center.uv += v.uv / float(f.size);
            center.normal += v.normal / float(f.size);
            center.mask += v.mask / float(f.size);
        }
        MeshFace inner = f;
        for (unsigned j = 0; j < f.size; ++j) {
            auto v = verts[f.vertices[j]];
            v.position = glm::mix(v.position, center.position, .12f);
            v.uv = glm::mix(v.uv, center.uv, .12f);
            v.normal = glm::mix(v.normal, center.normal, .12f);
            v.mask = glm::mix(v.mask, center.mask, .12f);
            inner.vertices[j] = static_cast<std::uint32_t>(out.vertices.size());
            out.vertices.push_back(v);
            const auto inner_point = [&](const auto& layer, auto& dest) {
                if (layer.empty()) return;
                auto mean = layer[f.vertices[0]];
                for (unsigned k = 1; k < f.size; ++k) mean += layer[f.vertices[k]];
                dest.push_back(glm::mix(layer[f.vertices[j]], mean / float(f.size), .12f));
            };
            for (const auto layer : Mesh::extra_uvs()) inner_point(source.*layer, out.*layer);
            inner_point(source.colors, out.colors);
        }
        append_face(out, inner);
        for (unsigned j = 0; j < f.size; ++j) {
            const auto k = (j + 1) % f.size;
            const auto start = static_cast<std::uint32_t>(out.vertices.size());
            for (auto n : {j, k}) {
                auto v = verts[f.vertices[n]];
                v.wear = weights[i][j];
                out.copy_channels(source, f.vertices[n]);
                out.vertices.push_back(v);
            }
            append_face(out, {{start, start + 1, inner.vertices[k], inner.vertices[j]}, 4, f.material});
        }
    }
    return out;
}

} // namespace meshshade
