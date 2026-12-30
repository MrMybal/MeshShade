// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meshshade/facility.hpp"
#include "meshshade/session.hpp"
#include <array>
#include <glm/geometric.hpp>

namespace meshshade::construction {
using cymcp::Error;
using cymcp::Json;
using glm::dvec3;
using glm::vec3;
using glm::vec2;
using Rect = glm::dvec4;
constexpr vec3 ivory{.74f,.72f,.64f}, steel{.24f,.32f,.38f}, saffron{.95f,.48f,.07f}, dark{.12f,.18f,.22f};

inline void need(bool valid, const std::string& reason) {
    if (!valid) throw Error("InvalidPlan", reason);
}

inline double number(const Json& value, double low = -10000, double high = 10000) {
    need(value.is_number() && value >= low && value <= high, "Invalid construction dimension");
    return value.get<double>();
}

inline Rect rect(const Json& r) {
    need(r.is_array() && r.size() == 4, "Expected xmin, ymin, xmax, ymax");
    Rect b{number(r[0]), number(r[1]), number(r[2]), number(r[3])};
    need(b.z - b.x >= .05 && b.w - b.y >= .05 && b.z - b.x <= 10000 && b.w - b.y <= 10000, "Invalid plan rectangle");
    return b;
}

inline Mesh box(dvec3 size) {
    return make_primitive({"box", vec3(size)});
}

inline void add_box(Mesh& dst, dvec3 size, dvec3 offset) {
    auto part = box(size);
    const auto first = static_cast<std::uint32_t>(dst.vertices.size());
    for (auto v : part.vertices) {
        v.position += vec3(offset);
        dst.vertices.push_back(v);
    }
    for (auto i : part.indices) dst.indices.push_back(i + first);
}

inline Mesh extrude(std::vector<vec2> outline, double depth) {
    const auto h = static_cast<float>(depth * .5);
    const std::array<vec3,2> axis{{{0,0,-h}, {0,0,h}}};
    return make_sweep(axis, {std::move(outline)}, {0,1,0}, true, false, 0, 180);
}

// Map the XZ section of a wall to the XY plane of a floor, preserving winding.
inline void horizontal(Mesh& m) {
    for (auto& v : m.vertices) {
        for (auto* a : {&v.position, &v.normal}) *a = {a->x, a->z, -a->y};
    }
}

// Layout extensions use the same component writer as native plans. They are
// linked into the host application, never required by the modelling library.
struct Layout {
    const Json& spec;
    Facility& f;
    const Plan* previous{}; // Validated layout on a parameter-only edit. Null on load or creation.
    Layout(const Json& spec, Facility& data): spec(spec), f(data) {}
    virtual Object& put(const std::string&, const std::string&, const std::string&, Mesh,
                        dvec3, vec3, Json = Json::object()) = 0;
};

struct LayoutProvider {
    void (*build)(Layout&);
    void (*edit)(Json&, const Json&);
};
inline const LayoutProvider* station_layout = nullptr;
} // namespace meshshade::construction
