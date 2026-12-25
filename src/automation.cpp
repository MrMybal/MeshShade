// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/automation.hpp"
#include "meshshade/workers.hpp"

#include <cymcp/process.hpp>
#include <stb_image.h>
#include <stb_image_write.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <set>

namespace meshshade {
namespace {
using cymcp::Error;
using cymcp::Json;

struct Profile {
    std::string_view name, summary;
    std::vector<std::string_view> tools; // A trailing star matches a prefix.
};

const std::vector<std::string_view> essentials{
    "scene.inspect", "scene.new", "scene.open", "scene.save", "scene.batch", "history.undo", "history.redo",
    "object.remove", "object.transform", "object.duplicate", "object.visibility",
    "mesh.add", "mesh.measure", "mesh.export", "material.set", "render.image", "render.sheet"};

const std::vector<Profile>& profiles() {
    static const std::vector<Profile> values{
        {"full", "Every tool.", {"*"}},
        {"essential", "Primitives, booleans, transforms, renders and native export.",
            {"mesh.boolean", "mesh.create", "mesh.extrude_profile", "mesh.revolve", "mesh.tube", "mesh.array", "mesh.bevel", "group.*"}},
        {"modeling", "Shapes, topology, modifiers, groups, materials and exchange.",
            {"mesh.array", "mesh.bake", "mesh.bevel", "mesh.boolean", "mesh.cable", "mesh.create", "mesh.create_file", "mesh.extrude_profile",
             "mesh.frame", "mesh.loft", "mesh.read", "mesh.revolve", "mesh.select_faces", "mesh.select_vertices", "mesh.subdivide",
             "mesh.sweep", "mesh.transform_vertices", "mesh.tube", "mesh.unwrap", "mesh.analyze_topology", "mesh.blender_edit",
             "mesh.generate_lods", "modifier.*", "group.*", "material.add", "material.assign", "scene.import_file", "scene.export_file",
             "scene.add_primitives", "scene.check_contacts", "support.*", "light.*"}},
        {"materials", "Materials, baking, painting, decals and UVs.",
            {"material.*", "paint.*", "decal.*", "uv.*", "shaderixel.*", "mesh.unwrap", "mesh.select_faces", "light.*", "scene.export_file"}},
        {"sculpt", "Brushes, masks, organic edits and retopology.",
            {"mesh.sculpt*", "mesh.stroke", "mesh.*mask", "mesh.subdivide", "mesh.organic*", "mesh.region.*", "mesh.zone.*", "mesh.reconstruct_volume",
             "mesh.select_vertices", "retopo.*", "mesh.compare_views"}},
        {"animation", "Armatures, keyframes, morph targets and simulation.",
            {"animation.*", "rig.*", "physics.*", "mesh.morph.*", "mesh.zone.*", "scene.import_file", "scene.export_file"}},
        {"production", "Quality control, LODs, transfers, assemblies and engine export.",
            {"asset.*", "export.*", "quality.*", "unreal.*", "workflow.*", "socket.*", "uv.*", "mesh.generate_lods", "mesh.transfer_attributes",
             "mesh.repair_orientation", "mesh.analyze_topology", "mesh.clearance.validate", "mesh.thickness", "mesh.unwrap", "group.*",
             "scene.assemble", "scene.budget", "scene.check_connections", "scene.check_contacts", "support.*", "material.clean_borders", "scene.import_file", "scene.export*", "material.bake_high_to_low"}},
        {"cad", "Sketches, solids, buildings and geometry graphs.",
            {"cad.*", "architecture.*", "graph.*", "mesh.boolean", "mesh.revolve", "mesh.extrude_profile", "mesh.bake", "group.*"}}};
    return values;
}

bool matches(std::string_view pattern, std::string_view name) {
    const auto star = pattern.find('*');
    if (star == pattern.npos) return pattern == name;
    const auto head = pattern.substr(0, star), tail = pattern.substr(star + 1);
    return name.size() >= head.size() + tail.size() && name.starts_with(head) && name.ends_with(tail);
}

std::string lower(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::string base64(const std::string& data) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const auto byte = [&](std::size_t k) { return k < data.size() ? static_cast<unsigned char>(data[k]) : 0u; };
        const auto word = byte(i) << 16 | byte(i + 1) << 8 | byte(i + 2);
        out += table[word >> 18];
        out += table[word >> 12 & 63];
        out += i + 1 < data.size() ? table[word >> 6 & 63] : '=';
        out += i + 2 < data.size() ? table[word & 63] : '=';
    }
    return out;
}

struct Pixels { int width{}, height{}; std::vector<unsigned char> rgb; };

Pixels read_png(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    const std::string data{std::istreambuf_iterator<char>(input), {}};
    Pixels result;
    int channels = 0;
    const std::unique_ptr<unsigned char, decltype(&stbi_image_free)> image(stbi_load_from_memory(
        reinterpret_cast<const unsigned char*>(data.data()), static_cast<int>(data.size()), &result.width, &result.height,
        &channels, 3), stbi_image_free);
    if (!image) throw Error("ImageRead", "Could not read the rendered image");
    result.rgb.assign(image.get(), image.get() + std::size_t(3) * result.width * result.height);
    return result;
}

Pixels shrink(const Pixels& source, int side) {
    const auto largest = std::max(source.width, source.height);
    if (largest <= side) return source;
    Pixels result;
    result.width = std::max(1, source.width * side / largest);
    result.height = std::max(1, source.height * side / largest);
    result.rgb.resize(std::size_t(3) * result.width * result.height);
    // Area average, one axis at a time, so thin lines stay visible.
    const auto pass = [](const auto& in, int count, int from, int to, int stride, int step, auto& out, int out_stride, int out_step) {
        for (int i = 0; i < to; ++i) {
            const double begin = double(i) * from / to, end = double(i + 1) * from / to;
            for (int line = 0; line < count; ++line) for (int c = 0; c < 3; ++c) {
                double total = 0;
                for (int k = int(begin); k < from && k < end; ++k)
                    total += in[std::size_t(line) * step + std::size_t(k) * stride + c] * (std::min(end, k + 1.) - std::max(begin, double(k)));
                out[std::size_t(line) * out_step + std::size_t(i) * out_stride + c] = static_cast<float>(total / (end - begin));
            }
        }
    };
    std::vector<float> rows(std::size_t(3) * result.width * source.height), columns(result.rgb.size());
    pass(source.rgb, source.height, source.width, result.width, 3, source.width * 3, rows, 3, result.width * 3);
    pass(rows, result.width, source.height, result.height, result.width * 3, 3, columns, result.width * 3, 3);
    std::ranges::transform(columns, result.rgb.begin(), [](float v) { return static_cast<unsigned char>(std::clamp(v + .5f, 0.f, 255.f)); });
    return result;
}

void append(void* context, void* data, int count) {
    static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<std::size_t>(count));
}

