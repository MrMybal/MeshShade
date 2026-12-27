// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <functional>
#include <stdexcept>
#include <string>

namespace meshshade {

enum class BooleanMode { unite, difference, intersection };

struct BooleanResult {
    Mesh mesh;
    double volume{}, first_volume{}, second_volume{}, tolerance{};
    std::size_t cut_edges{}, removed_vertices{};
    bool exact{};    // Nearly coincident surfaces needed the exact solver.
    bool overlaps{}; // An operand crossed itself. Its overlaps were merged too.
};

struct BooleanInputError : std::invalid_argument {
    bool operand;                   // Which mesh is at fault.
    std::vector<glm::vec3> samples; // Middles of the first open edges, in the space of the meshes.
    BooleanInputError(const std::string& message, bool operand, std::vector<glm::vec3> samples)
        : std::invalid_argument(message), operand(operand), samples(std::move(samples)) {}
};

// Exact-surface boolean of two closed meshes expressed in the same space. Uncut triangles keep their
// corners and attributes. Slots of the second mesh are remapped with second_slots, or kept when empty.
// Points closer than the tolerance are merged. Zero uses a millionth of the overall size.
// Throws BooleanInputError for open input and std::runtime_error when no watertight result is found.
BooleanResult mesh_boolean(const Mesh& first, const Mesh& second, BooleanMode mode,
                           std::span<const std::uint32_t> second_slots = {},
                           const std::function<void()>& check = {}, double tolerance = 0);

struct ClosedReport {
    std::size_t open_edges{}, components{};
    double volume{}, area{};
    std::vector<glm::vec3> samples; // Middles of up to eight open edges.
};
// Position-welded opening count, signed volume and area.
ClosedReport measure_closed(const Mesh& mesh);

} // namespace meshshade
