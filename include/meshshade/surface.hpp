// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <memory>

namespace meshshade {

struct SurfacePoint {
    Vertex vertex;
    std::uint32_t triangle{};
    float distance{};
    glm::vec3 weights{};
};

void project_channels(std::shared_ptr<const Mesh> source, Mesh& target);

class MeshSurface {
public:
    explicit MeshSurface(std::shared_ptr<const Mesh> mesh);
    const std::shared_ptr<const Mesh>& mesh() const { return mesh_; }
    std::optional<SurfacePoint> ray(glm::vec3 origin, glm::vec3 direction) const;
    std::optional<SurfacePoint> nearest(glm::vec3 point, float max_distance,
                                        glm::vec3 normal = {}, float min_dot = -1.f) const;

private:
    struct Node {
        glm::vec3 low, high;
        std::uint32_t first{}, count{}, right{};
    };
    std::shared_ptr<const Mesh> mesh_;
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> order_;
};

} // namespace meshshade
