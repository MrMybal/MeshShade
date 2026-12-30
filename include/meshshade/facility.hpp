// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meshshade/plan.hpp"
#include <glm/vec2.hpp>
#include <atomic>
#include <map>
#include <vector>

namespace meshshade {
struct Object;

struct FreightLeg {
    bool operator==(const FreightLeg&) const = default;
    std::string id, name, kind, from, to;
    glm::dvec3 a{}, b{};
    double width{}, offset{}, begin{}, end{};
    bool enabled{},ease{},local_frame{};
};

struct Delivery {
    bool operator==(const Delivery&) const = default;
    Plan bay;
    std::string name;
    glm::dvec3 cargo{}; // actual container, not the swept envelope
    glm::dvec2 pallet{};
    double duration{}, roller{}, deck{};
    bool open{};
    std::vector<FreightLeg> legs;
};

struct LoadPose {
    glm::dvec3 origin{};
    double pitch{}, lift{};
    std::size_t leg{};
    double heading{}; // radians in world space
};

struct Flight {
    bool operator==(const Flight&) const = default;
    std::string id;
    double entry{},exit{},height{},distance{},seconds{}; // azimuths in degrees
    glm::dvec3 size{};
};

struct WalkLeg {
    bool operator==(const WalkLeg&) const = default;
    std::string id,kind,arm;
    glm::dvec3 a{},b{};
    double width{};
    std::string platform;
    double platform_delta{};
};

struct Footpath {
    bool operator==(const Footpath&) const = default;
    std::string id,name;
    double width{},height{};
    std::vector<WalkLeg> legs;
};

struct Station {
    std::vector<Flight> flights;
    std::vector<WalkLeg> walks;
    cymcp::Json arms=cymcp::Json::array();
};

glm::dvec3 rotate_z(glm::dvec3 point,double radians);
glm::dvec3 leg_point(const Delivery&,std::size_t,glm::dvec3 point);
LoadPose flight_pose(const Flight&,double progress);
void display_aircraft(Scene&,const Flight&,const LoadPose&);

struct Stair {
    bool operator==(const Stair&) const = default;
    std::string id;
    glm::dvec3 first{};
    double width{}, tread{}, rise{}, headroom{};
    int steps{};
};

struct ValidationCache;
struct Facility {
    Facility();
    // One bounded, non-persistent memo per document, shared through edit history.
    std::shared_ptr<ValidationCache> validation;
    std::shared_ptr<const Station> station;
    std::map<std::string, std::uint64_t> ids;
    std::map<std::string, double> levels;
    std::vector<Stair> stairs;
    std::vector<Footpath> walks;
    std::vector<Delivery> deliveries;
    cymcp::Json cuts = cymcp::Json::array();
};

void construct_facility(Scene&, const cymcp::Json&, std::atomic<std::uint64_t>* allocate,
                        const std::map<std::string, std::uint64_t>& bindings = {});
void change_facility(Scene&, const cymcp::Json&);
void check_facility(const Scene&, const Scene* previous);
const Plan& active_bay(const Scene&, std::size_t index);
const Plan* bound_bay(const Scene&, std::uint64_t object);
LoadPose freight_pose(const Delivery&, double seconds);
cymcp::Json sample_delivery(const Scene&, const std::string& id, double progress);
enum class ValidationMode { normal, preview, full };
cymcp::Json check_deliveries(const Scene&, const std::string& only = {},
                            ValidationMode mode = ValidationMode::normal, bool metrics = false);
cymcp::Json sweep_box(const Scene&, glm::dvec3 start, glm::dvec3 end, glm::dvec3 size, std::uint64_t ignore);
cymcp::Json section_segments(const Scene&, int axis, double coordinate, const std::string& component = {});
void display_delivery(Scene&, const Delivery&, const LoadPose&, bool hide_roofs);
} // namespace meshshade
