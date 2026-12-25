// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/character_fit.hpp"
#include "meshshade/surface.hpp"
#include <cymcp/core.hpp>

namespace meshshade {

// What the crossing check can keep from one edit to the next while the triangles stay the same.
class DeformationIndex {
public:
    explicit DeformationIndex(std::shared_ptr<const Mesh> mesh, const DeformationIndex* previous = nullptr);
    const std::shared_ptr<const Mesh>& mesh() const { return surface_.mesh(); }
    const MeshSurface& surface() const { return surface_; }
    // First triangle of the UV island of every triangle, or null without UVs.
    const std::vector<std::uint32_t>* islands() const { return islands_.get(); }

private:
    MeshSurface surface_;
    std::shared_ptr<const std::vector<std::uint32_t>> islands_;
    // Vertices that share the position and UV of an earlier one.
    std::shared_ptr<const std::vector<std::array<std::uint32_t, 2>>> copies_;
};

struct DeformationOptions {
    bool reduce{};       // Halve the edit until it passes.
    double tolerance{};  // Metres. Shallower crossings are reported instead of refused.
    std::span<const Zone> zones;                     // Names used by the report.
    std::vector<std::array<std::size_t, 2>> allowed; // Zones that are expected to touch.
};

// Compare the moved triangles with the rest of the mesh. Only crossings created by the edit can refuse it.
cymcp::Json check_deformation(const DeformationIndex& before, Mesh& edited, const DeformationOptions& options,
                              const cymcp::Cancellation& cancellation);

} // namespace meshshade
