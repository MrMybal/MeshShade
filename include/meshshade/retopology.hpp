// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/surface.hpp"
#include <cymcp/core.hpp>
#include <string>

namespace meshshade {

inline constexpr std::size_t retopo_limit = 65536;

struct Retopology {
    std::uint64_t target{};
    std::string name;
    float offset = .002f;
    std::vector<Vertex> points;
    std::vector<MeshFace> faces;
};

void append_retopology_faces(Retopology& draft, std::span<const MeshFace> faces);
void check_retopology(const Retopology& draft);
void relax_retopology(Retopology& draft, const MeshSurface& surface, std::span<const std::uint32_t> points,
                      unsigned iterations, float factor, bool keep_boundary, const cymcp::Cancellation& cancellation);
Mesh retopology_mesh(const Retopology& draft);

} // namespace meshshade
