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

struct PathScene {
    std::vector<PathNode> nodes;
    std::vector<PathTriangle> triangles;
};

std::size_t count_triangles(const Scene& scene);
PathScene build_path_scene(const Scene& scene, const std::unordered_map<const TextureSet*, std::size_t>& atlas,
                           const std::vector<std::vector<int>>& smart_slots, bool hardware);

} // namespace meshshade
