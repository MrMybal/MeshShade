// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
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
    float wear{}; // Derived convexity, independent of the sculpt mask.
};

// 32-bit indexed draws. UINT32_MAX is reserved as an invalid vertex ID.
inline constexpr std::size_t mesh_vertex_limit = UINT32_MAX;
inline constexpr std::size_t mesh_index_limit = UINT32_MAX;

// Bound expansion of short procedural commands before allocating their output.
inline constexpr std::size_t generation_bytes = 1ull << 30;
constexpr bool fits_generation(std::size_t vertices, std::size_t indices) {
    return vertices <= mesh_vertex_limit && indices <= mesh_index_limit &&
        vertices * sizeof(Vertex) + indices * sizeof(std::uint32_t) <= generation_bytes;
}

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<std::uint8_t> face_sizes;
    // One slot per polygon. An empty table means slot zero everywhere.
    std::vector<std::uint32_t> face_materials;
    bool custom_normals{};
    // Optional split-vertex channels stay out of the viewport's packed Vertex buffer.
    std::vector<glm::vec4> colors;
    std::vector<glm::vec2> uv1, uv2, uv3; // A layer requires the one before it.
    bool uv_present{};

    using UvLayer = std::vector<glm::vec2> Mesh::*;
    static constexpr std::array<UvLayer, 3> extra_uvs() { return {&Mesh::uv1, &Mesh::uv2, &Mesh::uv3}; }

    void copy_channels(const Mesh& src, std::size_t i) {
        if (!src.colors.empty()) colors.push_back(src.colors.at(i));
        for (const auto layer : extra_uvs()) if (!(src.*layer).empty()) (this->*layer).push_back((src.*layer).at(i));
        uv_present |= src.uv_present;
    }
    void mix_channels(const Mesh& src, std::size_t i, std::size_t j, float t) {
        if (!src.colors.empty()) colors.push_back((1-t)*src.colors.at(i) + t*src.colors.at(j));
        for (const auto layer : extra_uvs()) if (!(src.*layer).empty()) (this->*layer).push_back((1-t)*(src.*layer).at(i) + t*(src.*layer).at(j));
        uv_present |= src.uv_present;
    }

    std::size_t face_count() const { return face_sizes.empty() ? indices.size() / 3 : face_sizes.size(); }
    std::uint32_t slot(std::size_t face) const { return face_materials.empty() ? 0 : face_materials.at(face); }
    std::size_t face_width(std::size_t face) const { return !face_sizes.empty() && face_sizes[face] == 4 ? 6 : 3; }
};

struct MeshFace {
    std::array<std::uint32_t, 4> vertices{};
    std::uint8_t size{3};
    std::uint32_t material{};
};

std::vector<MeshFace> mesh_faces(const Mesh& mesh);
void append_face(Mesh& mesh, const MeshFace& face);
// A quad needs both triangles on one shared diagonal. Turn the others into two triangles and return their count.
std::size_t split_cut_quads(Mesh& mesh);
std::vector<std::array<std::uint32_t, 2>> quad_edge_selection(const Mesh& mesh,
    std::span<const std::array<std::uint32_t, 2>> seeds, bool ring);

struct Primitive {
    std::string_view type;
    glm::vec3 dimensions;
    // Zero keeps the default. Segments run around or across the shape, rings along it or around a tube.
    unsigned segments = 0, rings = 0;
    // Projects up to 0.15 stored rigs and morphs against spheres and knots without a UV seam.
    bool seamless = false;
};
inline constexpr unsigned primitive_detail_limit = 1024;

Mesh make_primitive(Primitive primitive);
Mesh make_sweep(std::span<const glm::vec3> path, std::vector<std::vector<glm::vec2>> sections,
                glm::vec3 up, bool caps, bool smooth, float twist, float smooth_angle = 180.f);
// Turn (radius, height) points about +Z. An open profile with caps is finished on the axis.
Mesh make_revolve(std::vector<glm::vec2> profile, bool closed, bool caps, float angle, unsigned segments,
                  float smooth_angle);
Mesh make_frame(glm::vec3 dimensions, float thickness, float chamfer);
Mesh make_cable(float length, float sag, float radius, unsigned segments, unsigned sides);
// An edge whose neighbourhood leaves no room for the requested radius.
struct BevelLimit {
    std::array<std::uint32_t,2> edge{};
    glm::vec3 position{};           // Middle of the edge, in mesh coordinates.
    double allowed{}, radius{};     // What the edge accepts, and what its piece received.
};
struct BevelResult {
    Mesh mesh;
    std::size_t edges{}, kept{};    // Rounded edges, and edges left sharp on request.
    double radius{}, largest{};     // Smallest and largest radius among separate pieces.
    std::vector<BevelLimit> limits; // Tightest first.
};
// Edges left sharp, as vertex pairs or as marked vertices at both ends.
struct BevelProtection {
    std::span<const std::array<std::uint32_t,2>> edges;
    std::span<const unsigned char> vertices;
};
BevelResult bevel_mesh(const Mesh& mesh, glm::vec3 scale, double radius, unsigned segments, double angle,
                        std::span<const std::array<std::uint32_t,2>> selection, bool clamp, bool smooth,
                        std::optional<std::uint32_t> slot, const BevelProtection& protection = {});
void calculate_normals(Mesh& mesh);
// Rebuild normals after an edit, still smoothing across UV seams that were smooth in the reference.
void update_normals(Mesh& mesh, const Mesh& reference);
Mesh edge_wear_mesh(const Mesh& mesh, bool support_edges);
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
