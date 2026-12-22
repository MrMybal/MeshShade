// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meshshade/geometry.hpp"
#include <cstring>
#include <unordered_map>
namespace meshshade {
// First vertex sharing each exact position. Split corners must move together to keep a surface closed.
inline std::vector<std::uint32_t> coincident_vertices(const Mesh& mesh) {
    struct Hash {
        std::size_t operator()(const std::array<std::uint32_t, 3>& p) const {
            std::size_t h = 0;
            for (auto v : p) h ^= std::hash<std::uint32_t>{}(v) + 0x9e3779b9u + (h << 6) + (h >> 2);
            return h;
        }
    };
    std::unordered_map<std::array<std::uint32_t, 3>, std::uint32_t, Hash> seen;
    seen.reserve(mesh.vertices.size());
    std::vector<std::uint32_t> result(mesh.vertices.size());
    for (std::uint32_t i = 0; i < result.size(); ++i) {
        const auto point = mesh.vertices[i].position + glm::vec3(0); // Merge signed zeros.
        std::array<std::uint32_t, 3> key;
        std::memcpy(key.data(), &point, sizeof key);
        result[i] = seen.try_emplace(key, i).first->second;
    }
    return result;
}
}
