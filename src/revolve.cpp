// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/geometry.hpp"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace meshshade {
namespace {
using glm::vec2;
using glm::vec3;

double cross(vec2 a, vec2 b, vec2 c) {
    return (double(b.x) - a.x) * (double(c.y) - a.y) - (double(b.y) - a.y) * (double(c.x) - a.x);
}

bool crosses(vec2 a, vec2 b, vec2 c, vec2 d) {
    const auto p = cross(a, b, c), q = cross(a, b, d), r = cross(c, d, a), s = cross(c, d, b);
    return ((p > 0) != (q > 0)) && ((r > 0) != (s > 0)) && p != 0 && q != 0 && r != 0 && s != 0;
}

// Ear clipping of a simple counterclockwise outline.
std::vector<std::array<std::uint32_t, 3>> triangulate(const std::vector<vec2>& points) {
    std::vector<std::uint32_t> ring(points.size());
    for (std::uint32_t i = 0; i < ring.size(); ++i) ring[i] = i;
    std::vector<std::array<std::uint32_t, 3>> result;
    while (ring.size() > 3) {
        std::size_t best = ring.size();
        double quality = -1;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto ia = ring[(i + ring.size() - 1) % ring.size()], ib = ring[i], ic = ring[(i + 1) % ring.size()];
            const auto a = points[ia], b = points[ib], c = points[ic];
            const auto area = cross(a, b, c);
            if (area <= 0) continue;
            const bool blocked = std::ranges::any_of(ring, [&](auto j) {
                return j != ia && j != ib && j != ic && cross(a, b, points[j]) >= 0 &&
                    cross(b, c, points[j]) >= 0 && cross(c, a, points[j]) >= 0;
            });
            if (blocked) continue;
            const auto longest = std::max({glm::distance(a, b), glm::distance(b, c), glm::distance(a, c)});
            const auto score = area / (double(longest) * longest);
            if (score > quality) { quality = score; best = i; }
        }
        if (best == ring.size()) throw std::invalid_argument("The profile cannot be closed. Check for overlapping edges");
        result.push_back({ring[(best + ring.size() - 1) % ring.size()], ring[best], ring[(best + 1) % ring.size()]});
        ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(best));
    }
    if (cross(points[ring[0]], points[ring[1]], points[ring[2]]) > 0) result.push_back({ring[0], ring[1], ring[2]});
    return result;
}
} // namespace

