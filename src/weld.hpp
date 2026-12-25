// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meshshade/geometry.hpp"
#include <bit>
#include <cstring>
namespace meshshade {
// Bits of a point, with both zeros merged.
template<class Point>
auto point_key(Point point) {
    point += Point(0);
    std::array<std::uint32_t, sizeof(Point) / 4> key;
    std::memcpy(key.data(), &point, sizeof key);
    return key;
}
// First index sharing each key. Open addressing: dense heads have millions of vertices and few duplicates.
template<class Key>
std::vector<std::uint32_t> first_matches(std::size_t count, Key key) {
    std::vector<std::uint32_t> result(count);
    std::vector<std::uint32_t> slots(std::bit_ceil(std::max<std::size_t>(16, count * 2)), UINT32_MAX);
    const auto last = slots.size() - 1;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto wanted = key(i);
        std::uint64_t hash = 0;
        for (const auto v : wanted) hash = (hash ^ v) * 0x9e3779b97f4a7c15ull, hash ^= hash >> 32;
        for (auto at = static_cast<std::size_t>(hash) & last;; at = (at + 1) & last) {
            if (slots[at] == UINT32_MAX) result[i] = slots[at] = i;
            else if (key(slots[at]) == wanted) result[i] = slots[at];
            else continue;
            break;
        }
    }
    return result;
}
// First vertex sharing each exact position. Split corners must move together to keep a surface closed.
inline std::vector<std::uint32_t> coincident_vertices(const Mesh& mesh) {
    return first_matches(mesh.vertices.size(), [&](std::uint32_t i) { return point_key(mesh.vertices[i].position); });
}
}
