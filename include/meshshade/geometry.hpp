// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <glm/vec3.hpp>
#include <glm/vec2.hpp>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace meshshade {

struct Vertex {
    glm::vec3 position{};
    glm::vec3 normal{};
    glm::vec2 uv{};
    float mask{};
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<std::uint8_t> face_sizes;
};

struct MeshFace {
    std::array<std::uint32_t, 4> vertices{};
    std::uint8_t size{3};
};

std::vector<MeshFace> mesh_faces(const Mesh& mesh);
void append_face(Mesh& mesh, const MeshFace& face);
std::vector<std::array<std::uint32_t, 2>> quad_edge_selection(const Mesh& mesh,
    std::span<const std::array<std::uint32_t, 2>> seeds, bool ring);

struct Primitive {
    std::string_view type;
    glm::vec3 dimensions;
};

Mesh make_primitive(Primitive primitive);
void calculate_normals(Mesh& mesh);
bool sculpt_inflate(Mesh& mesh, glm::vec3 center, float radius, float amount);
struct BrushDab {
    glm::vec3 center;
    float pressure = 1;
    glm::vec3 motion{};
};
bool sculpt_stroke(Mesh& mesh, std::span<const BrushDab> dabs, std::string_view brush,
                   float radius, float strength, unsigned symmetry);
void sculpt_mask_filter(Mesh& mesh, std::string_view method);
Mesh extract_sculpt_mask(const Mesh& mesh, float threshold, float thickness);
Mesh subdivide(const Mesh& mesh);
void transfer_subdivision_edit(const Mesh& before, const Mesh& edited, Mesh& finer, bool positions_changed);
std::optional<float> intersect(const Mesh& mesh, glm::vec3 origin, glm::vec3 direction,
                               std::uint32_t* triangle = nullptr);

} // namespace meshshade
