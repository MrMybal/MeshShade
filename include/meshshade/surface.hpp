// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <algorithm>
#include <cmath>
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
    // Same triangles at new positions: keep the tree and only measure its boxes again.
    MeshSurface(std::shared_ptr<const Mesh> mesh, const MeshSurface& previous);
    const std::shared_ptr<const Mesh>& mesh() const { return mesh_; }
    std::optional<SurfacePoint> ray(glm::vec3 origin, glm::vec3 direction) const;
    std::optional<SurfacePoint> nearest(glm::vec3 point, float max_distance,
                                        glm::vec3 normal = {}, float min_dot = -1.f) const;
    // Visit the triangles of every leaf touching the box. The caller tests the triangles themselves.
    template<class Visit>
    void overlaps(glm::vec3 low, glm::vec3 high, Visit&& visit) const {
        walk([&](glm::vec3 a, glm::vec3 b) {
            return a.x <= high.x && a.y <= high.y && a.z <= high.z && b.x >= low.x && b.y >= low.y && b.z >= low.z;
        }, visit);
    }
    // The same for the leaves crossed by a segment.
    template<class Visit>
    void along(glm::vec3 start, glm::vec3 end, Visit&& visit) const {
        const float pad = 1e-6f * std::max({1.f, std::abs(start.x), std::abs(start.y), std::abs(start.z)});
        walk([&](glm::vec3 a, glm::vec3 b) {
            float enter = 0, leave = 1;
            for (int k = 0; k < 3; ++k) {
                const float low = a[k] - pad - start[k], high = b[k] + pad - start[k], d = end[k] - start[k];
                if (d == 0) {
                    if (low > 0 || high < 0) return false;
                } else {
                    enter = std::max(enter, std::min(low / d, high / d));
                    leave = std::min(leave, std::max(low / d, high / d));
                }
            }
            return enter <= leave;
        }, visit);
    }

private:
    struct Node {
        glm::vec3 low, high;
        std::uint32_t first{}, count{}, right{};
    };
    template<class Accept, class Visit>
    void walk(Accept&& accept, Visit&& visit) const {
        if (nodes_.empty()) return;
        std::array<std::uint32_t, 64> stack;
        std::size_t depth = 0;
        stack[depth++] = 0;
        while (depth) {
            const auto index = stack[--depth];
            const auto& node = nodes_[index];
            if (!accept(node.low, node.high)) continue;
            if (node.count) for (std::uint32_t i = 0; i < node.count; ++i) visit(order_[node.first + i]);
            else {
                stack[depth++] = node.right;
                stack[depth++] = index + 1;
            }
        }
    }
    std::shared_ptr<const Mesh> mesh_;
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> order_;
};

} // namespace meshshade
