// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <array>
#include <cstdint>

namespace meshshade {
struct Mesh;

struct TextureSet {
    static constexpr std::uint32_t side = 512;
    static constexpr std::uint32_t layers = 5;
    static constexpr std::size_t layer_bytes = side * side * 4;
    static constexpr std::size_t byte_size = layer_bytes * layers;
    cymcp::Json files;
    bool directx_normal{};
    std::vector<std::uint8_t> rgba;
};

std::shared_ptr<const TextureSet> load_textures(const cymcp::Json& maps);
cymcp::Json shaderixel_files(const std::filesystem::path& directory, const std::string& prefix,
                             bool directx);
void bake_shaderixel_maps(const Mesh& mesh, const std::filesystem::path& output, int resolution, int rays,
                          const cymcp::Cancellation& cancellation);

} // namespace meshshade
