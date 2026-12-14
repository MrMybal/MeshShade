// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/paint.hpp"
#include "meshshade/session.hpp"
#include "meshshade/workers.hpp"

#include <stb_image.h>
#include <stb_image_write.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/exponential.hpp>
#include <glm/vec4.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <ranges>

namespace meshshade {
namespace {

constexpr std::array slots{0, 1, 2, 2, 3};
constexpr std::array suffixes{"BaseColor", "Normal", "OcclusionRoughnessMetallic", "Emissive", "MeshMaps", "Height"};
constexpr std::array texture_fields{"base_color", "normal", "orm", "emissive", "mesh_maps", "height"};
using cymcp::Error;
using cymcp::Json;
using glm::vec2;
using glm::vec3;
using glm::vec4;

struct Frame {
    vec3 normal{}, tangent{}, bitangent{};
    float pixel_scale{};
};

struct Texel {
    vec3 position{};
    int triangle = -1;
};

struct Surface {
    std::vector<Frame> triangles;
    std::vector<Texel> texels;
    std::vector<int> covered;
};

float wedge(vec2 a, vec2 b) { return a.x * b.y - a.y * b.x; }

Surface rasterize(const Mesh& mesh, const cymcp::Cancellation& cancellation, PaintTarget target) {
    const int side = target.side;
    if (side < 1 || side > max_paint_side) throw Error("PaintStack", "Invalid canvas size");
    Surface surface;
    surface.triangles.resize(mesh.indices.size() / 3);
    surface.texels.resize(side * side);
    std::size_t visits = 0, face = 0, end = 0;
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        if ((i / 3) % 1024 == 0) cancellation.check();
        if (i == end) end += mesh.face_width(face++);
        if (mesh.slot(face - 1) != target.material) continue;
        const auto& a = mesh.vertices[mesh.indices[i]];
        const auto& b = mesh.vertices[mesh.indices[i + 1]];
        const auto& c = mesh.vertices[mesh.indices[i + 2]];
        const auto v = b.uv - a.uv, w = c.uv - a.uv;
        const auto determinant = wedge(v, w);
        const auto e = b.position - a.position, f = c.position - a.position;
        const auto normal = glm::cross(e, f);
        if (std::abs(determinant) < 1e-12f || glm::dot(normal, normal) < 1e-18f) continue;
        const auto low = glm::min(a.uv, glm::min(b.uv, c.uv));
        const auto high = glm::max(a.uv, glm::max(b.uv, c.uv));
        if (low.x < -1e-5f || low.y < -1e-5f || high.x > 1.00001f || high.y > 1.00001f)
            throw Error("PaintUV", "Use UV islands inside the 0–1 tile. Unwrap the mesh in Paint.");
        const auto u_dir = (e * w.y - f * v.y) / determinant;
        const auto v_dir = (f * v.x - e * w.x) / determinant;
        const auto n = glm::normalize(normal), t = glm::normalize(u_dir);
        surface.triangles[i / 3] = {n, t, glm::cross(n, t) * std::copysign(1.f, determinant),
                                    std::max(glm::length(u_dir), glm::length(v_dir)) / side};
        const int x0 = std::clamp(int(std::floor(low.x * side)), 0, side - 1);
        const int x1 = std::clamp(int(std::floor(high.x * side)), 0, side - 1);
        const int y0 = std::clamp(int(std::floor((1 - high.y) * side)), 0, side - 1);
        const int y1 = std::clamp(int(std::floor((1 - low.y) * side)), 0, side - 1);
        visits += static_cast<std::size_t>(x1 - x0 + 1) * (y1 - y0 + 1);
        if (visits > std::max<std::size_t>(40'000'000, std::size_t(side) * side * 16)) throw Error("PaintUV", "UV layout exceeds the painting budget");
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const auto point = vec2((float(x) + .5f) / side, 1 - (float(y) + .5f) / side) - a.uv;
            const auto s = wedge(point, w) / determinant, t_uv = wedge(v, point) / determinant;
            const auto margin = std::min({s, t_uv, 1 - s - t_uv});
            if (margin < -1e-5f) continue;
            const auto position = a.position + s * e + t_uv * f;
            const auto index = y * side + x;
            auto& texel = surface.texels[index];
            if (texel.triangle < 0) surface.covered.push_back(index);
            else if (margin > .001f && glm::distance(texel.position, position) > 1e-4f)
                throw Error("PaintUV", "UV faces overlap. Unwrap the mesh in Paint to give each face its own pixels.");
            texel = {position, static_cast<int>(i / 3)};
        }
    }
    if (surface.covered.empty()) throw Error("PaintUV", "There are no paintable UV islands. Unwrap the mesh in Paint.");
    return surface;
}