// Five by seven capitals for view names.
constexpr std::string_view letters = "ABCEFGHIKLMNOPRST";
constexpr std::array<std::array<unsigned char, 7>, 17> glyphs{{
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30}, {14, 17, 16, 16, 16, 17, 14}, {31, 16, 16, 30, 16, 16, 31},
    {31, 16, 16, 30, 16, 16, 16}, {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17}, {14, 4, 4, 4, 4, 4, 14},
    {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31}, {17, 27, 21, 21, 17, 17, 17}, {17, 25, 21, 19, 17, 17, 17},
    {14, 17, 17, 17, 17, 17, 14}, {30, 17, 17, 30, 16, 16, 16}, {30, 17, 17, 30, 20, 18, 17}, {15, 16, 16, 14, 1, 1, 30},
    {31, 4, 4, 4, 4, 4, 4}}};

void draw_label(Pixels& image, int left, int top, std::string_view text, int scale) {
    const auto plot = [&](int x, int y, unsigned char value) {
        if (x < 0 || y < 0 || x >= image.width || y >= image.height) return;
        std::fill_n(image.rgb.begin() + (std::ptrdiff_t(y) * image.width + x) * 3, 3, value);
    };
    const int width = static_cast<int>(text.size()) * 6 * scale + scale, height = 9 * scale;
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) plot(left + x, top + y, 18);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto index = letters.find(static_cast<char>(std::toupper(static_cast<unsigned char>(text[i]))));
        if (index == letters.npos) continue;
        for (int row = 0; row < 7; ++row) for (int column = 0; column < 5; ++column)
            if (glyphs[index][row] >> (4 - column) & 1)
                for (int y = 0; y < scale; ++y) for (int x = 0; x < scale; ++x)
                    plot(left + scale + (static_cast<int>(i) * 6 + column) * scale + x, top + (row + 1) * scale + y, 235);
    }
}
} // namespace

std::span<const std::string_view> tool_profile_names() {
    static const auto names = [] {
        std::vector<std::string_view> result;
        for (const auto& profile : profiles()) result.push_back(profile.name);
        return result;
    }();
    return names;
}

