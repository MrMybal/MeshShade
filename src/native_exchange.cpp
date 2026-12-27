// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/exchange.hpp"
#include "meshshade/workers.hpp"

#include <cymcp/process.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <cstring>
#include <fstream>
#include <map>
#include <set>

namespace meshshade {
namespace {
using cymcp::Error;
using cymcp::Json;
using glm::vec3;
constexpr std::size_t export_limit = 4ull << 30;

vec3 y_up(vec3 v) { return {v.x, v.z, -v.y}; }

std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw Error("TextureRead", "Missing or unreadable texture: " + cymcp::path_utf8(path));
    return {std::istreambuf_iterator<char>(input), {}};
}

const char* image_type(std::string_view data) {
    if (data.starts_with("\x89PNG\r\n\x1a\n")) return "image/png";
    if (data.starts_with("\xff\xd8\xff")) return "image/jpeg";
    return nullptr;
}

struct Surface {
    Json material;                                      // glTF material without texture references.
    std::map<std::string, std::filesystem::path> maps;  // base_color, normal, orm, occlusion, emissive.
    Json bindings = Json::object();
    std::filesystem::path height;                       // With its parallax settings in relief.
    Json relief;
    vec3 color{1};
    float roughness = 1, metallic = 0;
};

class Materials {
    cymcp::PrivateFile folder_{"native-export", ""};
    const cymcp::Cancellation& cancellation_;
    std::map<std::string, std::filesystem::path> normals_;
    int index_ = 0;

public:
    std::set<std::string> warnings, reliefs;
    explicit Materials(const cymcp::Cancellation& cancellation) : cancellation_(cancellation) {}

    Surface read(const Object& object, std::size_t slot) {
        cancellation_.check();
        const auto& mat = object.material_at(slot);
        const auto label = object.name + " / slot " + std::to_string(slot);
        const auto folder = folder_.path().parent_path();
        Surface out;
        const Json meta = mat.gltf ? *mat.gltf : Json::object();
        for (const auto* key : {"alphaMode", "alphaCutoff", "doubleSided", "emissiveFactor", "extensions", "extras"})
            if (meta.contains(key)) out.material[key] = meta.at(key);
        out.material["name"] = mat.name.empty() ? object.name + "_" + std::to_string(slot) : mat.name;
        out.color = mat.color;
        out.roughness = mat.roughness;
        out.metallic = mat.metallic;
        if (mat.texture_files && !mat.unpainted_textures) throw Error("TextureRead", "Missing or unreadable texture on " + label);
        Json files = Json::object();
        bool baked = false;
        if (mat.textures && (mat.coating || (mat.paint && !mat.paint->empty_pixels()))) {
            const auto result = export_pbr(mat, folder, "Material_" + std::to_string(index_++), cancellation_);
            files = result.at("maps");
            baked = true;
            out.color = vec3(1);
            out.roughness = out.metallic = 1;
            const float strength = result.at("emissive_strength");
            if (strength != 1)
                out.material["extensions"]["KHR_materials_emissive_strength"] = {{"emissiveStrength", strength}};
        } else if (mat.textures) {
            files = mat.textures->files;
            if (mat.textures->directx_normal && files.contains("normal")) {
                auto& converted = normals_[files.at("normal").get<std::string>()];
                if (converted.empty()) {
                    converted = folder / ("NormalGL_" + std::to_string(index_++) + ".png");
                    write_normal_gl(*mat.textures, converted);
                }
                files["normal"] = cymcp::path_utf8(converted);
            }
        }
        for (const auto* key : {"base_color", "normal", "orm", "occlusion", "emissive"})
            if (files.contains(key) && files.at(key).is_string()) out.maps[key] = path_of(files.at(key));
        if (files.contains("height") && files.at("height").is_string()) {
            out.height = path_of(files.at("height"));
            out.relief = {{"depth", mat.parallax.depth}, {"min_steps", mat.parallax.min_steps}, {"max_steps", mat.parallax.max_steps}};
        }
        if (mat.parallax.depth > 0) reliefs.insert(out.material.at("name"));
        if (out.maps.contains("orm") && !out.maps.contains("occlusion") && !files.value("mr_only", false))
            out.maps["occlusion"] = out.maps["orm"];
        if (out.maps.contains("emissive") && (baked || !out.material.contains("emissiveFactor")))
            out.material["emissiveFactor"] = {1, 1, 1};
        if (!baked && meta.contains("bindings")) out.bindings = meta.at("bindings");
        float alpha = meta.value("alpha", 1.f);
        if (object.decal) {
            alpha *= object.decal->opacity;
            out.material["alphaMode"] = "BLEND";
            out.material["doubleSided"] = true;
        }
        out.material["pbrMetallicRoughness"] = {{"baseColorFactor", {out.color.r, out.color.g, out.color.b, alpha}},
            {"roughnessFactor", out.roughness}, {"metallicFactor", out.metallic}};
        if (mat.shaderixel && !mat.textures) warnings.insert(label + ": procedural Shaderixel layers export as their base color only");
        return out;
    }
};

struct Part { const Object* object; vec3 position; std::string name; };

// Tangents of a glTF primitive, averaged over the triangles around each vertex. A vertex without a usable
// layout gets any direction in its plane.
std::vector<glm::vec4> tangent_frame(const std::vector<vec3>& positions, const std::vector<vec3>& normals,
                                     const std::vector<glm::vec2>& uv, const std::vector<std::uint32_t>& indices) {
    std::vector<glm::dvec3> along(positions.size(), glm::dvec3(0)), across(positions.size(), glm::dvec3(0));
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        const auto a = indices[i], b = indices[i + 1], c = indices[i + 2];
        const glm::dvec3 u = positions[b] - positions[a], v = positions[c] - positions[a];
        const glm::dvec2 s = uv[b] - uv[a], t = uv[c] - uv[a];
        const double area = s.x * t.y - s.y * t.x;
        if (std::abs(area) < 1e-14) continue;
        for (const auto k : {a, b, c}) {
            along[k] += (u * t.y - v * s.y) / area;
            across[k] += (v * s.x - u * t.x) / area;
        }
    }
    std::vector<glm::vec4> result(positions.size());
    for (std::size_t i = 0; i < result.size(); ++i) {
        const glm::dvec3 n = normals[i];
        auto tangent = along[i] - n * glm::dot(n, along[i]);
        if (!(glm::dot(tangent, tangent) > 1e-20)) tangent = glm::cross(n, std::abs(n.x) < .9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0));
        tangent = glm::normalize(tangent);
        result[i] = glm::vec4(tangent, glm::dot(glm::cross(n, tangent), across[i]) < 0 ? -1.f : 1.f);
    }
    return result;
}

