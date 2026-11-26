// SPDX-License-Identifier: GPL-3.0-or-later
#include "path_scene.hpp"

#include <glm/common.hpp>
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace meshshade {
namespace {

using glm::vec3;
using glm::vec4;

struct Triangle {
    PathTriangle data;
    vec3 low, high, center;
};

using Iterator = std::vector<Triangle>::iterator;

void build(PathScene& scene, Iterator begin, Iterator end) {
    const auto index = scene.nodes.size();
    const auto count = end - begin;
    vec3 low(std::numeric_limits<float>::infinity());
    vec3 high = -low, center_low = low, center_high = high;
    for (auto it = begin; it != end; ++it) {
        low = glm::min(low, it->low);
        high = glm::max(high, it->high);
        center_low = glm::min(center_low, it->center);
        center_high = glm::max(center_high, it->center);
    }
    scene.nodes.push_back({{low, 0}, {high, 0}});
    if (count <= 4) {
        const auto first = scene.triangles.size();
        // Pack the first triangle and the leaf count as an exactly representable integer.
        scene.nodes[index].high.w = static_cast<float>(first * 8 + count);
        for (auto it = begin; it != end; ++it) scene.triangles.push_back(it->data);
    } else {
        const auto extent = center_high - center_low;
        int axis = extent.x >= extent.y ? 0 : 1;
        if (extent.z > extent[axis]) axis = 2;
        const auto middle = begin + count / 2;
        std::nth_element(begin, middle, end, [axis](const Triangle& a, const Triangle& b) {
            return a.center[axis] < b.center[axis];
        });
        build(scene, begin, middle);
        build(scene, middle, end);
    }
    scene.nodes[index].low.w = static_cast<float>(scene.nodes.size());
}

} // namespace

std::size_t count_triangles(const Scene& scene) {
    std::size_t count = 0;
    for (const auto& object : scene.objects)
        if (object.visible) count += effective_mesh(object)->indices.size() / 3 * object.array_count;
    return count;
}

PathScene build_path_scene(const Scene& scene, const std::vector<std::shared_ptr<const TextureSet>>& atlas,
                           std::span<const int> smart_slots) {
    const auto count = count_triangles(scene);
    if (count > PathScene::triangle_limit)
        throw std::length_error("Path preview triangle limit exceeded");
    std::vector<Triangle> input;
    input.reserve(count);
    PathScene path;
    path.nodes.reserve(count / 2 + 1);
    path.triangles.reserve(count);
    for (std::size_t n = 0; n < scene.objects.size(); ++n) {
        const auto& object = scene.objects[n];
        if (!object.visible) continue;
        const auto slot = static_cast<float>(smart_slots[n]);
        const auto& mesh = *effective_mesh(object);
        const auto found = std::ranges::find(atlas, object.material.textures);
        const float texture_slot = found == atlas.end() ? -1.0f :
            static_cast<float>((found - atlas.begin()) * TextureSet::layers);
        for (std::uint32_t copy = 0; copy < object.array_count; ++copy) {
            const auto offset = object.position + static_cast<float>(copy) * object.array_step;
            for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
                const auto& va = mesh.vertices[mesh.indices[i]];
                const auto& vb = mesh.vertices[mesh.indices[i + 1]];
                const auto& vc = mesh.vertices[mesh.indices[i + 2]];
                const auto a = va.position + offset, b = vb.position + offset, c = vc.position + offset;
                input.push_back({{{a, object.material.render_roughness()}, {b, object.material.render_metallic()}, {c, texture_slot},
                                  {object.material.render_color(), slot}, {va.uv.x, va.uv.y, vb.uv.x, vb.uv.y},
                                  {vc.uv.x, vc.uv.y, 0, 0}, {va.normal, offset.x}, {vb.normal, offset.y},
                                  {vc.normal, offset.z}},
                    glm::min(a, glm::min(b, c)), glm::max(a, glm::max(b, c)), (a + b + c) / 3.0f});
            }
        }
    }
    if (!input.empty()) build(path, input.begin(), input.end());
    return path;
}

} // namespace meshshade
