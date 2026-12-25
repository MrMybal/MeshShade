// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/preview.hpp"
#include "parallel.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace meshshade {
using glm::dvec3;

ClayView straight_view(const Mesh& mesh, std::string_view name, std::span<const float> frame, int width, int height) {
    static constexpr std::array<dvec3, straight_views.size()> directions{{{0, -1, 0}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {1, -1, .35}}};
    const auto index = std::ranges::find(straight_views, name) - straight_views.begin();
    const auto eye = glm::normalize(directions.at(static_cast<std::size_t>(index)));
    const auto right = std::abs(eye.z) > .99 ? dvec3(1, 0, 0) : glm::normalize(glm::cross(dvec3(0, 0, 1), eye));
    ClayView view{std::vector<ScreenPoint>(mesh.vertices.size()), {right, eye, glm::cross(eye, right)}};
    parallel_blocks(view.points.size(), 4096, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            const dvec3 p(mesh.vertices[i].position);
            view.points[i] = {glm::dot(view.axes[0], p), -glm::dot(view.axes[2], p), glm::dot(eye, p)};
        }
    });
    glm::dvec2 low(std::numeric_limits<double>::max()), high(std::numeric_limits<double>::lowest());
    for (const auto i : mesh.indices) if (frame.empty() || frame[i] > 0) {
        low = glm::min(low, glm::dvec2(view.points[i]));
        high = glm::max(high, glm::dvec2(view.points[i]));
    }
    if (!(low.x <= high.x)) throw cymcp::Error("Preview", "Nothing to frame");
    const double scale = .92 * std::min(width / std::max(high.x - low.x, 1e-9), height / std::max(high.y - low.y, 1e-9));
    const auto middle = (low + high) * .5;
    for (auto& p : view.points) p = {(p.x - middle.x) * scale + width * .5, (p.y - middle.y) * scale + height * .5, p.z};
    return view;
}

void draw_clay(const Mesh& mesh, const ClayView& view, Pixels& picture, const cymcp::Cancellation& cancellation) {
    // Four samples a pixel smooth the borders.
    constexpr int fine = 2;
    std::vector<ScreenPoint> points(view.points.size());
    parallel_blocks(points.size(), 4096, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) points[i] = {view.points[i].x * fine, view.points[i].y * fine, view.points[i].z};
    });
    const auto image = rasterize(points, mesh.indices, picture.width * fine, picture.height * fine, cancellation);
    parallel_blocks(static_cast<std::size_t>(picture.height), 16, [&](std::size_t begin, std::size_t end) {
        const auto light = glm::normalize(dvec3(-.45, .6, .66));
        for (int y = int(begin); y < int(end); ++y) for (int x = 0; x < picture.width; ++x) {
            double sum = 0;
            int covered = 0;
            for (int j = 0; j < fine; ++j) for (int i = 0; i < fine; ++i) {
                const int px = x * fine + i, py = y * fine + j;
                const auto pixel = std::size_t(py) * image.width + px;
                if (!image.covered(pixel)) continue;
                const auto* t = mesh.indices.data() + 3 * std::size_t(image.triangle[pixel]);
                const auto w = screen_weights(points[t[0]], points[t[1]], points[t[2]], px + .5, py + .5);
                dvec3 n(0);
                for (int k = 0; k < 3; ++k) n += w[k] * dvec3(mesh.vertices[t[k]].normal);
                const dvec3 facing(glm::dot(view.axes[0], n), glm::dot(view.axes[1], n), glm::dot(view.axes[2], n));
                const double length = glm::length(facing) * (facing.y < 0 ? -1 : 1);
                // A lamp on the left and a weak one at the eye, so the dark side keeps its shape.
                const double shade = length ? .1 + .62 * std::max(0., glm::dot(facing, light) / length) + .25 * facing.y / length : .1;
                sum += 255 * std::pow(shade, .7);
                ++covered;
            }
            if (!covered) continue;
            auto* out = picture.at(x, y);
            for (int c = 0; c < 3; ++c)
                out[c] = static_cast<unsigned char>((sum + out[c] * (fine * fine - covered)) / (fine * fine) + .5);
        }
    });
}

std::vector<OutlineSegment> outline(std::span<const ScreenPoint> points, std::span<const std::uint32_t> indices, int width, int height,
                                    double crease, const cymcp::Cancellation& cancellation) {
    const auto image = rasterize(points, indices, width, height, cancellation);
    const auto border = [&](std::size_t a, std::size_t b) {
        if (image.covered(a) != image.covered(b)) return true;
        return image.covered(a) && std::abs(1. / image.depth[a] - 1. / image.depth[b]) > crease;
    };
    std::vector<OutlineSegment> lines;
    // Edges between unlike pixels. A run of them along one row or column is a single line.
    for (int y = 0; y < height; ++y) for (int x = 0; x < width;) {
        const auto at = [&](int i) { return std::size_t(y) * width + i; };
        int end = x;
        while (end < width && y + 1 < height && border(at(end), at(end) + width)) ++end;
        if (end > x) lines.push_back({{x, y + 1}, {end, y + 1}});
        x = std::max(end, x + 1);
    }
    for (int x = 0; x + 1 < width; ++x) for (int y = 0; y < height;) {
        int end = y;
        while (end < height && border(std::size_t(end) * width + x, std::size_t(end) * width + x + 1)) ++end;
        if (end > y) lines.push_back({{x + 1, y}, {x + 1, end}});
        y = std::max(end, y + 1);
    }
    return lines;
}
} // namespace meshshade
