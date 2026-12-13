// SPDX-License-Identifier: GPL-3.0-or-later
#include "path_scene.hpp"

#include <glm/common.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace meshshade {
namespace {

using glm::vec3;
using glm::vec4;

using Iterator = std::vector<PathTriangle>::iterator;

vec3 centroid(const PathTriangle& t) { return (vec3(t.a) + vec3(t.b) + vec3(t.c)) / 3.f; }

void build(PathScene& scene, Iterator begin, Iterator end) {
    const auto index = scene.nodes.size();
    const auto count = end - begin;
    vec3 low(std::numeric_limits<float>::infinity());
    vec3 high = -low, center_low = low, center_high = high;
    for (auto it = begin; it != end; ++it) {
        const vec3 a(it->a), b(it->b), c(it->c);
        low = glm::min(low, glm::min(a, glm::min(b, c)));
        high = glm::max(high, glm::max(a, glm::max(b, c)));
        center_low = glm::min(center_low, centroid(*it));
        center_high = glm::max(center_high, centroid(*it));
    }
    scene.nodes.push_back({{low, 0}, {high, 0}});
    if (count <= 4) {
        const auto first = static_cast<std::uint32_t>(begin - scene.triangles.begin());
        // Keep all 32 bits. Numeric float conversion loses leaf counts above 2^21 triangles.
        scene.nodes[index].high.w = std::bit_cast<float>((first << 3) | static_cast<std::uint32_t>(count));
    } else {
        const auto extent = center_high - center_low;
        int axis = extent.x >= extent.y ? 0 : 1;
        if (extent.z > extent[axis]) axis = 2;
        const auto middle = begin + count / 2;
        std::nth_element(begin, middle, end, [axis](const PathTriangle& a, const PathTriangle& b) {
            return centroid(a)[axis] < centroid(b)[axis];
        });
        build(scene, begin, middle);
        build(scene, middle, end);
    }
    scene.nodes[index].low.w = std::bit_cast<float>(static_cast<std::uint32_t>(scene.nodes.size()));
}

} // namespace

std::size_t count_triangles(const Scene& scene) {
    std::size_t count = 0;
    for (const auto& object : scene.objects)
        if (object.visible) count += render_mesh(object)->indices.size() / 3 * object.array_count;
    return count;
}

PathScene build_path_scene(const Scene& scene, const std::unordered_map<const TextureSet*, std::size_t>& atlas,
                           const std::vector<std::vector<int>>& smart_slots, bool hardware) {
    const auto count = count_triangles(scene);
    PathScene path;
    path.triangles.reserve(count);
    for (std::size_t n = 0; n < scene.objects.size(); ++n) {
        const auto& object = scene.objects[n];
        if (!object.visible) continue;
        const auto& mesh = *render_mesh(object);
        std::vector<float> maps(object.material_count(), -1.f);
        for (std::size_t i = 0; i < maps.size(); ++i) {
            if (const auto& set = object.material_at(i).textures)
                maps[i] = static_cast<float>(atlas.at(set.get()));
        }
        for (std::uint32_t copy = 0; copy < object.array_count; ++copy) {
            const auto offset = object.position + static_cast<float>(copy) * object.array_step;
            std::size_t i = 0;
            for (std::size_t f = 0; f < mesh.face_count(); ++f) {
                const auto slot = mesh.slot(f);
                const auto& mat = object.material_at(slot);
                const vec4 color(mat.render_color(), static_cast<float>(smart_slots[n][slot]));
                const auto end = i + mesh.face_width(f);
                for (; i < end; i += 3) {
                    const auto& a = mesh.vertices[mesh.indices[i]];
                    const auto& b = mesh.vertices[mesh.indices[i + 1]];
                    const auto& c = mesh.vertices[mesh.indices[i + 2]];
                    // Three UNORM8 weights fit exactly in a float, preserving the path buffer stride.
                    const float mask = std::round(a.wear * 255) + std::round(b.wear * 255) * 256 +
                                       std::round(c.wear * 255) * 65536;
                    path.triangles.push_back({{a.position + offset, mat.render_roughness()},
                        {b.position + offset, mat.render_metallic()}, {c.position + offset, maps[slot]}, color,
                        {a.uv.x, a.uv.y, b.uv.x, b.uv.y}, {c.uv.x, c.uv.y, mask, object.decal ? 1.f + object.decal->opacity : 0.f},
                        {a.normal, offset.x}, {b.normal, offset.y}, {c.normal, offset.z}});
                }
            }
        }
    }
    if (!hardware && count) {
        path.nodes.reserve(count);
        build(path, path.triangles.begin(), path.triangles.end());
    }
    return path;
}

} // namespace meshshade