std::uint8_t encode(float value) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255));
}

vec4 read_pixel(const std::uint8_t* data) {
    return vec4(data[0], data[1], data[2], data[3]) / 255.f;
}

void write_pixel(std::uint8_t* data, vec4 pixel) {
    for (int i = 0; i < 4; ++i) data[i] = encode(pixel[i]);
}

vec3 unit_normal(vec3 direction) {
    if (glm::dot(direction, direction) < .00001f) return {0, 0, 1};
    return glm::normalize(direction);
}

vec3 relief(const PaintStroke& stroke, const Frame& triangle, vec3 offset) {
    if (stroke.brush != PaintBrush::raised && stroke.brush != PaintBrush::recessed) return stroke.value;
    const float strength = (stroke.brush == PaintBrush::raised ? 1.f : -1.f) * stroke.value.x * 2.4f / stroke.radius;
    const vec3 slope(glm::dot(offset, triangle.tangent), glm::dot(offset, triangle.bitangent), 0);
    return unit_normal(slope * strength + vec3(0, 0, 1)) * .5f + .5f;
}

std::string encoded_png(const PaintPixels& pixels, int side) {
    std::vector<std::uint8_t> bytes;
    const auto collect = [](void* context, void* data, int length) {
        auto& out = *static_cast<PaintPixels*>(context);
        const auto* first = static_cast<const std::uint8_t*>(data);
        out.insert(out.end(), first, first + length);
    };
    if (!stbi_write_png_to_func(collect, &bytes, side, side, 4, pixels.data(), side * 4))
        throw Error("PaintEncode", "Could not encode the paint layer");
    constexpr std::string_view digits = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        hex.push_back(digits[byte >> 4]);
        hex.push_back(digits[byte & 15]);
    }
    return hex;
}

PaintPixels decoded_png(const std::string& hex, int side) {
    const auto paint_bytes = PaintTarget{side}.bytes();
    if (hex.empty() || hex.size() % 2 || hex.size() > 3 * paint_bytes + 1024)
        throw Error("PaintDecode", "Invalid embedded paint size");
    const auto digit = [](char value) {
        if (value >= '0' && value <= '9') return value - '0';
        if (value >= 'a' && value <= 'f') return value - 'a' + 10;
        throw Error("PaintDecode", "Invalid embedded paint encoding");
    };
    PaintPixels bytes(hex.size() / 2);
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<std::uint8_t>((digit(hex[2 * i]) << 4) | digit(hex[2 * i + 1]));
    int width{}, height{}, components{};
    const int size = static_cast<int>(bytes.size());
    if (!stbi_info_from_memory(bytes.data(), size, &width, &height, &components) || width != side || height != side)
        throw Error("PaintDecode", "Invalid embedded paint dimensions");
    using Image = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
    const Image pixels(stbi_load_from_memory(bytes.data(), size, &width, &height, &components, 4), stbi_image_free);
    if (!pixels) throw Error("PaintDecode", "Could not decode the paint layer");
    return {pixels.get(), pixels.get() + paint_bytes};
}

} // namespace

PaintChannel paint_channel(std::string_view name) {
    const auto found = std::ranges::find(paint_names, name);
    if (found == paint_names.end()) throw Error("PaintChannel", "Unknown paint channel");
    return static_cast<PaintChannel>(found - paint_names.begin());
}

std::vector<int> index_paint_uv(const Mesh& mesh, const cymcp::Cancellation& cancellation, PaintTarget target) {
    const auto surface = rasterize(mesh, cancellation, target);
    std::vector<int> index(surface.texels.size(), -1);
    for (const auto pixel : surface.covered) index[pixel] = surface.texels[pixel].triangle;
    return index;
}