void write_glb(const std::filesystem::path& path, const std::vector<Part>& parts, Materials& materials, bool tangents,
               const cymcp::Cancellation& cancellation, Json& report) {
    Json doc{{"asset", {{"version", "2.0"}, {"generator", "MeshShade"}}}, {"scene", 0},
             {"accessors", Json::array()}, {"bufferViews", Json::array()}, {"meshes", Json::array()},
             {"materials", Json::array()}, {"nodes", Json::array()}};
    std::string binary;
    const auto align = [&] { binary.resize((binary.size() + 3) & ~std::size_t(3)); };
    const auto view = [&](const void* data, std::size_t size, int target) {
        align();
        if (binary.size() + size > export_limit - (64ull << 20)) throw Error("WriteError", "GLB exceeds 4 GiB");
        Json entry{{"buffer", 0}, {"byteOffset", binary.size()}, {"byteLength", size}};
        if (target) entry["target"] = target;
        binary.append(static_cast<const char*>(data), size);
        doc["bufferViews"].push_back(std::move(entry));
        return doc["bufferViews"].size() - 1;
    };
    const auto accessor = [&](const auto& values, const char* type, int component, int target) {
        doc["accessors"].push_back({{"bufferView", view(values.data(), values.size() * sizeof(values[0]), target)},
                                    {"componentType", component}, {"count", values.size()}, {"type", type}});
        return doc["accessors"].size() - 1;
    };
    std::map<std::string, std::size_t> images, files, textures, surfaces, samplers;
    std::set<std::string> extensions;
    const auto texture = [&](const std::filesystem::path& file, const Json& sampler) {
        const auto key = cymcp::path_utf8(file);
        if (!files.contains(key)) {
            const auto data = read_file(file);
            const auto* type = image_type(data);
            if (!type) throw Error("TextureRead", "glTF needs a PNG or JPEG texture: " + key);
            const auto digest = cymcp::sha256(data);
            if (!images.contains(digest)) {
                images[digest] = doc["images"].is_array() ? doc["images"].size() : 0;
                doc["images"].push_back({{"bufferView", view(data.data(), data.size(), 0)}, {"mimeType", type}});
            }
            files[key] = images[digest];
        }
        Json item{{"source", files[key]}};
        if (!sampler.is_null()) {
            const auto [entry, added] = samplers.try_emplace(sampler.dump(), samplers.size());
            if (added) doc["samplers"].push_back(sampler);
            item["sampler"] = entry->second;
        }
        const auto [entry, added] = textures.try_emplace(item.dump(), textures.size());
        if (added) doc["textures"].push_back(item);
        return entry->second;
    };
    const auto material = [&](const Object& object, std::size_t slot) {
        auto surface = materials.read(object, slot);
        auto& value = surface.material;
        static constexpr std::pair<const char*, const char*> fields[] = {
            {"base_color", "baseColorTexture"}, {"orm", "metallicRoughnessTexture"}, {"normal", "normalTexture"},
            {"occlusion", "occlusionTexture"}, {"emissive", "emissiveTexture"}};
        for (const auto& [channel, field] : fields) {
            const auto map = surface.maps.find(channel);
            if (map == surface.maps.end()) continue;
            Json info = surface.bindings.value(channel, Json::object()), sampler;
            if (info.contains("sampler")) { sampler = info.at("sampler"); info.erase("sampler"); }
            info["index"] = texture(map->second, sampler);
            if (info.contains("extensions")) for (const auto& [name, unused] : info.at("extensions").items()) extensions.insert(name);
            const bool pbr = std::string_view(channel) == "base_color" || std::string_view(channel) == "orm";
            (pbr ? value["pbrMetallicRoughness"] : value)[field] = std::move(info);
        }
        // glTF has no parallax. The height map and its settings travel in extras.
        if (!surface.height.empty() && (!value.contains("extras") || value.at("extras").is_object())) {
            surface.relief["texture"] = texture(surface.height, nullptr);
            value["extras"]["MeshShade"]["relief"] = surface.relief;
        }
        if (value.contains("extensions")) for (const auto& [name, unused] : value.at("extensions").items()) extensions.insert(name);
        const auto [entry, added] = surfaces.try_emplace(value.dump(), surfaces.size());
        if (added) doc["materials"].push_back(value);
        return entry->second;
    };
    struct Geometry { std::vector<Json> primitives; std::vector<std::size_t> slots; };
    std::map<const Mesh*, Geometry> geometry;
    const auto prepare = [&](const Mesh& mesh) -> const Geometry& {
        auto [entry, added] = geometry.try_emplace(&mesh);
        if (!added) return entry->second;
        std::map<std::uint32_t, std::vector<std::uint32_t>> by_slot;
        std::size_t cursor = 0;
        for (std::size_t face = 0; face < mesh.face_count(); ++face) {
            const auto width = mesh.face_width(face);
            auto& list = by_slot[mesh.slot(face)];
            list.insert(list.end(), mesh.indices.begin() + cursor, mesh.indices.begin() + cursor + width);
            cursor += width;
        }
        const bool uv = mesh.uv_present || std::ranges::any_of(mesh.vertices, [](const Vertex& v) { return v.uv != glm::vec2(0); });
        std::vector<std::uint32_t> remap(mesh.vertices.size());
        for (auto& [slot, indices] : by_slot) {
            cancellation.check();
            std::ranges::fill(remap, UINT32_MAX);
            std::vector<vec3> positions, normals;
            std::vector<glm::vec2> uv0;
            constexpr auto layers = Mesh::extra_uvs();
            std::array<std::vector<glm::vec2>, layers.size()> extra;
            std::vector<glm::vec4> colors;
            for (auto& index : indices) {
                auto& target = remap[index];
                if (target == UINT32_MAX) {
                    target = static_cast<std::uint32_t>(positions.size());
                    const auto& v = mesh.vertices[index];
                    positions.push_back(y_up(v.position));
                    const auto length = glm::length(v.normal);
                    normals.push_back(length > 0 ? y_up(v.normal / length) : vec3(0, 1, 0));
                    if (uv) uv0.emplace_back(v.uv.x, 1 - v.uv.y);
                    for (std::size_t k = 0; k < layers.size(); ++k)
                        if (const auto& layer = mesh.*layers[k]; !layer.empty()) extra[k].emplace_back(layer[index].x, 1 - layer[index].y);
                    if (!mesh.colors.empty()) colors.push_back(mesh.colors[index]);
                }
                index = target;
            }
            Json attributes{{"POSITION", accessor(positions, "VEC3", 5126, 34962)}};
            auto low = positions.front(), high = low;
            for (const auto& p : positions) { low = glm::min(low, p); high = glm::max(high, p); }
            doc["accessors"].back()["min"] = {low.x, low.y, low.z};
            doc["accessors"].back()["max"] = {high.x, high.y, high.z};
            attributes["NORMAL"] = accessor(normals, "VEC3", 5126, 34962);
            if (uv) attributes["TEXCOORD_0"] = accessor(uv0, "VEC2", 5126, 34962);
            for (std::size_t k = 0; k < extra.size(); ++k)
                if (!extra[k].empty()) attributes["TEXCOORD_" + std::to_string(k + 1)] = accessor(extra[k], "VEC2", 5126, 34962);
            if (!colors.empty()) attributes["COLOR_0"] = accessor(colors, "VEC4", 5126, 34962);
            if (tangents && uv) attributes["TANGENT"] = accessor(tangent_frame(positions, normals, uv0, indices), "VEC4", 5126, 34962);
            std::size_t faces;
            if (positions.size() < 65535) {
                const std::vector<std::uint16_t> small(indices.begin(), indices.end());
                faces = accessor(small, "SCALAR", 5123, 34963);
            } else faces = accessor(indices, "SCALAR", 5125, 34963);
            entry->second.primitives.push_back({{"attributes", std::move(attributes)}, {"indices", faces}});
            entry->second.slots.push_back(slot);
        }
        return entry->second;
    };
    std::map<std::string, std::size_t> meshes;
    std::map<std::string, std::size_t> groups;
    Json roots = Json::array();
    const auto parent = [&](const std::string& name) -> Json* {
        if (name.empty()) return &roots;
        std::size_t node = 0;
        std::string full;
        std::size_t start = 0;
        while (start <= name.size()) {
            const auto end = std::min(name.find('/', start), name.size());
            const auto label = name.substr(start, end - start);
            const auto previous = full;
            full += (full.empty() ? "" : "/") + label;
            if (!groups.contains(full)) {
                const auto index = doc["nodes"].size();
                doc["nodes"].push_back({{"name", label}, {"children", Json::array()}});
                (previous.empty() ? roots : doc["nodes"][groups[previous]]["children"]).push_back(index);
                groups[full] = index;
            }
            node = groups[full];
            start = end + 1;
        }
        return &doc["nodes"][node]["children"];
    };
    std::size_t triangles = 0;
    for (const auto& part : parts) {
        const auto& object = *part.object;
        const auto& mesh = *modified_mesh(object);
        const auto& shape = prepare(mesh);
        auto primitives = Json::array();
        for (std::size_t i = 0; i < shape.primitives.size(); ++i) {
            auto primitive = shape.primitives[i];
            primitive["material"] = material(object, shape.slots[i]);
            primitives.push_back(std::move(primitive));
        }
        const auto [entry, added] = meshes.try_emplace(primitives.dump(), doc["meshes"].size());
        if (added) doc["meshes"].push_back({{"name", object.name}, {"primitives", std::move(primitives)}});
        Json node{{"name", part.name}, {"mesh", entry->second}};
        const auto position = y_up(part.position);
        if (position != vec3(0)) node["translation"] = {position.x, position.y, position.z};
        const auto q = object_orientation(object.rotation);
        if (object.rotation != vec3(0)) node["rotation"] = {q.x, q.z, -q.y, q.w};
        if (object.scale != vec3(1)) node["scale"] = {object.scale.x, object.scale.z, object.scale.y};
        auto* children = parent(object.group);
        children->push_back(doc["nodes"].size());
        doc["nodes"].push_back(std::move(node));
        triangles += mesh.indices.size() / 3;
    }
    doc["scenes"] = Json::array({{{"nodes", std::move(roots)}}});
    if (!extensions.empty()) doc["extensionsUsed"] = extensions;
    align();
    doc["buffers"] = Json::array({{{"byteLength", binary.size()}}});
    auto header = doc.dump();
    header.resize((header.size() + 3) & ~std::size_t(3), ' ');
    const std::size_t total = 28 + header.size() + binary.size();
    if (total >= export_limit) throw Error("WriteError", "GLB exceeds 4 GiB");
    std::string output;
    output.reserve(total);
    const auto word = [&](std::uint32_t value) { output.append(reinterpret_cast<const char*>(&value), 4); };
    output += "glTF";
    word(2);
    word(static_cast<std::uint32_t>(total));
    word(static_cast<std::uint32_t>(header.size()));
    output += "JSON";
    output += header;
    word(static_cast<std::uint32_t>(binary.size()));
    output.append("BIN\0", 4);
    output += binary;
    write_bytes(path, output, export_limit);
    report["meshes"] = meshes.size();
    report["materials"] = surfaces.size();
    report["images"] = images.size();
    report["triangles"] = triangles;
}