std::unique_ptr<cymcp::Registry> make_tool_profile(const cymcp::Registry& source, std::string_view name) {
    const auto profile = std::ranges::find(profiles(), name, &Profile::name);
    if (profile == profiles().end()) {
        std::string known;
        for (const auto value : tool_profile_names()) known += (known.empty() ? "" : ", ") + std::string(value);
        throw Error("ToolProfile", "Unknown tool profile. Choose " + known);
    }
    // Permissions are decided by the source, with the caller context forwarded below.
    auto result = std::make_unique<cymcp::Registry>(cymcp::Policy::allow_all());
    // The source registry validates arguments, results and permissions. Do not repeat it on large meshes.
    const auto unchecked = std::make_shared<cymcp::SchemaValidation>(cymcp::SchemaValidation{
        [](const Json&) {}, [](const Json&, const Json&) {}});
    const auto catalogue = source.catalogue();
    for (const auto& tool : *catalogue) {
        const auto tool_name = tool.at("name").get<std::string>();
        const auto listed = [&](const auto& patterns) {
            return std::ranges::any_of(patterns, [&](auto pattern) { return matches(pattern, tool_name); });
        };
        if (!listed(profile->tools) && !listed(essentials)) continue;
        cymcp::Operation operation;
        operation.name = tool_name;
        operation.description = tool.value("description", "");
        operation.input_schema = tool.at("inputSchema");
        if (tool.contains("outputSchema")) operation.output_schema = tool.at("outputSchema");
        operation.read_only = tool.contains("annotations") && tool.at("annotations").value("readOnlyHint", false);
        operation.schema_validation = unchecked;
        operation.handler = [&source, tool_name](const Json& arguments, const cymcp::CallContext& context) {
            return source.invoke(tool_name, arguments, context);
        };
        result->add(std::move(operation));
    }
    if (name == "full") return result;
    const Json text{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};
    result->add({"tools.find", "Search the complete MeshShade catalogue, including tools outside this profile. "
        "Returns names, descriptions and argument schemas for tools.invoke.",
        {{"type", "object"}, {"properties", {{"query", {{"type", "string"}, {"maxLength", 256},
            {"description", "Words from a name or description, or an exact tool name."}}},
            {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 50}}}}}, {"required", {"query"}}, {"additionalProperties", false}},
        {{"type", "object"}}, true, [&source](const Json& arguments, const cymcp::CallContext&) {
            std::vector<std::string> words;
            std::string word;
            for (const auto c : lower(arguments.at("query").get<std::string>()) + " ") {
                if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.') word += c;
                else if (!word.empty()) words.push_back(std::exchange(word, {}));
            }
            const auto tools = source.catalogue();
            std::vector<std::pair<int, const Json*>> ranked;
            for (const auto& tool : *tools) {
                const auto tool_name = lower(tool.at("name").get<std::string>()), help = lower(tool.value("description", ""));
                int score = 0;
                for (const auto& w : words) score += tool_name == w ? 100 : tool_name.find(w) != std::string::npos ? 10 : help.find(w) != std::string::npos ? 3 : 0;
                if (score) ranked.emplace_back(-score, &tool);
            }
            std::ranges::stable_sort(ranked, {}, &std::pair<int, const Json*>::first);
            auto found = Json::array();
            for (std::size_t i = 0; i < ranked.size() && i < arguments.value("limit", std::size_t{8}); ++i)
                found.push_back({{"tool", ranked[i].second->at("name")}, {"description", ranked[i].second->value("description", "")},
                                 {"arguments", ranked[i].second->at("inputSchema")}});
            return Json{{"matches", ranked.size()}, {"tools", std::move(found)}};
        }, {}});
    result->add({"tools.invoke", "Run any MeshShade tool by name, including those outside this profile.",
        {{"type", "object"}, {"properties", {{"tool", text}, {"arguments", {{"type", "object"}}}}},
         {"required", {"tool"}}, {"additionalProperties", false}}, {{"type", "object"}}, false,
        [&source](const Json& arguments, const cymcp::CallContext& context) {
            return source.invoke(arguments.at("tool").get<std::string>(), arguments.value("arguments", Json::object()), context);
        }, {}});
    return result;
}