std::optional<PaintUvHit> pick_paint_uv(const Mesh& mesh, std::span<const int> index, vec2 uv) {
    const auto side = static_cast<int>(std::sqrt(index.size()));
    if (!side || index.size() != std::size_t(side) * side || uv.x < 0 || uv.y < 0 || uv.x > 1 || uv.y > 1) return {};
    const int x = std::min(static_cast<int>(uv.x * side), side - 1);
    const int y = std::min(static_cast<int>((1 - uv.y) * side), side - 1);
    const auto sample = [&](int px, int py) -> std::optional<PaintUvHit> {
        const int triangle = index[py * side + px];
        if (triangle < 0) return {};
        const auto offset = static_cast<std::size_t>(triangle) * 3;
        const auto& a = mesh.vertices[mesh.indices[offset]];
        const auto& b = mesh.vertices[mesh.indices[offset + 1]];
        const auto& c = mesh.vertices[mesh.indices[offset + 2]];
        const auto v = b.uv - a.uv, w = c.uv - a.uv, d = uv - a.uv;
        const auto determinant = wedge(v, w);
        const auto u = wedge(d, w) / determinant, t = wedge(v, d) / determinant;
        if (std::min({u, t, 1 - u - t}) < -1e-5f) return {};
        const auto e = b.position - a.position, f = c.position - a.position;
        return PaintUvHit{{a.position + e * u + f * t, glm::normalize(glm::cross(e, f)), 1},
                          static_cast<std::uint32_t>(triangle)};
    };
    if (auto exact = sample(x, y)) return exact;
    for (int ny = std::max(0, y - 1); ny <= std::min(side - 1, y + 1); ++ny)
        for (int nx = std::max(0, x - 1); nx <= std::min(side - 1, x + 1); ++nx)
            if (auto neighbor = sample(nx, ny)) return neighbor;
    return {};
}

std::optional<vec2> project_paint_uv(const Mesh& mesh, std::uint32_t triangle, vec3 point) {
    const auto offset = static_cast<std::size_t>(triangle) * 3;
    if (offset + 2 >= mesh.indices.size()) return {};
    const auto& a = mesh.vertices[mesh.indices[offset]];
    const auto& b = mesh.vertices[mesh.indices[offset + 1]];
    const auto& c = mesh.vertices[mesh.indices[offset + 2]];
    const auto e = b.position - a.position, f = c.position - a.position;
    const auto n = glm::cross(e, f);
    const float denominator = glm::dot(n, n);
    if (denominator <= 1e-20f || std::abs(wedge(b.uv - a.uv, c.uv - a.uv)) <= 1e-12f) return {};
    const auto d = point - a.position;
    const float u = glm::dot(glm::cross(d, f), n) / denominator;
    const float v = glm::dot(glm::cross(e, d), n) / denominator;
    return a.uv + (b.uv - a.uv) * u + (c.uv - a.uv) * v;
}

PaintBlend paint_blend(std::string_view name) {
    const auto found = std::ranges::find(paint_blends, name);
    if (found == paint_blends.end()) throw Error("PaintBlend", "Unknown paint blend mode");
    return static_cast<PaintBlend>(found - paint_blends.begin());
}

std::span<const BrushMaterialPreset> brush_material_presets() {
    // Shaderixel (GPL-3.0-or-later), src/ui/MaterialLayers.cpp.
    static constexpr BrushMaterialPreset presets[]{
        {"red_paint", "Red paint", {.70f, .08f, .06f}, .35f, 0},
        {"white_plastic", "White plastic", {.86f, .86f, .84f}, .42f, 0},
        {"rubber", "Rubber", {.05f, .05f, .05f}, .92f, 0},
        {"gold", "Gold", {1, .78f, .34f}, .25f, 1},
        {"copper", "Copper", {.95f, .64f, .54f}, .32f, 1},
        {"chrome", "Chrome", {.92f, .92f, .94f}, .06f, 1},
        {"raw_iron", "Raw iron", {.56f, .57f, .58f}, .55f, 1},
        {"rust", "Rust", {.45f, .20f, .08f}, .88f, .15f}
    };
    return presets;
}

const PaintLayer* PaintStack::find(std::uint64_t id) const {
    if (!id) return layers.empty() ? nullptr : &layers.back();
    const auto found = std::ranges::find(layers, id, &PaintLayer::id);
    return found == layers.end() ? nullptr : &*found;
}

bool PaintStack::has(PaintChannel channel) const {
    return std::ranges::any_of(layers, [&](const PaintLayer& layer) {
        return layer.visible && layer.opacity > 0 && layer.pixels && layer.pixels->has(channel);
    });
}

bool PaintStack::empty_pixels() const {
    return std::ranges::none_of(layers, [](const PaintLayer& layer) {
        return layer.pixels && std::ranges::any_of(layer.pixels->planes, [](const auto& plane) { return bool(plane); });
    });
}