Mesh make_revolve(std::vector<vec2> profile, bool closed, bool caps, float angle, unsigned segments, float smooth_angle) {
    float extent = 0;
    for (const auto p : profile) extent = std::max({extent, p.x, std::abs(p.y)});
    const auto epsilon = std::max(extent, 1e-3f) * 1e-6f;
    for (auto& p : profile) {
        if (p.x < -epsilon) throw std::invalid_argument("Profile radii must be positive");
        if (p.x < epsilon) p.x = 0;
    }
    std::erase_if(profile, [previous = vec2(NAN), epsilon](vec2 p) mutable {
        if (glm::distance(p, previous) <= epsilon) return true;
        previous = p;
        return false;
    });
    if (closed && profile.size() > 1 && glm::distance(profile.front(), profile.back()) <= epsilon) profile.pop_back();
    if (profile.size() < (closed ? 3u : 2u)) throw std::invalid_argument("The profile needs more distinct points");
    if (!(angle > 0) || angle > 360) throw std::invalid_argument("Choose an angle above zero, up to 360 degrees");
    const bool full = angle >= 360 - 1e-4f;
    if (angle > 120.001f * float(segments)) throw std::invalid_argument("Use at least one segment per 120 degrees");
    if (!closed && caps) {
        // Finish at the axis, so that the turned solid has a flat top and bottom.
        if (profile.front().x > 0) profile.insert(profile.begin(), vec2(0, profile.front().y));
        if (profile.back().x > 0) profile.push_back(vec2(0, profile.back().y));
    }
    const bool solid = closed || (profile.front().x == 0 && profile.back().x == 0);
    const auto edges = profile.size() - (closed ? 0 : 1);
    const auto at = [&](std::size_t i) { return profile[i % profile.size()]; };
    if (profile.size() > 2) for (std::size_t i = 0; i < edges; ++i) for (std::size_t j = i + 1; j < edges; ++j)
        if (crosses(at(i), at(i + 1), at(j), at(j + 1))) throw std::invalid_argument("The profile crosses itself");
    if (solid) {
        double area = 0;
        for (std::size_t i = 0; i < profile.size(); ++i)
            area += double(at(i).x) * at(i + 1).y - double(at(i + 1).x) * at(i).y;
        if (std::abs(area) <= double(epsilon) * extent) throw std::invalid_argument("The profile encloses no area");
        if (area < 0) std::ranges::reverse(profile); // Counterclockwise in (radius, height) faces outward.
    } else if (profile.front().y > profile.back().y) std::ranges::reverse(profile);
    if (!fits_generation(2 * edges * (segments + 1ull) + 2 * profile.size(), 6 * edges * std::size_t(segments) + 6 * profile.size()))
        throw std::invalid_argument("Reduce the profile points or the segments");

    std::vector<vec2> normals(edges);
    std::vector<float> lengths{0};
    for (std::size_t i = 0; i < edges; ++i) {
        const auto d = at(i + 1) - at(i);
        const auto length = glm::length(d);
        normals[i] = vec2(d.y, -d.x) / length;
        lengths.push_back(lengths.back() + length);
    }
    const auto limit = std::cos(glm::radians(smooth_angle)) - 1e-6f;
    const auto corner = [&](std::size_t edge, bool last) {
        const bool inside = last ? closed || edge + 1 < edges : closed || edge > 0;
        if (!inside) return normals[edge];
        const auto other = normals[last ? (edge + 1) % edges : (edge + edges - 1) % edges];
        if (glm::dot(other, normals[edge]) < limit) return normals[edge];
        const auto sum = other + normals[edge];
        return glm::length(sum) > 1e-6f ? glm::normalize(sum) : normals[edge];
    };
    std::vector<vec2> turn(segments + 1);
    for (unsigned j = 0; j <= segments; ++j) {
        // The closing column repeats the first one bit for bit.
        const double theta = (full && j == segments ? 0. : double(angle) * j / segments) * std::numbers::pi / 180;
        turn[j] = {static_cast<float>(std::cos(theta)), static_cast<float>(std::sin(theta))};
    }
    Mesh mesh;
    mesh.custom_normals = true;
    mesh.uv_present = true;
    const auto put = [&](vec2 p, vec2 direction, vec3 normal, vec2 uv) {
        mesh.vertices.push_back({{p.x * direction.x, p.x * direction.y, p.y}, normal, uv});
        return static_cast<std::uint32_t>(mesh.vertices.size() - 1);
    };
    for (std::size_t i = 0; i < edges; ++i) {
        const auto a = at(i), b = at(i + 1);
        if (a.x == 0 && b.x == 0) continue; // An edge along the axis has no surface.
        const auto first = corner(i, false), second = corner(i, true);
        const auto start = static_cast<std::uint32_t>(mesh.vertices.size());
        for (unsigned j = 0; j <= segments; ++j) {
            // A corner on the axis points along the middle of its only triangle.
            const auto side = [&](vec2 p, vec2 n, float v) {
                auto direction = turn[j];
                auto u = float(j) / float(segments);
                if (p.x == 0) {
                    direction = glm::normalize(turn[j] + turn[std::min(j + 1, segments)]);
                    u += .5f / float(segments);
                }
                put(p, turn[j], {n.x * direction.x, n.x * direction.y, n.y}, {u, v / lengths.back()});
            };
            side(a, first, lengths[i]);
            side(b, second, lengths[i + 1]);
        }
        for (unsigned j = 0; j < segments; ++j) {
            const auto p = start + 2 * j;
            // p,p+1 share a direction, p+2,p+3 the next one.
            if (a.x == 0) append_face(mesh, {{p, p + 3, p + 1, 0}, 3, 0});
            else if (b.x == 0) append_face(mesh, {{p, p + 2, p + 1, 0}, 3, 0});
            else append_face(mesh, {{p, p + 2, p + 3, p + 1}, 4, 0});
        }
    }
    if (!full && solid && caps) {
        const auto faces = triangulate(profile);
        for (const bool end : {false, true}) {
            const auto direction = turn[end ? segments : 0];
            const auto normal = end ? vec3(-direction.y, direction.x, 0) : vec3(direction.y, -direction.x, 0);
            const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
            for (const auto p : profile) put(p, direction, normal, p / std::max(extent, epsilon));
            for (const auto& f : faces) {
                if (end) append_face(mesh, {{base + f[0], base + f[2], base + f[1], 0}, 3, 0});
                else append_face(mesh, {{base + f[0], base + f[1], base + f[2], 0}, 3, 0});
            }
        }
    }
    if (mesh.indices.empty()) throw std::invalid_argument("The profile generates no surface");
    // Axis points of the closing column belong to no triangle.
    std::vector<std::uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
    std::vector<Vertex> used;
    for (auto& index : mesh.indices) {
        if (remap[index] == UINT32_MAX) {
            remap[index] = static_cast<std::uint32_t>(used.size());
            used.push_back(mesh.vertices[index]);
        }
        index = remap[index];
    }
    mesh.vertices = std::move(used);
    return mesh;
}

} // namespace meshshade
