// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/raster.hpp"
#include "parallel.hpp"

#include <glm/common.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace meshshade {
namespace {
double cross(const ScreenPoint& a, const ScreenPoint& b) { return a.x * b.y - a.y * b.x; }
}

glm::dvec3 screen_weights(const ScreenPoint& a, const ScreenPoint& b, const ScreenPoint& c, double x, double y) {
    const ScreenPoint p(x, y, 0);
    const double area = cross(b - a, c - a);
    const double u = cross(b - p, c - p) / area, v = cross(c - p, a - p) / area;
    return {u, v, 1 - u - v};
}

RasterBuffer rasterize(std::span<const ScreenPoint> points, std::span<const std::uint32_t> indices, int width, int height,
                       const cymcp::Cancellation& cancellation, std::size_t budget) {
    RasterBuffer image{width, height, std::vector<float>(std::size_t(width) * height, -1e30f),
                       std::vector<std::uint32_t>(std::size_t(width) * height, RasterBuffer::none)};
    const auto count = indices.size() / 3;
    // Sort the triangles by bands of rows. Both levels keep the original order, so ties are settled as in a single pass.
    constexpr int band = 32;
    const auto bands = static_cast<std::size_t>((height + band - 1) / band);
    constexpr std::size_t block = 1 << 16;
    const auto blocks = (count + block - 1) / block;
    std::vector<std::vector<std::uint32_t>> bins(blocks * bands);
    std::vector<std::size_t> work(blocks);
    const auto corners = [&](std::size_t i) {
        return std::array{points[indices[3 * i]], points[indices[3 * i + 1]], points[indices[3 * i + 2]]};
    };
    parallel_blocks(blocks, 1, [&](std::size_t begin, std::size_t end) {
        for (auto b = begin; b < end; ++b) {
            cancellation.check();
            for (auto i = b * block; i < std::min(count, (b + 1) * block); ++i) {
                const auto t = corners(i);
                const double area = cross(t[1] - t[0], t[2] - t[0]);
                if (!(std::abs(area) >= 1e-14) || !std::isfinite(t[0].z + t[1].z + t[2].z)) continue;
                const auto low = glm::min(t[0], glm::min(t[1], t[2])), high = glm::max(t[0], glm::max(t[1], t[2]));
                if (high.x < 0 || high.y < 0 || low.x >= width || low.y >= height) continue;
                const int x0 = std::max(0, int(low.x)), x1 = int(std::min(high.x, width - 1.));
                const int y0 = std::max(0, int(low.y)), y1 = int(std::min(high.y, height - 1.));
                work[b] += std::size_t(x1 - x0 + 1) * std::size_t(y1 - y0 + 1);
                for (int k = y0 / band; k <= y1 / band; ++k) bins[b * bands + k].push_back(static_cast<std::uint32_t>(i));
            }
        }
    });
    std::size_t total = 0;
    for (const auto w : work) if ((total += w) > budget) throw cymcp::Error("Budget", "Reduce the image size");
    parallel_blocks(bands, 1, [&](std::size_t begin, std::size_t end) {
        for (auto k = begin; k < end; ++k) {
            cancellation.check();
            const int top = int(k) * band, bottom = std::min(height, top + band) - 1;
            for (std::size_t b = 0; b < blocks; ++b) for (const auto i : bins[b * bands + k]) {
                const auto t = corners(i);
                const double area = cross(t[1] - t[0], t[2] - t[0]);
                const auto low = glm::min(t[0], glm::min(t[1], t[2])), high = glm::max(t[0], glm::max(t[1], t[2]));
                const int x0 = std::max(0, int(low.x)), x1 = int(std::min(high.x, width - 1.));
                const int y0 = std::max(top, int(std::max(0., low.y))), y1 = int(std::min(high.y, double(bottom)));
                for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
                    const ScreenPoint p(x + .5, y + .5, 0);
                    const double u = cross(t[1] - p, t[2] - p) / area, v = cross(t[2] - p, t[0] - p) / area, w = 1 - u - v;
                    if (std::min({u, v, w}) < -1e-9) continue;
                    const auto depth = static_cast<float>(u * t[0].z + v * t[1].z + w * t[2].z);
                    const auto pixel = std::size_t(y) * width + x;
                    if (image.depth[pixel] < depth) {
                        image.depth[pixel] = depth;
                        image.triangle[pixel] = i;
                    }
                }
            }
        }
    });
    return image;
}
} // namespace meshshade
