// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <glm/vec3.hpp>
#include <cstdint>
#include <span>
#include <vector>

namespace meshshade {

// Image position in pixels, then nearness. The larger one is in front, and a value that is not finite is behind the camera.
using ScreenPoint = glm::dvec3;

struct RasterBuffer {
    static constexpr std::uint32_t none = UINT32_MAX;
    int width{}, height{};
    std::vector<float> depth;
    std::vector<std::uint32_t> triangle; // None where nothing is drawn.
    bool covered(std::size_t pixel) const { return triangle[pixel] != none; }
};

// Nearest triangle at each pixel centre, on the processor. The first of two equal ones stays, whatever the number of threads.
RasterBuffer rasterize(std::span<const ScreenPoint> points, std::span<const std::uint32_t> indices, int width, int height,
                       const cymcp::Cancellation& cancellation, std::size_t budget = SIZE_MAX);
// Screen weights of the corners of a triangle at a point.
glm::dvec3 screen_weights(const ScreenPoint& a, const ScreenPoint& b, const ScreenPoint& c, double x, double y);

} // namespace meshshade