std::shared_ptr<const PaintLayers> paint_surface(const Mesh& mesh, const PaintLayers* old,
    std::span<const PaintDab> dabs, const PaintStroke& stroke, const cymcp::Cancellation& cancellation, PaintTarget target) {
    const auto surface = rasterize(mesh, cancellation, target);
    auto layers = old ? std::make_shared<PaintLayers>(*old) : std::make_shared<PaintLayers>();
    auto& layer = layers->planes[static_cast<std::size_t>(stroke.channel)];
    const bool erase = stroke.brush == PaintBrush::erase;
    if (erase && !layer) throw Error("EmptyPaintStroke", "There is no paint in this channel to erase");
    auto pixels = layer ? std::make_shared<PaintPixels>(*layer) :
                          std::make_shared<PaintPixels>(target.bytes());
    bool changed = false;
    const float radius2 = stroke.radius * stroke.radius;
    std::size_t counter = 0;
    for (const auto index : surface.covered) {
        if (counter++ % 4096 == 0) cancellation.check();
        const auto& texel = surface.texels[index];
        const auto& triangle = surface.triangles[texel.triangle];
        float coverage = 0;
        vec3 brush_color{};
        for (const auto& dab : dabs) {
            if (glm::dot(triangle.normal, dab.normal) < .12f || dab.pressure <= 0) continue;
            const auto offset = texel.position - dab.center;
            if (std::abs(glm::dot(offset, dab.normal)) > stroke.radius * .45f) continue;
            const auto distance2 = glm::dot(offset, offset);
            if (distance2 >= radius2) continue;
            const float border = std::clamp((1 - std::sqrt(distance2 / radius2)) /
                                           std::max(.001f, 1 - stroke.hardness), 0.f, 1.f);
            const float alpha = border * border * (3 - 2 * border) * stroke.opacity * dab.pressure;
            if (alpha > coverage) {
                coverage = alpha;
                brush_color = relief(stroke, triangle, offset);
            }
        }
        if (encode(coverage) == 0) continue;
        auto* data = pixels->data() + 4 * index;
        const auto previous = read_pixel(data);
        const float retained = previous.a * (1 - coverage);
        const float alpha = erase ? retained : retained + coverage;
        if (encode(alpha) == 0) write_pixel(data, vec4(0));
        else if (erase) data[3] = encode(alpha);
        else write_pixel(data, {(vec3(previous) * retained + brush_color * coverage) / alpha, alpha});
        changed |= read_pixel(data) != previous;
    }
    if (!changed) throw Error("EmptyPaintStroke", "No paintable pixels changed under the brush");
    layer = std::move(pixels);
    return layers;
}

std::shared_ptr<const PaintLayers> fill_paint(const Mesh& mesh, const PaintLayers* old, PaintChannel channel,
    vec3 value, float opacity, const cymcp::Cancellation& cancellation, PaintTarget target) {
    if (opacity <= 0) throw Error("PaintFill", "The fill opacity must be positive");
    const auto surface = rasterize(mesh, cancellation, target);
    auto layers = old ? std::make_shared<PaintLayers>(*old) : std::make_shared<PaintLayers>();
    auto& layer = layers->planes[static_cast<std::size_t>(channel)];
    auto pixels = layer ? std::make_shared<PaintPixels>(*layer) :
                          std::make_shared<PaintPixels>(target.bytes());
    for (const auto index : surface.covered) {
        auto* data = pixels->data() + 4 * index;
        const auto previous = read_pixel(data);
        const float retained = previous.a * (1 - opacity);
        const float alpha = retained + opacity;
        write_pixel(data, {(vec3(previous) * retained + value * opacity) / alpha, alpha});
    }
    layer = std::move(pixels);
    return layers;
}

