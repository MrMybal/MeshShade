// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meshshade/face.hpp"
#include "meshshade/raster.hpp"
#include <glm/geometric.hpp>
#include <cmath>
#include <limits>

namespace meshshade {
// Everything around an eyeball seen from its centre, on a round map where one pixel is one angle.
// The outermost layer shows. Its depth is its distance to the centre, in metres.
class Dome {
public:
    static constexpr int size = 640;
    static constexpr double reach = 1.9; // Radians around the front.
    static constexpr double scale = size / 2 / reach;

    explicit Dome(const Face::Eye& eye) : eye_(eye) {}

    double pixel() const { return eye_.radius / scale; } // Metres on the eyeball.
    ScreenPoint at(glm::dvec3 point) const {
        const auto d = point - eye_.centre;
        const double x = glm::dot(d, eye_.right), y = glm::dot(d, eye_.up), side = std::hypot(x, y);
        const double turn = std::atan2(side, glm::dot(d, eye_.forward));
        const double k = side > 0 ? turn * scale / side : 0;
        return {size / 2 + x * k, size / 2 - y * k, turn < reach * 1.2 ? glm::length(d) : std::numeric_limits<double>::quiet_NaN()};
    }
    double angle(double x, double y) const { return std::hypot(x - size / 2, y - size / 2) / scale; }
    glm::dvec3 direction(double x, double y) const {
        const double turn = angle(x, y), side = turn > 0 ? std::sin(turn) / (turn * scale) : 0;
        return std::cos(turn) * eye_.forward + side * ((x - size / 2) * eye_.right - (y - size / 2) * eye_.up);
    }
    RasterBuffer draw(const Face::Patch& patch, std::span<const glm::vec3> positions, const cymcp::Cancellation& cancellation) const {
        std::vector<ScreenPoint> points(patch.vertices.size());
        for (std::size_t i = 0; i < points.size(); ++i) points[i] = at(glm::dvec3(positions[patch.vertices[i]]));
        return rasterize(points, patch.indices, size, size, cancellation);
    }

private:
    const Face::Eye& eye_;
};

// An eye as a camera in front of the head sees it.
class FrontView {
public:
    static constexpr int size = 480;

    explicit FrontView(const Face::Eye& eye) : eye_(eye), right_(glm::normalize(glm::cross(eye.front, glm::dvec3(0, 0, 1)))), up_(glm::cross(right_, eye.front)) {}

    double pixel() const { return 2.4 * eye_.radius / size; } // Metres.
    glm::dvec3 up() const { return up_; }
    std::vector<ScreenPoint> project(const Face::Patch& patch, std::span<const glm::vec3> positions) const {
        std::vector<ScreenPoint> points;
        points.reserve(patch.vertices.size());
        for (const auto v : patch.vertices) {
            const auto d = glm::dvec3(positions[v]) - eye_.centre;
            points.push_back({size / 2 + glm::dot(d, right_) / pixel(), size / 2 - glm::dot(d, up_) / pixel(), glm::dot(d, eye_.front)});
        }
        return points;
    }
    // Pixels where the eyeball shows between the lids. Cover holds the outermost skin.
    std::vector<unsigned char> open(std::span<const glm::vec3> positions, RasterBuffer& cover, const cymcp::Cancellation& cancellation) const;

private:
    const Face::Eye& eye_;
    glm::dvec3 right_, up_;
};

// Empty pixels that the border cannot reach.
inline std::vector<unsigned char> enclosed(const RasterBuffer& image) {
    const auto width = std::size_t(image.width), height = std::size_t(image.height);
    std::vector<unsigned char> hole(width * height);
    for (std::size_t i = 0; i < hole.size(); ++i) hole[i] = !image.covered(i);
    std::vector<std::size_t> reached;
    const auto visit = [&](std::size_t i) { if (hole[i]) hole[i] = 0, reached.push_back(i); };
    for (std::size_t x = 0; x < width; ++x) visit(x), visit((height - 1) * width + x);
    for (std::size_t y = 0; y < height; ++y) visit(y * width), visit(y * width + width - 1);
    while (!reached.empty()) {
        const auto i = reached.back();
        reached.pop_back();
        if (i % width) visit(i - 1);
        if (i % width + 1 < width) visit(i + 1);
        if (i >= width) visit(i - width);
        if (i + width < hole.size()) visit(i + width);
    }
    return hole;
}

inline std::vector<unsigned char> FrontView::open(std::span<const glm::vec3> positions, RasterBuffer& cover, const cymcp::Cancellation& cancellation) const {
    const auto ball = rasterize(project(eye_.ball, positions), eye_.ball.indices, size, size, cancellation);
    cover = rasterize(project(eye_.cover, positions), eye_.cover.indices, size, size, cancellation);
    auto visible = cover;
    for (std::size_t i = 0; i < visible.triangle.size(); ++i)
        if (ball.covered(i) && double(ball.depth[i]) - cover.depth[i] > 2e-4) visible.triangle[i] = RasterBuffer::none;
    return enclosed(visible);
}

// The largest connected part.
inline std::vector<unsigned char> largest(std::vector<unsigned char> hole, std::size_t width) {
    std::vector<unsigned char> best(hole.size());
    std::vector<std::size_t> part, chosen;
    for (std::size_t start = 0; start < hole.size(); ++start) if (hole[start]) {
        part.assign(1, start);
        hole[start] = 0;
        for (std::size_t k = 0; k < part.size(); ++k) {
            const auto visit = [&](std::size_t i) { if (hole[i]) hole[i] = 0, part.push_back(i); };
            const auto i = part[k];
            if (i % width) visit(i - 1);
            if (i % width + 1 < width) visit(i + 1);
            if (i >= width) visit(i - width);
            if (i + width < hole.size()) visit(i + width);
        }
        if (part.size() > chosen.size()) chosen = part;
    }
    for (const auto i : chosen) best[i] = 1;
    return best;
}
} // namespace meshshade
