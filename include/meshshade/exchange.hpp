// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/session.hpp"

namespace meshshade {

struct NativeExport {
    std::uint64_t selected{};       // Zero exports the visible scene.
    std::vector<std::uint64_t> ids; // Optional subset.
    bool include_hidden = false;
    bool y_up = true;               // OBJ, STL and PLY only. glTF is always Y-up.
    bool tangents = false;          // GLB only, for materials with a normal map.
};
// Static GLB, OBJ with MTL, binary STL or binary PLY, without an external application.
cymcp::Json export_native(const Scene& scene, const std::filesystem::path& path, const NativeExport& options,
                          const cymcp::Cancellation& cancellation);

struct UnwrapOptions {
    int resolution = 1024, padding = 4;
    float seam_angle = 0; // Zero lets the chart cost decide.
    bool join = true;     // Lay islands side by side where their borders match.
    bool second_channel = false;
    glm::vec3 scale{1};    // Object scale, so texel density stays even in the scene.
};
// Split the mesh along new charts and pack one non-overlapping atlas for all material slots.
cymcp::Json unwrap_mesh(Mesh& mesh, const UnwrapOptions& options, const cymcp::Cancellation& cancellation);

} // namespace meshshade
