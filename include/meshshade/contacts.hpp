// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <functional>
#include <memory>

namespace meshshade {

// Search tree over one connected part of a mesh, or over the whole mesh. Shared by its placements.
class ContactShape {
public:
    ContactShape(std::shared_ptr<const Mesh> mesh, std::vector<std::uint32_t> triangles, bool closed);

    struct Hit {
        double distance{};
        glm::dvec3 point{}, normal{};
        std::uint32_t triangle{};
    };
    std::optional<Hit> nearest(glm::dvec3 point, double limit) const;
    // Only closed parts have an inside.
    bool inside(glm::dvec3 point) const;
    glm::dvec3 corner() const { return corners(first_triangle)[0]; }

    glm::dvec3 low{}, high{};
    double area{};
    bool closed{};
    std::uint32_t first_triangle{};

private:
    friend struct ContactSearch;
    struct Node { glm::vec3 low, high; std::uint32_t first{}, count{}, right{}; };
    std::array<glm::dvec3, 3> corners(std::uint32_t triangle) const;
    std::shared_ptr<const Mesh> mesh_;
    std::vector<std::uint32_t> order_;
    std::vector<Node> nodes_;
};

// Split on exact positions, so UV and normal seams do not separate a part.
std::vector<std::shared_ptr<const ContactShape>> contact_shapes(const std::shared_ptr<const Mesh>& mesh, bool parts);

struct PlacedShape {
    std::shared_ptr<const ContactShape> shape;
    glm::dvec3 offset{};
    glm::dvec3 low() const { return shape->low + offset; }
    glm::dvec3 high() const { return shape->high + offset; }
};

// Closest points of both surfaces, or nothing beyond the limit. Crossing surfaces are at distance zero.
struct ContactGap {
    double distance{};
    glm::dvec3 first{}, second{};
    std::uint32_t first_triangle{}, second_triangle{};
};
std::optional<ContactGap> contact_gap(const PlacedShape& first, const PlacedShape& second, double limit,
                                      double stop, const std::function<void()>& check);

// Sampled on both surfaces around their common region. Positions are in world metres.
struct ContactDetail {
    double depth{}, opening{}, opening_area{}, duplicate_area{}, spacing{};
    glm::dvec3 depth_at{}, opening_at{}, duplicate_at{};
};
ContactDetail contact_detail(const PlacedShape& first, const PlacedShape& second, double search, double tolerance,
                             const std::function<void()>& check);

} // namespace meshshade
