// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/session.hpp"
#include <glm/vec4.hpp>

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
    static constexpr std::size_t triangle_limit = 200000;
    std::vector<PathNode> nodes;
    std::vector<PathTriangle> triangles;
};

std::size_t count_triangles(const Scene& scene);
PathScene build_path_scene(const Scene& scene, const std::vector<std::shared_ptr<const TextureSet>>& atlas,
                           std::span<const int> smart_slots);

} // namespace meshshade
