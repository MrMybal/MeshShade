// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include "meshshade/textures.hpp"
#include <memory>

namespace meshshade {

struct Material;
inline constexpr int default_paint_side = 512;
inline constexpr int max_paint_side = 8192;
struct PaintTarget {
    int side = default_paint_side;
    std::size_t material{};
    std::size_t bytes() const { return std::size_t(side) * side * 4; }
};
enum class PaintChannel { color, normal, roughness, metallic, emissive, mask, count };
enum class PaintBrush { deposit, erase, raised, recessed };
enum class PaintBlend { normal, multiply, screen, overlay };
inline constexpr std::array paint_names{"base_color", "normal", "roughness", "metallic", "emissive", "mask"};
inline constexpr std::array paint_blends{"normal", "multiply", "screen", "overlay"};
inline constexpr std::size_t max_paint_layers = 16;
using PaintPixels = std::vector<std::uint8_t>;

// Canvas pixels inside the UV islands, and the island pixel each surrounding one repeats at composition.
struct PaintCoverage {
    struct Pad { std::uint32_t pixel, source; };
    std::vector<bool> covered;
    std::vector<Pad> padding; // Sorted by pixel.
};

struct PaintLayers {
    std::array<std::shared_ptr<const PaintPixels>, paint_names.size()> planes;
    std::shared_ptr<const PaintCoverage> coverage;
    bool has(PaintChannel channel) const { return bool(planes[static_cast<std::size_t>(channel)]); }
};

struct PaintLayer {
    std::uint64_t id{};
    std::string name;
    float opacity = 1;
    PaintBlend blend{};
    bool visible = true;
    bool locked = false;
    std::shared_ptr<const PaintLayers> pixels;
};

struct PaintStack {
    int resolution = default_paint_side;
    std::uint64_t next_id = 1;
    std::vector<PaintLayer> layers;

    const PaintLayer* find(std::uint64_t id) const;
    bool has(PaintChannel channel) const;
    bool empty_pixels() const;
};

struct PaintDab {
    glm::vec3 center, normal;
    float pressure = 1;
};

struct PaintUvHit {
    PaintDab dab;
    std::uint32_t triangle{};
};

std::vector<int> index_paint_uv(const Mesh& mesh, const cymcp::Cancellation& cancellation, PaintTarget target = {});
// Shared meshes reuse their rasterized layout between calls.
std::vector<int> index_paint_uv(const std::shared_ptr<const Mesh>& mesh, const cymcp::Cancellation& cancellation, PaintTarget target = {});
std::optional<PaintUvHit> pick_paint_uv(const Mesh& mesh, std::span<const int> index, glm::vec2 uv);
std::optional<glm::vec2> project_paint_uv(const Mesh& mesh, std::uint32_t triangle, glm::vec3 local);

struct PaintStroke {
    PaintChannel channel{};
    PaintBrush brush{};
    glm::vec3 value{1};
    float radius = .15f, opacity = .8f, hardness = .4f;
};

struct WetPaint {
    int steps{};
    float diffusion = .65f, drying = .08f, runoff = 0;
    glm::vec3 downhill{0, 0, -1};
};

struct BrushMaterialPreset {
    std::string_view key, name;
    glm::vec3 color;
    float roughness, metallic;
};

std::span<const BrushMaterialPreset> brush_material_presets();

PaintChannel paint_channel(std::string_view name);
std::shared_ptr<const PaintLayers> paint_surface(const std::shared_ptr<const Mesh>& mesh, const PaintLayers* old,
    std::span<const PaintDab> dabs, const PaintStroke& stroke, const cymcp::Cancellation& cancellation, PaintTarget target = {});
std::shared_ptr<const PaintLayers> fill_paint(const std::shared_ptr<const Mesh>& mesh, const PaintLayers* old, PaintChannel channel,
    glm::vec3 value, float opacity, const cymcp::Cancellation& cancellation, PaintTarget target = {});
std::shared_ptr<const PaintLayers> spread_paint(const std::shared_ptr<const Mesh>& mesh, const PaintLayers& old, PaintChannel channel,
    const WetPaint& settings, const cymcp::Cancellation& cancellation, PaintTarget target = {});
cymcp::Json encode_paint(const PaintLayers& layers, int side);
std::shared_ptr<const PaintLayers> decode_paint(const cymcp::Json& data, int side = default_paint_side);
cymcp::Json describe_paint_stack(const PaintStack& stack, bool document = false);
std::shared_ptr<const PaintStack> read_paint_stack(const cymcp::Json& data);
PaintBlend paint_blend(std::string_view blend);
void compose_paint(Material& material);
// Flatten a Shaderixel parent into the same PBR tile used by scene export.
TextureSet flatten_coating(const Material& material, const cymcp::Cancellation& cancellation, float strength);
cymcp::Json export_pbr(const Material& material, const std::filesystem::path& folder, const std::string& prefix,
                       const cymcp::Cancellation& cancellation);

} // namespace meshshade
