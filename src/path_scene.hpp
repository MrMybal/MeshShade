// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/session.hpp"
#include <glm/vec4.hpp>
#include <unordered_map>

namespace meshshade {

struct PathNode {
    glm::vec4 low, high;
};

struct PathTriangle {
    glm::vec4 a, b, c, color;
    glm::vec4 uv_ab, uv_c;
    glm::vec4 normal_a, normal_b, normal_c;
};

// One visible object and the inputs its triangles were flattened from.
struct PathChunk {
    std::shared_ptr<const Mesh> mesh;
    glm::vec3 position{}, array_step{};
    std::uint32_t copies{};
    std::vector<glm::vec4> materials;
    float decal{};
    std::size_t first{}, count{};

    bool same_shape(const PathChunk& other) const {
        return mesh == other.mesh && position == other.position && array_step == other.array_step &&
               copies == other.copies && first == other.first && count == other.count;
    }
};

struct PathScene {
    std::vector<PathNode> nodes;
    std::vector<PathTriangle> triangles;
    std::vector<PathChunk> chunks;
};

struct PathChanges {
    std::vector<std::pair<std::size_t, std::size_t>> triangles; // First triangle and count.
    bool geometry{};
};

std::size_t count_triangles(const Scene& scene);
// Flatten the objects that changed since the last call. The software BVH is always rebuilt whole.
PathChanges update_path_scene(PathScene& path, const Scene& scene,
                              const std::unordered_map<const TextureSet*, std::size_t>& atlas,
                              const std::vector<std::vector<int>>& smart_slots, bool hardware);

} // namespace meshshade