Json present_images(Json response) {
    if (!response.is_object() || !response.contains("result") || !response.at("result").is_object()) return response;
    auto& result = response.at("result");
    if (!result.contains("structuredContent") || !result.contains("content") || !result.at("content").is_array()) return response;
    auto& structured = result.at("structuredContent");
    std::vector<Json> blocks;
    const auto extract = [&](Json& value) {
        if (!value.is_object() || !value.contains("image")) return;
        auto& image = value.at("image");
        if (!image.is_object() || !image.contains("data") || !image.contains("mime")) return;
        blocks.push_back({{"type", "image"}, {"data", std::move(image.at("data"))}, {"mimeType", image.at("mime")}});
        image.erase("data");
    };
    extract(structured);
    if (structured.is_object() && structured.contains("results") && structured.at("results").is_array())
        for (auto& step : structured.at("results")) extract(step);
    if (blocks.empty()) return response;
    result["content"] = Json::array({{{"type", "text"}, {"text", structured.dump()}}});
    for (auto& block : blocks) result["content"].push_back(std::move(block));
    return response;
}

ImageMessageStream::Buffer::int_type ImageMessageStream::Buffer::overflow(int_type value) {
    if (traits_type::eq_int_type(value, traits_type::eof())) return traits_type::not_eof(value);
    const auto c = traits_type::to_char_type(value);
    xsputn(&c, 1);
    return value;
}

std::streamsize ImageMessageStream::Buffer::xsputn(const char* data, std::streamsize count) {
    std::string_view rest(data, static_cast<std::size_t>(count));
    while (!rest.empty()) {
        const auto stop = rest.find('\n');
        line_.append(rest.substr(0, stop));
        if (stop == rest.npos) break;
        forward();
        rest.remove_prefix(stop + 1);
    }
    return count;
}

int ImageMessageStream::Buffer::sync() {
    out_.flush();
    return out_ ? 0 : -1;
}

void ImageMessageStream::Buffer::forward() {
    // Objects are serialized with sorted keys. This test avoids parsing every other message twice.
    if (line_.find("\"image\":{\"data\":\"") != line_.npos) line_ = present_images(cymcp::parse_json(line_, SIZE_MAX)).dump();
    out_.write(line_.data(), static_cast<std::streamsize>(line_.size())).put('\n');
    line_.clear();
}

Json inline_image(const std::filesystem::path& png, int max_side) {
    const auto image = shrink(read_png(png), max_side);
    std::string lossless, compact;
    const char* mime = "image/png";
    if (!stbi_write_png_to_func(append, &lossless, image.width, image.height, 3, image.rgb.data(), image.width * 3))
        throw Error("ImageWrite", "Could not encode the image");
    if (lossless.size() > 400'000 && stbi_write_jpg_to_func(append, &compact, image.width, image.height, 3, image.rgb.data(), 90) &&
        compact.size() < lossless.size() / 2) {
        lossless = std::move(compact);
        mime = "image/jpeg";
    }
    return {{"mime", mime}, {"data", base64(lossless)}, {"width", image.width}, {"height", image.height}};
}

void write_sheet(const std::filesystem::path& path, std::span<const SheetCell> cells, int columns) {
    if (cells.empty() || columns < 1) throw Error("ImageWrite", "The sheet has no view");
    Pixels sheet;
    int width = 0, height = 0;
    constexpr int gap = 2;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto image = read_png(cells[i].image);
        if (!i) {
            width = image.width;
            height = image.height;
            const auto rows = (static_cast<int>(cells.size()) + columns - 1) / columns;
            sheet.width = columns * (width + gap) - gap;
            sheet.height = rows * (height + gap) - gap;
            sheet.rgb.resize(std::size_t(3) * sheet.width * sheet.height, 40);
        } else if (image.width != width || image.height != height) throw Error("ImageWrite", "Views must share one size");
        const int left = static_cast<int>(i) % columns * (width + gap), top = static_cast<int>(i) / columns * (height + gap);
        for (int row = 0; row < height; ++row)
            std::copy_n(image.rgb.begin() + std::ptrdiff_t(row) * width * 3, width * 3,
                        sheet.rgb.begin() + (std::ptrdiff_t(top + row) * sheet.width + left) * 3);
        draw_label(sheet, left + 6, top + 6, cells[i].label, std::max(1, height / 256));
    }
    std::string data;
    if (!stbi_write_png_to_func(append, &data, sheet.width, sheet.height, 3, sheet.rgb.data(), sheet.width * 3))
        throw Error("ImageWrite", "Could not encode the image");
    write_bytes(path, data, SIZE_MAX);
}

} // namespace meshshade
