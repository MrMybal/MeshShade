// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/textures.hpp"
#include "meshshade/workers.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 8192
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace meshshade {
using cymcp::Json;
using cymcp::Error;

static void read_png(const std::filesystem::path& path, std::uint8_t* output) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > 64 * 1024 * 1024) throw Error("TextureRead", "Cannot read PNG: " + cymcp::path_utf8(path));
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw Error("TextureRead", "PNG is incomplete");
    int width = 0, height = 0, channels = 0;
    using Image = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
    const Image pixels(stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                       &width, &height, &channels, 4), stbi_image_free);
    if (!pixels) throw Error("TextureRead", "Invalid or oversized PNG: " + cymcp::path_utf8(path));
    const auto size_out = static_cast<int>(TextureSet::side);
    for (int y = 0; y < size_out; ++y) {
        const float row = std::clamp((static_cast<float>(y) + 0.5f) * static_cast<float>(height) /
                                     static_cast<float>(size_out) - 0.5f, 0.0f, static_cast<float>(height - 1));
        const int y0 = static_cast<int>(row);
        const int y1 = std::min(y0 + 1, height - 1);
        const float fy = row - static_cast<float>(y0);
        for (int x = 0; x < size_out; ++x) {
            const float col = std::clamp((static_cast<float>(x) + 0.5f) * static_cast<float>(width) /
                                         static_cast<float>(size_out) - 0.5f, 0.0f, static_cast<float>(width - 1));
            const int x0 = static_cast<int>(col);
            const int x1 = std::min(x0 + 1, width - 1);
            const float fx = col - static_cast<float>(x0);
            for (int channel = 0; channel < 4; ++channel) {
                const auto* image = pixels.get();
                const auto p = [&](int u, int v) { return image[(v * width + u) * 4 + channel]; };
                const auto hi = std::lerp(float(p(x0, y0)), float(p(x1, y0)), fx);
                const auto lo = std::lerp(float(p(x0, y1)), float(p(x1, y1)), fx);
                output[(y * size_out + x) * 4 + channel] = static_cast<std::uint8_t>(std::lround(std::lerp(hi, lo, fy)));
            }
        }
    }
}

std::shared_ptr<const TextureSet> load_textures(const Json& maps) {
    constexpr std::array names{"base_color", "normal", "orm", "emissive", "mesh_maps"};
    constexpr std::array<std::array<std::uint8_t, 4>, TextureSet::layers> defaults{{
        {255, 255, 255, 255}, {128, 128, 255, 255}, {255, 255, 255, 255}, {0, 0, 0, 255}, {255, 0, 0, 255}}};
    auto result = std::make_shared<TextureSet>();
    result->files = maps;
    result->directx_normal = maps.value("directx_normal", false);
    result->rgba.resize(TextureSet::byte_size);
    for (std::size_t layer = 0; layer < names.size(); ++layer) {
        auto* output = result->rgba.data() + layer * TextureSet::layer_bytes;
        if (const auto file = maps.find(names[layer]); file != maps.end()) {
            read_png(path_of(*file), output);
        } else {
            for (std::size_t byte = 0; byte < TextureSet::layer_bytes; byte += 4)
                std::ranges::copy(defaults[layer], output + byte);
        }
    }
    if (result->directx_normal && maps.contains("normal")) {
        auto* normal = result->rgba.data() + TextureSet::layer_bytes;
        for (std::size_t i = 1; i < TextureSet::layer_bytes; i += 4) normal[i] = 255 - normal[i];
    }
    return result;
}

Json shaderixel_files(const std::filesystem::path& directory, const std::string& prefix, bool directx) {
    auto maps = Json::object();
    constexpr std::array names{"base_color", "normal", "orm", "emissive", "mesh_maps"};
    const std::array suffixes{"BaseColor", "Normal", directx ? "ORM" : "OcclusionRoughnessMetallic", "Emissive", "MeshMaps"};
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto file = directory / path_of(prefix + "_" + suffixes[i] + ".png");
        if (std::filesystem::is_regular_file(file))
            maps[names[i]] = cymcp::path_utf8(std::filesystem::absolute(file));
    }
    if (maps.empty()) throw Error("TextureRead", "No Shaderixel PBR maps match the export prefix");
    maps["directx_normal"] = directx;
    return maps;
}
} // namespace meshshade
