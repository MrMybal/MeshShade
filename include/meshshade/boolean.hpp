// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <functional>

namespace meshshade {

enum class BooleanMode { unite, difference, intersection };

struct BooleanResult {
    Mesh mesh;
    double volume{}, first_volume{}, second_volume{}, tolerance{};
    std::size_t cut_edges{}, removed_vertices{};
};

// Exact-surface boolean of two closed meshes expressed in the same space. Uncut triangles keep their
// corners and attributes. Slots of the second mesh are remapped with second_slots, or kept when empty.
// Throws std::invalid_argument for open input and std::runtime_error when no watertight result is found.
BooleanResult mesh_boolean(const Mesh& first, const Mesh& second, BooleanMode mode,
                           std::span<const std::uint32_t> second_slots = {},
                           const std::function<void()>& check = {});

struct ClosedReport {
    std::size_t open_edges{}, components{};
    double volume{}, area{};
};
// Position-welded opening count, signed volume and area.
ClosedReport measure_closed(const Mesh& mesh);

} // namespace meshshade