std::shared_ptr<const PaintLayers> spread_paint(const Mesh& mesh, const PaintLayers& old, PaintChannel channel,
    const WetPaint& settings, const cymcp::Cancellation& cancellation, PaintTarget target) {
    const auto slot = static_cast<std::size_t>(channel);
    if (!old.planes[slot]) throw Error("PaintFlow", "Paint this channel before starting diffusion");
    const auto surface = rasterize(mesh, cancellation, target);
    auto layers = std::make_shared<PaintLayers>(old);
    const auto side = target.side, pixel_count = side * side;
    std::vector<vec4> current(pixel_count), next(pixel_count);
    std::vector<std::array<int, 4>> neighbors(pixel_count);
    std::vector<std::array<float, 4>> runoff;
    if (settings.runoff > 0) runoff.resize(pixel_count);
    for (const auto index : surface.covered) {
        auto sample = read_pixel(old.planes[slot]->data() + 4 * index);
        current[index] = {vec3(sample) * sample.a, sample.a};
        const auto& center = surface.texels[index];
        const std::array candidates{index % side ? index - 1 : -1, index % side < side - 1 ? index + 1 : -1,
                                    index >= side ? index - side : -1, index < pixel_count - side ? index + side : -1};
        auto& adjacent = neighbors[index];
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            adjacent[i] = index;
            if (candidates[i] < 0) continue;
            const auto& other = surface.texels[candidates[i]];
            if (other.triangle < 0) continue;
            const auto limit = 2 * std::max(surface.triangles[center.triangle].pixel_scale,
                                            surface.triangles[other.triangle].pixel_scale);
            const auto step = other.position - center.position;
            const auto distance = glm::length(step);
            if (distance > limit) continue;
            adjacent[i] = candidates[i];
            if (!runoff.empty() && distance > 1e-7f)
                runoff[index][i] = std::max(0.f, glm::dot(step / distance, settings.downhill));
        }
    }
    for (int step = 0; step < settings.steps; ++step) {
        cancellation.check();
        const float wetness = std::pow(1 - settings.drying, static_cast<float>(step));
        const float drift = .07f * settings.runoff * wetness;
        const float diffusion = settings.diffusion * wetness * (runoff.empty() ? 1.f : .72f);
        for (const auto index : surface.covered) {
            vec4 mean(0), moved(0);
            for (const auto other : neighbors[index]) mean += current[other] * .25f;
            if (!runoff.empty()) for (std::size_t i = 0; i < 4; ++i) {
                const auto other = neighbors[index][i];
                if (other != index)
                    moved += current[other] * runoff[other][i ^ 1] - current[index] * runoff[index][i];
            }
            next[index] = glm::mix(current[index], mean, diffusion) + moved * drift;
        }
        current.swap(next);
    }
    auto pixels = std::make_shared<PaintPixels>(*old.planes[slot]);
    for (const auto index : surface.covered) {
        const auto sample = current[index];
        write_pixel(pixels->data() + 4 * index, encode(sample.a) > 0 ? vec4(vec3(sample) / sample.a, sample.a) : vec4(0));
    }
    layers->planes[slot] = std::move(pixels);
    return layers;
}

Json encode_paint(const PaintLayers& layers, int side) {
    auto result = Json::object();
    for (std::size_t i = 0; i < paint_names.size(); ++i)
        if (layers.planes[i]) result[paint_names[i]] = encoded_png(*layers.planes[i], side);
    return result;
}

std::shared_ptr<const PaintLayers> decode_paint(const Json& data, int side) {
    if (!data.is_object() || data.empty() || data.size() > paint_names.size())
        throw Error("PaintDecode", "Invalid embedded paint layers");
    auto layers = std::make_shared<PaintLayers>();
    for (const auto& [name, image] : data.items()) {
        const auto channel = static_cast<std::size_t>(paint_channel(name));
        if (!image.is_string()) throw Error("PaintDecode", "Expected embedded paint PNG");
        layers->planes[channel] = std::make_shared<PaintPixels>(decoded_png(image.get_ref<const std::string&>(), side));
    }
    return layers;
}

Json describe_paint_stack(const PaintStack& stack, bool document) {
    auto layers = Json::array();
    for (const auto& layer : stack.layers) {
        Json item{{"id", layer.id}, {"name", layer.name}, {"visible", layer.visible}, {"locked", layer.locked},
                  {"opacity", layer.opacity}, {"blend", paint_blends[static_cast<std::size_t>(layer.blend)]}};
        auto channels = Json::array();
        if (layer.pixels) for (std::size_t i = 0; i < paint_names.size(); ++i)
            if (layer.pixels->planes[i]) channels.push_back(paint_names[i]);
        if (document && !channels.empty()) item["pixels"] = encode_paint(*layer.pixels, stack.resolution);
        if (!document) item["channels"] = std::move(channels);
        layers.push_back(std::move(item));
    }
    return {{"layers", std::move(layers)}, {"next_id", stack.next_id}, {"resolution", stack.resolution}};
}