// The shortest text that reads back as the same value.
template<class Number>
void append_number(std::string& target, Number value) {
    std::array<char, 32> text;
    target.append(text.data(), std::to_chars(text.data(), text.data() + text.size(), value + Number(0)).ptr);
}

void write_obj(const std::filesystem::path& path, const std::vector<Part>& parts, Materials& materials, bool upright,
               const cymcp::Cancellation& cancellation, Json& report) {
    const auto stem = cymcp::path_utf8(path.stem());
    std::string library = "# MeshShade\n", output;
    const auto line = [](std::string& target, const char* tag, std::initializer_list<float> values) {
        target += tag;
        for (const auto value : values) {
            target += ' ';
            append_number(target, value);
        }
        target += '\n';
    };
    std::map<std::string, std::string> written;
    std::map<std::string, std::string> copies;
    std::vector<std::pair<std::filesystem::path, std::string>> images;
    std::set<std::string> names;
    auto companion = path;
    companion.replace_extension(".mtl");
    // The library lists the images it came with. An export may replace those, never another file.
    const std::string mark = "# image ";
    std::set<std::string> owned;
    if (std::ifstream previous(companion, std::ios::binary); previous)
        for (std::string text; std::getline(previous, text);) if (text.starts_with(mark)) owned.insert(text.substr(mark.size()));
    std::size_t suffix = 0;
    const auto copy = [&](const std::filesystem::path& source) {
        const auto key = cymcp::path_utf8(source);
        auto& name = copies[key];
        if (!name.empty()) return name;
        const auto extension = cymcp::path_utf8(source.extension());
        auto data = read_file(source);
        for (;;) {
            name = stem + "_" + std::to_string(++suffix) + extension;
            std::ranges::replace(name, ' ', '_');
            const auto file = path.parent_path() / path_of(name);
            std::error_code error;
            const bool taken = std::filesystem::exists(file, error), ours = !taken || owned.contains(name);
            if (!ours && (std::filesystem::file_size(file, error) != data.size() || read_file(file) != data)) continue;
            if (!ours) return name;
            library += mark + name + "\n";
            images.emplace_back(file, std::move(data));
            return name;
        }
    };
    const auto material = [&](const Object& object, std::size_t slot) {
        const auto surface = materials.read(object, slot);
        std::string body;
        const auto color = surface.color;
        // Kd is display-referred in common importers. Keep the scalar PBR extension for the rest.
        line(body, "Kd", {color.r, color.g, color.b});
        line(body, "Pr", {surface.roughness});
        line(body, "Pm", {surface.metallic});
        line(body, "Ns", {std::pow(1 - surface.roughness, 2.f) * 1000});
        body += "illum 2\n";
        if (surface.maps.contains("base_color")) body += "map_Kd " + copy(surface.maps.at("base_color")) + "\n";
        if (surface.maps.contains("normal")) body += "norm " + copy(surface.maps.at("normal")) + "\n";
        if (surface.maps.contains("emissive")) body += "map_Ke " + copy(surface.maps.at("emissive")) + "\n";
        if (surface.maps.contains("orm")) {
            body += "# ORM " + copy(surface.maps.at("orm")) + "\n";
            materials.warnings.insert("OBJ has no packed roughness and metallic map. The ORM image is copied beside the file");
        }
        auto label = surface.material.at("name").get<std::string>();
        for (auto& c : label) if (std::isspace(static_cast<unsigned char>(c))) c = '_';
        const auto key = label + '\n' + body;
        if (const auto found = written.find(key); found != written.end()) return found->second;
        auto unique = label;
        for (int i = 2; !names.insert(unique).second; ++i) unique = label + "_" + std::to_string(i);
        library += "\nnewmtl " + unique + "\n" + body;
        return written[key] = unique;
    };
    output = "# MeshShade, metres\nmtllib " + stem + ".mtl\n";
    std::size_t base = 1, triangles = 0;
    for (const auto& part : parts) {
        cancellation.check();
        const auto& mesh = *effective_mesh(*part.object);
        auto label = part.name;
        std::ranges::replace(label, '\n', ' ');
        output += "o " + label + "\n";
        const auto put = [&](vec3 v) { return upright ? y_up(v) : v; };
        for (const auto& v : mesh.vertices) { const auto p = put(v.position + part.position); line(output, "v", {p.x, p.y, p.z}); }
        for (const auto& v : mesh.vertices) line(output, "vt", {v.uv.x, v.uv.y});
        for (const auto& v : mesh.vertices) { const auto n = put(v.normal); line(output, "vn", {n.x, n.y, n.z}); }
        std::map<std::uint32_t, std::vector<MeshFace>> by_slot;
        for (const auto& face : mesh_faces(mesh)) by_slot[face.material].push_back(face);
        for (const auto& [slot, faces] : by_slot) {
            output += "usemtl " + material(*part.object, slot) + "\n";
            for (const auto& face : faces) {
                output += 'f';
                for (int k = 0; k < face.size; ++k) {
                    const auto id = base + face.vertices[k];
                    output += ' ';
                    append_number(output, id);
                    output += '/';
                    append_number(output, id);
                    output += '/';
                    append_number(output, id);
                }
                output += '\n';
            }
        }
        base += mesh.vertices.size();
        triangles += mesh.indices.size() / 3;
    }
    for (const auto& [file, data] : images) write_bytes(file, data, export_limit);
    write_bytes(companion, library, export_limit);
    write_bytes(path, output, export_limit);
    report["materials"] = written.size();
    report["images"] = copies.size();
    report["triangles"] = triangles;
}

