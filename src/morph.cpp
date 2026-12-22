// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/character_fit.hpp"

#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace meshshade {
using glm::vec3;

bool same_topology(const Mesh& reference, const Mesh& mesh) {
    if (reference.vertices.size() != mesh.vertices.size() || reference.indices != mesh.indices ||
        reference.face_count() != mesh.face_count()) return false;
    for (std::size_t i = 0; i < reference.face_count(); ++i)
        if (reference.face_width(i) != mesh.face_width(i)) return false;
    return true;
}

MorphTarget extract_delta(const Mesh& neutral, const Mesh& shape, std::string name, float weight) {
    if (!same_topology(neutral, shape)) throw std::invalid_argument("Morph requires unchanged vertex and polygon order");
    if (name.empty() || !std::isfinite(weight)) throw std::invalid_argument("Invalid morph name or weight");
    auto deltas = std::make_shared<std::vector<MorphDelta>>();
    for (std::size_t i = 0; i < shape.vertices.size(); ++i) {
        const auto dp = shape.vertices[i].position - neutral.vertices[i].position;
        const auto dn = shape.vertices[i].normal - neutral.vertices[i].normal;
        if (dp != vec3(0) || dn != vec3(0)) deltas->push_back({static_cast<std::uint32_t>(i), dp, dn});
    }
    return {std::move(name), weight, std::move(deltas)};
}

Mesh apply_morphs(const Mesh& neutral, std::span<const MorphTarget> morphs, std::string_view solo) {
    Mesh result = neutral;
    for (const auto& morph : morphs) {
        const float w = solo.empty() ? morph.weight : float(morph.name == solo);
        if (!w) continue;
        if (!std::isfinite(w) || !morph.deltas) throw std::invalid_argument("Invalid morph");
        for (const auto& d : *morph.deltas) {
            auto& v = result.vertices.at(d.vertex);
            v.position += w * d.position;
            v.normal += w * d.normal;
        }
    }
    for (std::size_t i = 0; i < result.vertices.size(); ++i) {
        auto& n = result.vertices[i].normal;
        if (n != neutral.vertices[i].normal && std::abs(glm::dot(n, n) - 1.f) > 1e-6f)
            n = glm::dot(n, n) > 1e-16f ? glm::normalize(n) : neutral.vertices[i].normal;
    }
    result.custom_normals = true;
    return result;
}

namespace {
using Cell = std::array<std::int64_t, 3>;
using Index = std::uint32_t;
using Loop = std::array<Index, 4>;

Loop canonical_loop(Loop loop, unsigned count) {
    Loop best = loop;
    for (unsigned i = 1; i < count; ++i) {
        std::rotate(loop.begin(), loop.begin() + 1, loop.begin() + count);
        best = std::min(best, loop);
    }
    return best;
}

bool has_uv(const Mesh& m) {
    return m.uv_present || std::ranges::any_of(m.vertices, [](const auto& v) { return v.uv != glm::vec2{}; });
}
} // namespace

