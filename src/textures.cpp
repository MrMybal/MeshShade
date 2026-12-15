// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/textures.hpp"
#include "meshshade/workers.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb_image.h>
#include <stb_image_write.h>

#include <algorithm>
#include <limits>
#include <mutex>
#include <map>
#include <fstream>

namespace meshshade {
using cymcp::Json;
using cymcp::Error;

static std::shared_ptr<const TextureImage> read_png(const std::filesystem::path& path, bool flip_green) {
    using Key = std::tuple<std::filesystem::path, bool, std::filesystem::file_time_type, std::uintmax_t>;
    static std::mutex mutex;
    static std::map<Key, std::weak_ptr<const TextureImage>> cache;
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > std::numeric_limits<int>::max()) throw Error("TextureRead", "Cannot read PNG: " + cymcp::path_utf8(path));
    const Key key{path, flip_green, std::filesystem::last_write_time(path, error), size};
    if (error) throw Error("TextureRead", "Cannot stat PNG: " + cymcp::path_utf8(path));
    {
        std::lock_guard lock(mutex);
        if (const auto found = cache.find(key); found != cache.end())
            if (auto existing = found->second.lock()) return existing;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw Error("TextureRead", "PNG is incomplete");
    int width = 0, height = 0, channels = 0;
    using Image = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
    const Image pixels(stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                       &width, &height, &channels, 4), stbi_image_free);
    if (!pixels) throw Error("TextureRead", "Invalid or oversized PNG: " + cymcp::path_utf8(path));
    auto result = std::make_shared<TextureImage>();
    result->width = static_cast<std::uint32_t>(width);
    result->height = static_cast<std::uint32_t>(height);
    result->rgba.assign(pixels.get(), pixels.get() + std::size_t(width) * height * 4);
    if (flip_green)
        for (std::size_t i = 1; i < result->rgba.size(); i += 4) result->rgba[i] = 255 - result->rgba[i];
    std::lock_guard lock(mutex);
    if (cache.size() > 256) std::erase_if(cache, [](const auto& pair) { return pair.second.expired(); });
    cache[key] = result;
    return result;
}

std::shared_ptr<const TextureSet> load_textures(const Json& maps) {
    static const auto defaults = [] {
        constexpr std::array<std::array<std::uint8_t, 4>, TextureSet::layers> colors{{
            {255, 255, 255, 255}, {128, 128, 255, 255}, {255, 255, 255, 255}, {0, 0, 0, 255}, {255, 0, 0, 255},
            {0, 0, 128, 255}, {0, 0, 128, 255}, {128, 128, 255, 255}, {255, 255, 255, 255}}};
        std::array<std::shared_ptr<const TextureImage>, TextureSet::layers> images;
        for (std::size_t i = 0; i < images.size(); ++i)
            images[i] = std::make_shared<TextureImage>(TextureImage{1, 1, {colors[i].begin(), colors[i].end()}});
        return images;
    }();
    auto result = std::make_shared<TextureSet>();
    result->files = maps;
    result->directx_normal = maps.value("directx_normal", false);
    result->images = defaults;
    for (std::size_t i = 0; i < TextureSet::layers; ++i)
        if (const auto file = maps.find(TextureSet::names[i]); file != maps.end())
            result->images[i] = read_png(path_of(*file), i == 7 || (i == 1 && result->directx_normal));
    // glTF permits an independent AO map, or no AO at all. The viewport samples
    // packed ORM. Never modify the decoded cache or the images used for exchange.
    if (maps.contains("occlusion") || maps.value("mr_only", false)) {
        const auto ao = maps.contains("occlusion") ? read_png(path_of(maps.at("occlusion")), false) : nullptr;
        const auto& mr = *result->images[2];
        const auto strength = std::clamp(maps.value("occlusion_strength", 1.f), 0.f, 1.f);
        auto combined = std::make_shared<TextureImage>(mr);
        if (ao && !maps.contains("orm")) {
            combined->width = ao->width;
            combined->height = ao->height;
            combined->rgba.assign(ao->rgba.size(), 255);
        }
        const auto w = combined->width, h = combined->height;
        for (std::size_t y = 0; y < h; ++y)
            for (std::size_t x = 0; x < w; ++x) {
                const int red = ao ? ao->rgba[4 * ((y * ao->height / h) * ao->width + x * ao->width / w)] : 255;
                combined->rgba[4 * (y * w + x)] = static_cast<std::uint8_t>(255.f - strength * (255 - red) + .5f);
            }
        result->images[2] = std::move(combined);
    }
    return result;
}

void write_normal_gl(const TextureSet& textures, const std::filesystem::path& path) {
    // load_textures already flipped the green component for DirectX inputs.
    const auto& normal = *textures.images[1];
    std::ofstream out(path, std::ios::binary);
    const auto write = [](void* stream, void* data, int length) {
        static_cast<std::ofstream*>(stream)->write(static_cast<const char*>(data), length);
    };
    const bool encoded = stbi_write_png_to_func(write, &out, normal.width, normal.height, 4,
                                                 normal.rgba.data(), normal.width * 4) != 0;
    out.close();
    if (!encoded || !out) throw Error("TextureWrite", "Cannot encode OpenGL normal map");
}

Json shaderixel_files(const std::filesystem::path& directory, const std::string& prefix, bool directx) {
    auto maps = Json::object();
    constexpr std::array names{"base_color", "normal", "orm", "emissive", "mesh_maps", "height"};
    const std::array suffixes{"BaseColor", "Normal", directx ? "ORM" : "OcclusionRoughnessMetallic", "Emissive", "MeshMaps", "Height"};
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