void write_stl(const std::filesystem::path& path, const std::vector<Part>& parts, bool upright,
               const cymcp::Cancellation& cancellation, Json& report) {
    std::string output(80, '\0');
    std::memcpy(output.data(), "MeshShade binary STL, metres", 28);
    std::uint32_t count = 0;
    output.append(4, '\0');
    const auto put = [&](vec3 v) {
        if (upright) v = y_up(v);
        output.append(reinterpret_cast<const char*>(&v.x), 12);
    };
    for (const auto& part : parts) {
        cancellation.check();
        const auto& mesh = *effective_mesh(*part.object);
        for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
            std::array<vec3, 3> p;
            for (int k = 0; k < 3; ++k) p[k] = mesh.vertices[mesh.indices[i + k]].position + part.position;
            const auto normal = glm::cross(p[1] - p[0], p[2] - p[0]);
            const auto length = glm::length(normal);
            put(length > 0 ? normal / length : vec3(0));
            for (const auto v : p) put(v);
            output.append(2, '\0');
            if (++count == UINT32_MAX) throw Error("WriteError", "Too many triangles for STL");
        }
    }
    std::memcpy(output.data() + 80, &count, 4);
    write_bytes(path, output, 300ull << 30);
    report["triangles"] = count;
}

void write_ply(const std::filesystem::path& path, const std::vector<Part>& parts, bool upright,
               const cymcp::Cancellation& cancellation, Json& report) {
    std::size_t vertices = 0, faces = 0, triangles = 0;
    bool colors = false;
    for (const auto& part : parts) {
        const auto& mesh = *effective_mesh(*part.object);
        vertices += mesh.vertices.size();
        faces += mesh.face_count();
        triangles += mesh.indices.size() / 3;
        colors |= !mesh.colors.empty();
    }
    if (vertices > UINT32_MAX) throw Error("WriteError", "Too many vertices for PLY");
    std::string output = "ply\nformat binary_little_endian 1.0\ncomment MeshShade, metres\nelement vertex " + std::to_string(vertices);
    for (const auto* name : {"x", "y", "z", "nx", "ny", "nz", "s", "t"}) output += std::string("\nproperty float ") + name;
    if (colors) for (const auto* name : {"red", "green", "blue", "alpha"}) output += std::string("\nproperty uchar ") + name;
    output += "\nelement face " + std::to_string(faces) + "\nproperty list uchar uint vertex_indices\nend_header\n";
    for (const auto& part : parts) {
        cancellation.check();
        const auto& mesh = *effective_mesh(*part.object);
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            const auto& v = mesh.vertices[i];
            const auto p = upright ? y_up(v.position + part.position) : v.position + part.position;
            const auto n = upright ? y_up(v.normal) : v.normal;
            const float values[]{p.x, p.y, p.z, n.x, n.y, n.z, v.uv.x, v.uv.y};
            output.append(reinterpret_cast<const char*>(values), sizeof values);
            if (colors) for (int c = 0; c < 4; ++c)
                output += static_cast<char>(std::lround(std::clamp(mesh.colors.empty() ? 1.f : mesh.colors[i][c], 0.f, 1.f) * 255));
        }
    }
    std::uint32_t base = 0;
    for (const auto& part : parts) {
        const auto& mesh = *effective_mesh(*part.object);
        for (const auto& face : mesh_faces(mesh)) {
            output += static_cast<char>(face.size);
            for (int k = 0; k < face.size; ++k) {
                const std::uint32_t index = base + face.vertices[k];
                output.append(reinterpret_cast<const char*>(&index), 4);
            }
        }
        base += static_cast<std::uint32_t>(mesh.vertices.size());
    }
    write_bytes(path, output, 300ull << 30);
    report["triangles"] = triangles;
}
} // namespace

