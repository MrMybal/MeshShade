// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <glm/common.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <numeric>
#include <vector>

namespace meshshade {

struct Box {
    glm::dvec3 low{1e300}, high{-1e300};
    void add(glm::dvec3 p) { low = glm::min(low, p); high = glm::max(high, p); }
    bool touches(const Box& o) const {
        return low.x <= o.high.x && low.y <= o.high.y && low.z <= o.high.z &&
               high.x >= o.low.x && high.y >= o.low.y && high.z >= o.low.z;
    }
};

class BoxTree {
    struct Node { Box box; std::uint32_t first, count, right; };
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> order_;
    const std::vector<Box>& boxes_;

    std::uint32_t build(std::uint32_t first, std::uint32_t count) {
        const auto index = std::uint32_t(nodes_.size());
        Box box, centers;
        for (std::uint32_t i = first; i < first + count; ++i) {
            const auto& b = boxes_[order_[i]];
            box.add(b.low); box.add(b.high);
            centers.add(b.low + b.high);
        }
        nodes_.push_back({box, first, count, 0});
        if (count <= 6) return index;
        const auto size = centers.high - centers.low;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const auto begin = order_.begin() + first;
        std::nth_element(begin, begin + count / 2, begin + count, [&](std::uint32_t a, std::uint32_t b) {
            const auto x = boxes_[a].low[axis] + boxes_[a].high[axis], y = boxes_[b].low[axis] + boxes_[b].high[axis];
            return x < y || (x == y && a < b);
        });
        build(first, count / 2);
        const auto right = build(first + count / 2, count - count / 2);
        nodes_[index].count = 0;
        nodes_[index].right = right;
        return index;
    }

public:
    explicit BoxTree(const std::vector<Box>& boxes) : order_(boxes.size()), boxes_(boxes) {
        std::iota(order_.begin(), order_.end(), 0u);
        if (!order_.empty()) build(0, std::uint32_t(order_.size()));
    }
    template<class Visit>
    void query(const Box& box, Visit visit) const {
        if (nodes_.empty()) return;
        std::vector<std::uint32_t> stack{0};
        while (!stack.empty()) {
            const auto at = stack.back();
            stack.pop_back();
            const auto& node = nodes_[at];
            if (!node.box.touches(box)) continue;
            if (node.count) {
                for (std::uint32_t i = node.first; i < node.first + node.count; ++i)
                    if (boxes_[order_[i]].touches(box)) visit(order_[i]);
            } else {
                stack.push_back(node.right);
                stack.push_back(at + 1);
            }
        }
    }
};

} // namespace meshshade
