// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/graph.hpp"
#include <span>
#include <glm/mat3x3.hpp>

namespace meshshade::procedural {

void append(Mesh& destination, const Mesh& mesh, glm::vec3 offset = {}, glm::mat3 basis = glm::mat3(1),
            bool reflected = false);
void reserve_copies(Mesh& out, const Mesh& source, std::size_t count);
Mesh grid(const cymcp::Json& params);
void radial_array(Mesh& out, const Mesh& input, const cymcp::Json& params);
void displace(Mesh& out, const cymcp::Json& params);
// Vertices sharing a position and a normal: UV seams of one smooth surface, but not its hard edges.
std::vector<std::uint32_t> smooth_groups(const Mesh& mesh);
// Recompute normals after moving vertices, keeping the shading grouped as it was.
void calculate_normals(Mesh& mesh, std::span<const std::uint32_t> groups);
void twist(Mesh& out, const cymcp::Json& params);
void mirror(Mesh& out, const Mesh& input, const cymcp::Json& params);
void scatter(Mesh& out, const Mesh& surface, const Mesh& instance, const cymcp::Json& params,
             const cymcp::Cancellation& cancellation);

} // namespace meshshade::procedural