Json export_native(const Scene& scene, const std::filesystem::path& path, const NativeExport& options,
                   const cymcp::Cancellation& cancellation) {
    static_assert(std::endian::native == std::endian::little);
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension != ".glb" && extension != ".obj" && extension != ".stl" && extension != ".ply")
        throw Error("ExportFormat", "Choose a .glb, .obj, .stl or .ply file. Use scene.export_file for FBX and BLEND");
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
    Materials materials(cancellation);
    std::vector<Part> parts;
    std::size_t objects = 0;
    for (const auto& object : scene.objects) {
        const bool listed = std::ranges::find(options.ids, object.id) != options.ids.end();
        if (options.selected ? object.id != options.selected : !options.ids.empty() && !listed) continue;
        if (!options.selected && !listed && !options.include_hidden && !object.visible) continue;
        if (object.lod_of && !options.selected && !listed) continue;
        if (effective_mesh(object)->indices.empty()) continue;
        ++objects;
        if (object.rig || object.keys || !object.morphs.empty())
            materials.warnings.insert(object.name + ": exported in its rest pose without skin, morph targets or animation. Use scene.export_file to keep them");
        if (extension != ".glb" && !object.decal && extension != ".obj" && (object.material.textures || object.extra_materials.size()))
            materials.warnings.insert(object.name + ": this format carries no materials");
        for (std::uint32_t copy = 0; copy < object.array_count; ++copy)
            parts.push_back({&object, object.position + object.array_step * static_cast<float>(copy),
                             copy ? object.name + " " + std::to_string(copy + 1) : object.name});
    }
    if (parts.empty()) throw Error("EmptyScene", "No matching geometry to export");
    Json report{{"path", cymcp::path_utf8(path)}, {"engine", "native"}, {"objects", objects}, {"nodes", parts.size()}};
    if (extension == ".glb") write_glb(path, parts, materials, options.tangents, cancellation, report);
    else if (extension == ".obj") write_obj(path, parts, materials, options.y_up, cancellation, report);
    else if (extension == ".stl") write_stl(path, parts, options.y_up, cancellation, report);
    else write_ply(path, parts, options.y_up, cancellation, report);
    if (!materials.reliefs.empty()) {
        std::string names;
        for (const auto& name : materials.reliefs) names += (names.empty() ? "" : ", ") + name;
        materials.warnings.insert(extension == ".glb"
            ? "glTF has no parallax. The height map and its settings are in extras.MeshShade.relief, read by MeshShade and shaderixel.exchange only: " + names
            : "This format carries no parallax. Rebuild the relief from the height map of: " + names);
    }
    report["bytes"] = std::filesystem::file_size(path);
    report["warnings"] = materials.warnings;
    return report;
}

} // namespace meshshade