CanonicalReport verify_canonical(const Mesh& ref, const Mesh& mesh, float tolerance, float plane, bool symmetry, unsigned mirror_axis) {
    if (!(tolerance >= 1e-9f) || !std::isfinite(tolerance) || !std::isfinite(plane) || mirror_axis > 1)
        throw std::invalid_argument("Invalid symmetry tolerance or plane");
    CanonicalReport report;
    report.vertex_count = ref.vertices.size() == mesh.vertices.size();
    report.vertex_order = same_topology(ref, mesh);
    report.uv_count = has_uv(ref) == has_uv(mesh) && std::ranges::all_of(Mesh::extra_uvs(), [&](auto layer) { return (ref.*layer).size() == (mesh.*layer).size(); }) &&
        (!has_uv(ref) || report.vertex_count);
    if (!report.vertex_count) return report;

    // Use the reference to identify split corners, independent of UV island layouts.
    std::map<Cell, std::vector<Index>> cells;
    const auto cell = [&](vec3 p) {
        Cell key{};
        for (int i = 0; i < 3; ++i) key[i] = static_cast<std::int64_t>(std::floor(double(p[i]) / tolerance));
        return key;
    };
    const auto nearest = [&](vec3 p) {
        const auto key = cell(p);
        Index found = UINT32_MAX;
        float best = tolerance;
        for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) for (int z = -1; z <= 1; ++z) {
            const auto it = cells.find({key[0]+x, key[1]+y, key[2]+z});
            if (it == cells.end()) continue;
            for (auto index : it->second) {
                const float distance = glm::length(ref.vertices[index].position - p);
                if (distance < best || (distance == best && index < found)) { found = index; best = distance; }
            }
        }
        return found;
    };
    const auto n = mesh.vertices.size();
    std::vector<Index> welded(n), mirror(n, UINT32_MAX);
    const auto diff_uv = [&](std::size_t i) {
        return ref.vertices[i].uv != mesh.vertices[i].uv ||
               (report.uv_count && std::ranges::any_of(Mesh::extra_uvs(), [&](auto layer) { return !(ref.*layer).empty() && (ref.*layer)[i] != (mesh.*layer)[i]; }));
    };
    bool moved = false;
    for (Index i = 0; i < n; ++i) {
        const auto& a = ref.vertices[i];
        const auto& b = mesh.vertices[i];
        moved |= a.position != b.position;
        report.uv_mismatches += diff_uv(i);
        report.inverted_normals += glm::dot(a.normal, b.normal) < 0;
        auto j = nearest(a.position);
        if (j == UINT32_MAX) {
            cells[cell(a.position)].push_back(i);
            j = i;
        } else if (a.uv != ref.vertices[j].uv || std::ranges::any_of(Mesh::extra_uvs(), [&](auto layer) { return !(ref.*layer).empty() && (ref.*layer)[i] != (ref.*layer)[j]; })) {
            if (diff_uv(i) || diff_uv(j) || !report.uv_count ||
                glm::length(b.position - mesh.vertices[j].position) > tolerance) ++report.broken_seams;
        }
        welded[i] = j;
    }
    // A pure permutation can leave indices untouched. Genuine deformations need not match positions.
    if (moved && report.vertex_order) {
        const auto sorted = [](const Mesh& m) {
            std::vector<std::array<float, 3>> points;
            points.reserve(m.vertices.size());
            for (const auto& v : m.vertices) points.push_back({v.position.x, v.position.y, v.position.z});
            std::ranges::sort(points);
            return points;
        };
        if (sorted(ref) == sorted(mesh)) report.vertex_order = false;
    }
    const auto normal = [](const Mesh& m, std::size_t i) {
        const auto p = m.vertices[m.indices[i]].position;
        return glm::cross(m.vertices[m.indices[i+1]].position - p, m.vertices[m.indices[i+2]].position - p);
    };
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto face = normal(mesh, i);
        if (glm::length(face) < 1e-14f) ++report.degenerate_faces;
        else if (i < ref.indices.size() && glm::dot(normal(ref, i), face) < 0) ++report.inverted_faces;
    }
    if (!symmetry) return report;
    for (Index i = 0; i < n; ++i) {
        vec3 p = ref.vertices[i].position;
        p[mirror_axis] = 2 * plane - p[mirror_axis];
        mirror[i] = nearest(p);
    }
    for (Index i = 0; i < n; ++i)
        if (mirror[i] == UINT32_MAX || mirror[mirror[i]] != welded[i]) ++report.asymmetric_vertices;
    // Match mirrored polygon cycles, reversing winding and ignoring the triangulation of quads.
    std::map<Loop, int> cycles;
    for (const auto& face : mesh_faces(mesh)) {
        Loop original{}, reflected{};
        original.fill(UINT32_MAX);
        reflected.fill(UINT32_MAX);
        for (unsigned i = 0; i < face.size; ++i) {
            original[i] = welded[face.vertices[i]];
            reflected[face.size - 1 - i] = mirror[face.vertices[i]];
        }
        ++cycles[canonical_loop(original, face.size)];
        --cycles[canonical_loop(reflected, face.size)];
    }
    for (const auto& [loop, count] : cycles) if (count > 0) report.asymmetric_faces += count;
    return report;
}

} // namespace meshshade
