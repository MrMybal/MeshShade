// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include "meshshade/image.hpp"
#include "meshshade/raster.hpp"
#include <glm/mat3x3.hpp>
#include <glm/vec2.hpp>

namespace meshshade {

// Grey picture of a shape, drawn on the processor.
struct ClayView {
    std::vector<ScreenPoint> points;   // One a vertex, in pixels of the picture.
    std::array<glm::dvec3, 3> axes;    // Local directions of the right of the picture, of the eye and of its top.
};

inline constexpr std::array<const char*, 7> straight_views{"front", "right", "back", "left", "top", "bottom", "three_quarter"};
// Without perspective, framed on the vertices whose frame value is set, or on every used one.
ClayView straight_view(const Mesh& mesh, std::string_view name, std::span<const float> frame, int width, int height);
// Shaded with the vertex normals, over the pixels already in the picture.
void draw_clay(const Mesh& mesh, const ClayView& view, Pixels& picture, const cymcp::Cancellation& cancellation);

struct OutlineSegment { glm::vec2 from, to; };
// Borders of the shape and jumps of depth larger than crease, in the unit of the inverse of the nearness.
std::vector<OutlineSegment> outline(std::span<const ScreenPoint> points, std::span<const std::uint32_t> indices, int width, int height,
                                    double crease, const cymcp::Cancellation& cancellation);

} // namespace meshshade