std::shared_ptr<const PaintStack> read_paint_stack(const Json& data) {
    if (!data.is_object() || (data.contains("resolution") && (!data.at("resolution").is_number_integer() ||
        data.at("resolution") < 1 || data.at("resolution") > max_paint_side)))
        throw Error("PaintStack", "Unsupported paint stack resolution");
    const auto& entries = data.at("layers");
    if (!entries.is_array() || entries.size() > max_paint_layers) throw Error("PaintStack", "Invalid layer count");
    auto stack = std::make_shared<PaintStack>();
    stack->resolution = data.value("resolution", default_paint_side);
    constexpr std::uint64_t max_id = 9007199254740991ULL;
    for (const auto& entry : entries) {
        PaintLayer layer;
        if (!entry.at("id").is_number_integer() || !entry.at("opacity").is_number())
            throw Error("PaintStack", "Invalid layer properties");
        layer.id = entry.at("id").get<std::uint64_t>();
        layer.opacity = entry.at("opacity").get<float>();
        layer.name = entry.at("name").get<std::string>();
        if (layer.id == 0 || layer.id >= max_id || stack->find(layer.id) || layer.name.empty() ||
            layer.name.size() > 384 || !std::isfinite(layer.opacity) || layer.opacity < 0 || layer.opacity > 1)
            throw Error("PaintStack", "Invalid paint layer properties");
        layer.visible = entry.at("visible").get<bool>();
        layer.locked = entry.value("locked", false);
        layer.blend = paint_blend(entry.at("blend").get_ref<const std::string&>());
        if (entry.contains("pixels")) layer.pixels = decode_paint(entry.at("pixels"), stack->resolution);
        stack->next_id = std::max(stack->next_id, layer.id + 1);
        stack->layers.push_back(std::move(layer));
    }
    const auto next = data.value("next_id", stack->next_id);
    if (next < stack->next_id || next > max_id) throw Error("PaintStack", "Invalid layer ID sequence");
    stack->next_id = next;
    return stack;
}

namespace {

vec3 blend_paint(vec3 base, vec3 top, PaintBlend mode) {
    switch (mode) {
    case PaintBlend::multiply: return base * top;
    case PaintBlend::screen: return 1.f - (1.f - base) * (1.f - top);
    case PaintBlend::overlay: {
        auto result = 2.f * base * top;
        for (int i = 0; i < 3; ++i)
            if (base[i] > .5f) result[i] = 1.f - 2.f * (1.f - base[i]) * (1.f - top[i]);
        return result;
    }
    default: return top;
    }
}

vec3 to_srgb(vec3 rgb) {
    for (int i = 0; i < 3; ++i)
        rgb[i] = rgb[i] <= .0031308f ? 12.92f * rgb[i] : 1.055f * std::pow(rgb[i], 1.f / 2.4f) - .055f;
    return rgb;
}

vec3 to_linear(vec3 rgb) {
    for (int i = 0; i < 3; ++i)
        rgb[i] = rgb[i] <= .04045f ? rgb[i] / 12.92f : std::pow((rgb[i] + .055f) / 1.055f, 2.4f);
    return rgb;
}

// Evaluate at PNG pixel centers, with independent native dimensions and repeat wrapping.
vec3 repeat_sample(const TextureImage& image, vec2 st) {
    if (image.width == 1 && image.height == 1) return vec3(read_pixel(image.rgba.data()));
    const vec2 size{image.width, image.height};
    const auto p = glm::fract(st) * size - .5f;
    const auto f = glm::fract(p);
    const auto x0 = (int(std::floor(p.x)) + image.width) % image.width;
    const auto y0 = (int(std::floor(p.y)) + image.height) % image.height;
    const auto x1 = (x0 + 1) % image.width, y1 = (y0 + 1) % image.height;
    const auto texel = [&](std::size_t x, std::size_t y) {
        return vec3(read_pixel(image.rgba.data() + 4 * (y * image.width + x)));
    };
    return glm::mix(glm::mix(texel(x0, y0), texel(x1, y0), f.x),
                    glm::mix(texel(x0, y1), texel(x1, y1), f.x), f.y);
}

} // namespace

