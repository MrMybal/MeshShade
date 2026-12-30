// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <glm/vec3.hpp>
#include <cstdint>
#include <memory>
#include <string>

namespace meshshade {
struct Scene;
struct Facility;

// One straight freight crossing. All distances below use wall-start coordinates
// (x along the wall, y perpendicular, z above the storey), in metres.
struct Plan {
    std::shared_ptr<const Facility> facility; // v2 construction and freight graph, absent on individual bays.
    cymcp::Json definition;
    std::uint64_t object{};
    std::string frame, level, wall, opening, load, route;
    glm::dvec3 start{};
    double yaw{}, length{}, thickness{}, height{};
    double centre{}, width{}, sill{}, head{};
    double track{}, from{}, to{}, half_width{}, half_depth{}, bottom{}, top{};
    bool operator==(const Plan&) const = default;

    double left() const { return centre - width * .5; }
    double right() const { return centre + width * .5; }
    double left_gap() const { return track - half_width - left(); }
    double right_gap() const { return right() - track - half_width; }
    static constexpr double tolerance = 1e-6;
    bool clear() const;
    double missing_width() const;
    glm::dvec3 first_contact() const;
    glm::dvec3 world(double x, double y, double z) const;
    cymcp::Json report(std::uint64_t revision) const;
};

std::shared_ptr<const Plan> read_plan(cymcp::Json definition, std::uint64_t object);
void create_plan(Scene&, const cymcp::Json& definition, std::uint64_t object);
void edit_plan(Scene&, const cymcp::Json& changes);
void check_plan_binding(const Scene&, const Scene* previous = nullptr);
} // namespace meshshade
