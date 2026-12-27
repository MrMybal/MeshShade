// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <array>
#include <glm/vec3.hpp>
#include <cstdint>

namespace meshshade {
struct Mesh;
struct Object;

struct TextureImage {
    std::uint32_t width = 1, height = 1;
    std::vector<std::uint8_t> rgba;
};

struct TextureSet {
    static constexpr std::uint32_t layers = 9;
    static constexpr std::array names{"base_color", "normal", "orm", "emissive", "mesh_maps",
                                      "Patina", "Deposit", "DetailNormal", "height"};
    cymcp::Json files;
    bool directx_normal{};
    std::array<std::shared_ptr<const TextureImage>, layers> images;
};

std::shared_ptr<const TextureSet> load_textures(const cymcp::Json& maps);
void write_normal_gl(const TextureSet& textures, const std::filesystem::path& path);
cymcp::Json shaderixel_files(const std::filesystem::path& directory, const std::string& prefix,
                             bool directx);
cymcp::Json bake_high_to_low(const Mesh& low, const Object& source, glm::vec3 offset,
                             const std::filesystem::path& directory, const cymcp::Json& params,
                             const cymcp::Cancellation& cancellation);
// Zero distances keep the defaults, fractions of the mesh radius. Returns the distances used, in metres.
cymcp::Json bake_shaderixel_maps(const Mesh& mesh, const std::filesystem::path& output, int resolution, int rays,
                                 const cymcp::Cancellation& cancellation, double edge_radius = 0, double ao_distance = 0);

} // namespace meshshade