// One UV tile for interchange formats which cannot execute the parent material.
// Keep the full instance in the project and in the Unreal manifest.
TextureSet flatten_coating(const Material& material, const cymcp::Cancellation& cancellation, float strength) {
    if (!material.unpainted_textures) throw Error("TextureRead", "Relink missing coating textures before baking");
    auto result = *material.textures;
    const auto& images = material.textures->images;
    const auto largest = std::ranges::max_element(images, {}, [](const auto& im) { return im->rgba.size(); });
    const auto width = (*largest)->width, height = (*largest)->height;
    std::array<std::shared_ptr<TextureImage>, 4> maps;
    for (std::size_t i = 0; i < maps.size(); ++i) {
        maps[i] = std::make_shared<TextureImage>();
        maps[i]->width = width;
        maps[i]->height = height;
        maps[i]->rgba.resize((*largest)->rgba.size());
        result.images[i] = maps[i];
    }
    const auto& c = *material.coating;
    const auto& [tile, macro, wear, scuffs, dust, runoff, detail_tile, normal_strength,
                 exposed, polish, dust_roughness, variation, glow] = c.values;
    for (std::uint32_t y = 0; y < height; ++y) {
        cancellation.check();
        for (std::uint32_t x = 0; x < width; ++x) {
            const vec2 st{(x + .5f) / width, (y + .5f) / height};
            const vec3 patina = repeat_sample(*images[5], st * tile);
            const vec3 deposit = repeat_sample(*images[6], st * macro);
            const auto threshold = .945f - wear * .69f;
            const auto w = std::max(glm::smoothstep(threshold, threshold + .081f, patina.r), patina.g * scuffs);
            const auto d = glm::smoothstep(.326f, .814f, std::lerp(deposit.r, deposit.g, runoff)) * dust;
            const auto grain = std::lerp(patina.b, deposit.b, .31f);
            const auto paint = material.render_color() * to_linear(repeat_sample(*images[0], st));
            const auto base = glm::mix(glm::mix(paint, c.alloy, w), c.oxide, d) * std::lerp(.62f, 1.38f, grain);
            const auto orm = repeat_sample(*images[2], st);
            const auto metal = std::lerp(std::lerp(material.render_metallic() * orm.b, exposed, w), .021f, d);
            const auto rough = std::lerp(std::lerp(material.render_roughness() * orm.g, polish, w),
                                         dust_roughness, d) + (grain - .5f) * variation;
            auto normal = repeat_sample(*images[1], st) * 2.f - 1.f;
            const auto detail = repeat_sample(*images[7], st * detail_tile) * 2.f - 1.f;
            normal.x += detail.x * normal_strength;
            normal.y += detail.y * normal_strength;
            normal.z *= std::max(.001f, std::lerp(1.f, detail.z, normal_strength));
            const auto emission = (paint * glow + to_linear(repeat_sample(*images[3], st))) / strength;
            const auto pos = (std::size_t(y) * width + x) * 4;
            write_pixel(maps[0]->rgba.data() + pos, {to_srgb(base), 1});
            write_pixel(maps[1]->rgba.data() + pos, {unit_normal(normal) * .5f + .5f, 1});
            write_pixel(maps[2]->rgba.data() + pos, {orm.r * std::lerp(1.f, .78f, d), rough, metal, 1});
            write_pixel(maps[3]->rgba.data() + pos, {to_srgb(emission), 1});
        }
    }
    return result;
}

void compose_paint(Material& material) {
    if (!material.paint || std::ranges::none_of(std::views::iota(std::size_t{0}, slots.size()), [&](auto slot) {
            return material.paint->has(static_cast<PaintChannel>(slot));
        })) {
        material.textures = material.unpainted_textures;
        return;
    }
    const auto side = material.paint->resolution;
    const auto paint_bytes = PaintTarget{side}.bytes();
    auto textures = material.unpainted_textures ? std::make_shared<TextureSet>(*material.unpainted_textures) :
                                                   std::make_shared<TextureSet>(*load_textures(Json::object()));
    const auto tint = to_srgb(material.color);
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto channel = static_cast<PaintChannel>(i);
        std::vector<const PaintLayer*> active;
        for (const auto& layer : material.paint->layers) {
            if (layer.visible && layer.opacity > 0 && layer.pixels && layer.pixels->has(channel))
                active.push_back(&layer);
        }
        if (active.empty()) continue;
        const bool scalar = channel == PaintChannel::roughness || channel == PaintChannel::metallic;
        const int component = channel == PaintChannel::roughness ? 1 : 2;
        const float factor = channel == PaintChannel::roughness ? material.roughness : material.metallic;
        // Preserve the source map's native grid when compositing a painted overlay.
        auto image = std::make_shared<TextureImage>(*textures->images[slots[i]]);
        if (image->width == 1 && image->height == 1) {
            image->width = image->height = side;
            image->rgba.resize(paint_bytes);
            for (std::size_t j = 4; j < paint_bytes; j += 4)
                std::copy_n(image->rgba.data(), 4, image->rgba.data() + j);
        }
        textures->images[slots[i]] = image;
        auto* destination = image->rgba.data();
        for (std::size_t offset = 0; offset < image->rgba.size(); offset += 4) {
            const auto x = (offset / 4 % image->width) * side / image->width;
            const auto y = (offset / 4 / image->width) * side / image->height;
            const auto paint_offset = (y * side + x) * 4;
            const auto base = read_pixel(destination + offset);
            vec3 color = scalar ? vec3(base[component] * factor) : vec3(base);
            if (channel == PaintChannel::color) color *= tint;
            for (const auto* layer : active) {
                auto overlay = read_pixel(layer->pixels->planes[i]->data() + paint_offset);
                if (overlay.a == 0) continue;
                const auto& mask = layer->pixels->planes[static_cast<std::size_t>(PaintChannel::mask)];
                if (mask) {
                    const auto value = read_pixel(mask->data() + paint_offset);
                    overlay.a *= std::lerp(1.f, value.r, value.a);
                }
                overlay.a *= layer->opacity;
                color = glm::mix(color, channel == PaintChannel::normal ? vec3(overlay) :
                    blend_paint(color, scalar ? vec3(overlay.r) : vec3(overlay), layer->blend), overlay.a);
                if (channel == PaintChannel::normal && overlay.a > 0)
                    color = unit_normal(color * 2.f - 1.f) * .5f + .5f;
            }
            if (scalar) destination[offset + component] = encode(color.r);
            else write_pixel(destination + offset, {color, base.a});
        }
    }
    material.textures = std::move(textures);
}

Json export_pbr(const Material& material, const std::filesystem::path& folder, const std::string& prefix,
                       const cymcp::Cancellation& cancellation) {
    if (!material.textures) throw Error("PaintExport", "This material has no textures to export");
    if (!std::filesystem::is_directory(folder)) throw Error("PaintExport", "Choose an existing export folder");
    const auto basename = path_of(prefix);
    if (basename.has_parent_path() || basename.has_root_path() || basename == "." || basename == "..")
        throw Error("PaintExport", "Choose a filename prefix without a directory");
    Json maps = Json::object(), sizes = Json::object();
    const auto tint = to_srgb(material.render_color());
    const float strength = material.coating ? std::max(1.f, material.coating->values.back()) : 1.f;
    const auto baked = material.coating ? flatten_coating(material, cancellation, strength) : *material.textures;
    for (std::size_t layer = 0; layer < suffixes.size(); ++layer) {
        const bool relief = layer == 5;
        if (relief && !baked.files.contains("height")) continue;
        const auto file = folder / path_of(prefix + "_" + suffixes[layer] + ".png");
        auto temporary = file;
        temporary += "." + cymcp::random_token(16) + ".tmp";
        const auto write = [](void* context, void* data, int length) {
            static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), length);
        };
        try {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            const auto& image = *baked.images[relief ? 8 : layer];
            const auto* pixels = image.rgba.data();
            const auto width = static_cast<int>(image.width), height = static_cast<int>(image.height);
            sizes[texture_fields[layer]] = {width, height};
            PaintPixels adjusted;
            if (!material.coating && (layer == 0 || layer == 2)) {
                adjusted = image.rgba;
                for (std::size_t i = 0; i < adjusted.size(); i += 4) {
                    auto color = read_pixel(adjusted.data() + i);
                    if (layer == 0) color = {vec3(color) * tint, color.a};
                    else {
                        color.g *= material.render_roughness();
                        color.b *= material.render_metallic();
                    }
                    write_pixel(adjusted.data() + i, color);
                }
                pixels = adjusted.data();
            }
            const bool encoded = stbi_write_png_to_func(write, &output, width, height, 4, pixels, width * 4) != 0;
            output.close();
            if (!encoded || !output) throw Error("PaintExport", "Could not write a PNG in the destination");
            std::filesystem::rename(temporary, file);
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw;
        }
        maps[texture_fields[layer]] = cymcp::path_utf8(std::filesystem::absolute(file));
    }
    return {{"maps", std::move(maps)}, {"resolution", material.paint ? material.paint->resolution : 0},
            {"texture_sizes", std::move(sizes)}, {"normal_convention", "OpenGL"}, {"emissive_strength", strength}};
}

} // namespace meshshade
