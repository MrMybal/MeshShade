// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"
#include "walk_layout.hpp"
#include "parameter_docs.hpp"
#include "organic.hpp"
#include "meshshade/surface.hpp"
#include "meshshade/bim.hpp"
#include "meshshade/plan.hpp"
#include "meshshade/facility.hpp"
#include "meshshade/graph.hpp"
#include "meshshade/workers.hpp"
#include "meshshade/boolean.hpp"
#include "meshshade/exchange.hpp"
#include "meshshade/automation.hpp"
#include "meshshade/preview.hpp"
#include "meshshade/face.hpp"
#include "meshshade/contacts.hpp"
#include "parallel.hpp"
#include "schema.hpp"
#include "weld.hpp"
#include "binary_file.hpp"
#include "meshshade/mesh_file.hpp"
#include "meshshade/deformation.hpp"
#include <atomic>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/vector_relational.hpp>

#include <cymcp/process.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <type_traits>
#include <utility>

namespace meshshade {
cymcp::Json reproject_uv_patches(const cymcp::Json&,const cymcp::Json&,const std::filesystem::path&,const cymcp::Cancellation&);
namespace {

using cymcp::Error;
using cymcp::Json;
using glm::vec3;
constexpr std::size_t max_objects = 512;
constexpr std::size_t max_history = 32;
const Json empty = Json::object();

Json array(vec3 value) { return Json::array({value.x, value.y, value.z}); }

float number(const Json& value, float low, float high) {
    if (!value.is_number()) throw Error("InvalidNumber", "Expected a number");
    // Compare what is kept: .001 is below .001f until it is rounded.
    const auto result = static_cast<float>(value.get<double>());
    if (!std::isfinite(result) || result < low || result > high)
        throw Error("InvalidNumber", "Value out of range");
    return result;
}

vec3 vector(const Json& value, float low = -100000.0f, float high = 100000.0f) {
    if (!value.is_array() || value.size() != 3)
        throw Error("InvalidVector", "Expected three coordinates");
    return {number(value[0], low, high), number(value[1], low, high), number(value[2], low, high)};
}

Json vec_schema(float low = -100000.0f, float high = 100000.0f) {
    return {{"type", "array"}, {"minItems", 3}, {"maxItems", 3},
            {"items", number_schema(low, high)}};
}

Json numeric(float low, float high) { return number_schema(low, high); }

const Json id_schema{{"type", "integer"}, {"minimum", 1}, {"maximum", 9007199254740991ULL}};
const Json path_schema{{"type", "string"}, {"minLength", 1}, {"maxLength", 4096}};
const Json animation_frame_schema{{"type", "integer"}, {"minimum", 1}, {"maximum", animation_limit}};

Json describe_pose(const ObjectPose& pose) {
    return {{"position", array(pose.position)}, {"rotation", array(pose.rotation)}, {"scale", array(pose.scale)}};
}

ObjectPose read_pose(const Json& source, ObjectPose pose = {}) {
    if (source.contains("position")) pose.position = vector(source.at("position"));
    if (source.contains("rotation")) pose.rotation = vector(source.at("rotation"), -36000, 36000);
    if (source.contains("scale")) pose.scale = vector(source.at("scale"), .001f, 1000);
    return pose;
}

int animation_integer(const Json& value, int low, int high) {
    if (!value.is_number_integer() || value.get<double>() < low || value.get<double>() > high)
        throw Error("AnimationRange", "Expected a frame or frame rate in the supported range");
    return value.get<int>();
}

KeyInterpolation interpolation(const Json& name) {
    const auto& text = name.get_ref<const std::string&>();
    const auto entry = std::ranges::find_if(interpolation_names, [&](const char* mode) { return text == mode; });
    if (entry == std::end(interpolation_names)) throw Error("AnimationInterpolation", "Unknown interpolation");
    return static_cast<KeyInterpolation>(entry - std::begin(interpolation_names));
}

const Json easing_schema{{"type", "array"}, {"minItems", 4}, {"maxItems", 4}, {"items", numeric(0, 1)}};

glm::vec4 read_easing(const Json& key, glm::vec4 fallback = default_easing) {
    if (!key.contains("ease")) return fallback;
    const auto& ease = key.at("ease");
    cymcp::validate(ease, easing_schema);
    glm::vec4 value{ease[0].get<float>(), ease[1].get<float>(), ease[2].get<float>(), ease[3].get<float>()};
    if (value.x > value.z) throw Error("AnimationCurve", "The first Bézier time handle must precede the second");
    return value;
}

Json describe_key(const TransformKey& key) {
    auto result = describe_pose(key.pose);
    result["frame"] = key.frame;
    result["interpolation"] = interpolation_names[static_cast<std::size_t>(key.interpolation)];
    if (key.interpolation == KeyInterpolation::bezier || key.ease != default_easing)
        result["ease"] = {key.ease.x, key.ease.y, key.ease.z, key.ease.w};
    return result;
}

// A large array of a project stays in its binary file. The document only says where it starts.
template<class Write>
Json pack(BinaryWriter& file, Write write) {
    const auto start = file.position();
    write();
    return {{"packed", start}};
}

bool is_packed(const Json& value) { return value.is_object() && value.contains("packed"); }

BinaryReader& unpack(const Json& value, BinaryReader* file) {
    if (!file || !value.at("packed").is_number_unsigned()) throw Error("InvalidProject", "Missing binary data");
    file->seek(value.at("packed").get<std::uint64_t>());
    return *file;
}

#include "session_rig_io.inl"
#include "session_modifiers_io.inl"
#include "session_retopology_io.inl"

Json describe_range(const AnimationRange& animation) {
    return {{"first", animation.first}, {"last", animation.last}, {"fps", animation.fps}};
}

Json describe_camera(const ViewportState& view) {
    return {{"target", array(view.target)}, {"yaw", view.yaw}, {"pitch", view.pitch},
            {"distance", view.distance}, {"path_preview", view.path_preview}, {"cyveyl_preview",view.cyveyl_preview}, {"workspace", view.workspace},
            {"physics_frame", view.physics_frame}, {"paint_layout", view.paint_layout},
            {"animation_frame", view.animation_frame}, {"animation_panel", view.animation_panel},
            {"model_panel", view.model_panel}};
}

const Json photo_name_schema{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};
const Json pixel_schema{{"type", "array"}, {"minItems", 2}, {"maxItems", 2}, {"items", numeric(-1000000, 1000000)}};
const Json photo_modes{{"enum", {"overlay", "split", "blink", "outline"}}};

Json describe_view(const ViewportState& view) {
    auto out = describe_camera(view);
    const auto& photo = view.photo;
    if (photo.object) out["photo"] = {{"id", photo.object}, {"view", photo.view}, {"mode", photo.mode}, {"opacity", photo.opacity},
                                      {"zoom", photo.zoom}, {"centre", {photo.centre.x, photo.centre.y}}};
    return out;
}

ViewportState apply_view(ViewportState view, const Json& params) {
    // Turning the free camera leaves the photo, unless the call names one.
    for (const auto* key : {"target", "yaw", "pitch", "distance", "photo"}) if (params.contains(key)) view.photo.object = 0;
    if (params.contains("photo") && !params.at("photo").is_null()) {
        const auto& photo = params.at("photo");
        view.photo.object = photo.at("id").get<std::uint64_t>();
        view.photo.view = photo.at("view").get<std::string>();
        view.photo.mode = photo.value("mode", view.photo.mode);
        view.photo.opacity = photo.value("opacity", view.photo.opacity);
        view.photo.zoom = photo.value("zoom", 1.f);
        view.photo.centre = {.5f, .5f};
        if (photo.contains("centre")) view.photo.centre = {number(photo.at("centre")[0], 0, 1), number(photo.at("centre")[1], 0, 1)};
    }
    if (params.contains("target")) view.target = vector(params.at("target"), -4000000, 4000000);
    if (params.contains("yaw")) view.yaw = number(params.at("yaw"), -100000, 100000);
    if (params.contains("pitch")) view.pitch = number(params.at("pitch"), -1.53f, 1.53f);
    if (params.contains("distance")) view.distance = number(params.at("distance"), closest_view, farthest_view);
    if (params.contains("path_preview")) {
        view.path_preview=params.at("path_preview").get<bool>();
        if (view.path_preview) view.cyveyl_preview=false;
    }
    if (params.contains("cyveyl_preview")) {
        view.cyveyl_preview=params.at("cyveyl_preview").get<bool>();
        if (view.cyveyl_preview) view.path_preview=false;
    }
    if (params.contains("workspace")) view.workspace = params.at("workspace").get<std::string>();
    if (params.contains("physics_frame")) view.physics_frame = params.at("physics_frame").get<int>();
    if (params.contains("paint_layout")) view.paint_layout = params.at("paint_layout").get<std::string>();
    if (params.contains("animation_frame")) view.animation_frame = params.at("animation_frame").get<int>();
    if (params.contains("animation_panel")) view.animation_panel = params.at("animation_panel").get<std::string>();
    if (params.contains("model_panel")) view.model_panel = params.at("model_panel").get<std::string>();
    return view;
}

constexpr const char* uv_layer_names[]{"uv1", "uv2", "uv3"};

Json mesh_json(const Mesh& mesh, bool include_normals = false, BinaryWriter* file = nullptr) {
    if (file) return pack(*file, [&] { write_mesh(*file, mesh); });
    Json positions = Json::array();
    Json uvs = Json::array(), masks = Json::array();
    auto& values = positions.get_ref<Json::array_t&>();
    values.reserve(mesh.vertices.size());
    bool has_uv = mesh.uv_present, has_mask = false;
    for (const auto& vertex : mesh.vertices) {
        values.push_back(array(vertex.position));
        has_uv |= vertex.uv != glm::vec2{};
        has_mask |= vertex.mask != 0;
    }
    Json result{{"positions", std::move(positions)}, {"indices", mesh.indices}};
    if (mesh.custom_normals || include_normals) {
        auto& normals = result["normals"] = Json::array();
        normals.get_ref<Json::array_t&>().reserve(mesh.vertices.size());
        for (const auto& vertex : mesh.vertices) normals.push_back(array(vertex.normal));
    }
    if (!mesh.face_materials.empty()) result["face_materials"] = mesh.face_materials;
    if (std::ranges::find(mesh.face_sizes, 4) != mesh.face_sizes.end()) result["face_sizes"] = mesh.face_sizes;
    if (has_uv || has_mask) {
        for (const auto& vertex : mesh.vertices) {
            if (has_uv) uvs.push_back(Json::array({vertex.uv.x, vertex.uv.y}));
            if (has_mask) masks.push_back(vertex.mask);
        }
    }
    if (has_uv) result["uv"] = std::move(uvs);
    if (has_mask) result["mask"] = std::move(masks);
    if (!mesh.colors.empty()) {
        if (mesh.colors.size() != mesh.vertices.size()) throw Error("InvalidMesh", "Color count mismatch");
        auto& colors = result["colors"] = Json::array();
        for (const auto& c : mesh.colors) colors.push_back({c.r, c.g, c.b, c.a});
    }
    for (std::size_t i = 0; i < std::size(uv_layer_names); ++i) {
        const auto& layer = mesh.*Mesh::extra_uvs()[i];
        if (layer.empty()) continue;
        if (layer.size() != mesh.vertices.size()) throw Error("InvalidMesh", "Extra UV count mismatch");
        auto& coords = result[uv_layer_names[i]] = Json::array();
        for (const auto& uv : layer) coords.push_back({uv.x, uv.y});
    }
    return result;
}

void read_face_materials(Mesh& mesh, const Json& values) {
    if (!values.is_array() || values.size() != mesh.face_count())
        throw Error("InvalidMaterial", "Expected one material slot per polygon");
    mesh.face_materials.reserve(values.size());
    for (const auto& value : values) {
        if (!value.is_number_integer() || value.get<std::uint64_t>() > UINT32_MAX)
            throw Error("InvalidMaterial", "Invalid polygon material index");
        mesh.face_materials.push_back(value.get<std::uint32_t>());
    }
}

void validate_slots(const Object& object) {
    const auto validate = [&](const Mesh& mesh) {
        if (std::ranges::any_of(mesh.face_materials, [&](auto slot) { return slot >= object.material_count(); }))
            throw Error("InvalidMaterial", "Polygon references a missing material slot");
    };
    if (object.sculpt_levels.empty()) validate(*object.mesh);
    else for (const auto& mesh : object.sculpt_levels) validate(*mesh);
}

const Json slot_schema{{"type", "integer"}, {"minimum", 0}, {"maximum", UINT32_MAX}};
template<class T>
auto& target_material(T& object, const Json& params) {
    const auto slot = params.value("slot", std::size_t{});
    if (slot >= object.material_count()) throw Error("InvalidMaterial", "Material slot does not exist");
    return object.material_at(slot);
}

// A second material can use the same UV tile. Do not rasterize its polygons into this bake.
Mesh material_surface(const Mesh& mesh, std::size_t slot) {
    Mesh result;
    std::vector<std::uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
    std::size_t cursor = 0;
    for (std::size_t face = 0; face < mesh.face_count(); ++face) {
        const auto end = cursor + mesh.face_width(face);
        if (mesh.slot(face) == slot) {
            for (auto i = cursor; i < end; ++i) {
                const auto vertex = mesh.indices[i];
                auto& index = remap[vertex];
                if (index == UINT32_MAX) {
                    index = static_cast<std::uint32_t>(result.vertices.size());
                    result.vertices.push_back(mesh.vertices[vertex]);
                }
                result.indices.push_back(index);
            }
        }
        cursor = end;
    }
    if (result.indices.empty()) throw Error("MeshBake", "Assign faces to this material before baking");
    return result;
}

// Faces of one material, laid out by the chosen UV channel.
Mesh bake_surface(const Object& object, std::shared_ptr<const Mesh> mesh, const Json& params) {
    if (params.value("channel", "uv") == "uv1") {
        if (mesh->uv1.empty()) throw Error("MeshBake", "This mesh has no UV1. Create it with mesh.unwrap and channel=uv1");
        auto second = std::make_shared<Mesh>(*mesh);
        for (std::size_t i = 0; i < second->vertices.size(); ++i) second->vertices[i].uv = second->uv1[i];
        mesh = second;
    }
    return object.material_count() == 1 ? *mesh : material_surface(*mesh, params.value("slot", std::size_t{}));
}

// Smooth UV seams and baked shapes keep normals that a plain recalculation would not give back.
bool needs_normals(const Mesh& mesh) {
    Mesh plain;
    plain.vertices = mesh.vertices;
    plain.indices = mesh.indices;
    calculate_normals(plain);
    bool differs = false;
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto normal = mesh.vertices[i].normal;
        if (!(glm::dot(normal, normal) > 1e-6f)) return false;
        differs |= glm::dot(normal, plain.vertices[i].normal) < .99999f;
    }
    return differs;
}

Json stored_mesh(const Mesh& mesh, BinaryWriter* file) {
    if (file || mesh.custom_normals || !needs_normals(mesh)) return mesh_json(mesh, false, file);
    auto result = mesh_json(mesh, true);
    result["computed_normals"] = true;
    return result;
}

// A saved project may hold quads that an older version cut along a UV seam. Open them as triangles.
std::shared_ptr<const Mesh> read_mesh(const Json& data, BinaryReader* file = nullptr, bool saved = false) {
    if (is_packed(data)) return read_mesh(unpack(data, file));
    const auto& positions = data.at("positions");
    const auto& indices = data.at("indices");
    if (!positions.is_array() || positions.empty() || positions.size() > mesh_vertex_limit ||
        !indices.is_array() || indices.size() % 3 != 0 || indices.empty() || indices.size() > mesh_index_limit)
        throw Error("InvalidMesh", "Invalid or oversized triangle mesh");
    auto mesh = std::make_shared<Mesh>();
    mesh->vertices.reserve(positions.size());
    mesh->indices.reserve(indices.size());
    for (const auto& position : positions) mesh->vertices.push_back({vector(position), {}});
    const auto rgba = [](const Json& value) {
        if (!value.is_array() || value.size() != 4) throw Error("InvalidMesh", "Expected linear RGBA");
        return glm::vec4(number(value[0],0,1), number(value[1],0,1), number(value[2],0,1), number(value[3],0,1));
    };
    if (data.contains("colors")) {
        const auto& colors = data.at("colors");
        if (!colors.is_array() || colors.size() != positions.size() || data.contains("corner_colors"))
            throw Error("InvalidMesh", "Use either one color per vertex or one color per polygon corner");
        for (const auto& c : colors) mesh->colors.push_back(rgba(c));
    }
    if (const auto uv = data.find("uv"); uv != data.end()) {
        mesh->uv_present = true;
        if (!uv->is_array() || uv->size() != positions.size()) throw Error("InvalidMesh", "UV count mismatch");
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const auto& pair = uv->at(i);
            if (!pair.is_array() || pair.size() != 2) throw Error("InvalidMesh", "Invalid UV coordinate");
            mesh->vertices[i].uv = {number(pair[0], -100000, 100000), number(pair[1], -100000, 100000)};
        }
    }
    for (std::size_t i = 0; i < std::size(uv_layer_names); ++i) {
        const auto uv = data.find(uv_layer_names[i]);
        if (uv == data.end()) continue;
        const std::string name = "UV" + std::to_string(i + 1);
        const bool ready = i ? !(mesh.get()->*Mesh::extra_uvs()[i - 1]).empty() : mesh->uv_present;
        if (!ready || !uv->is_array() || uv->size() != positions.size())
            throw Error("InvalidMesh", name + " requires UV" + std::to_string(i) + " and one coordinate per vertex");
        auto& layer = mesh.get()->*Mesh::extra_uvs()[i];
        layer.reserve(positions.size());
        for (const auto& pair : *uv) {
            if (!pair.is_array() || pair.size() != 2) throw Error("InvalidMesh", "Invalid " + name + " coordinate");
            layer.emplace_back(number(pair[0],-100000,100000),number(pair[1],-100000,100000));
        }
    }
    if (const auto mask = data.find("mask"); mask != data.end()) {
        if (!mask->is_array() || mask->size() != positions.size()) throw Error("InvalidMesh", "Mask count mismatch");
        for (std::size_t i = 0; i < positions.size(); ++i) mesh->vertices[i].mask = number(mask->at(i), 0, 1);
    }
    for (const auto& index : indices) {
        if (!index.is_number_integer() || index.get<std::uint64_t>() >= positions.size())
            throw Error("InvalidMesh", "Triangle index out of range");
        mesh->indices.push_back(index.get<std::uint32_t>());
    }
    if (const auto sizes = data.find("face_sizes"); sizes != data.end()) {
        if (!sizes->is_array() || sizes->empty() || sizes->size() > indices.size() / 3)
            throw Error("InvalidMesh", "Invalid polygon list");
        std::size_t cursor = 0;
        for (const auto& size : *sizes) {
            if (!size.is_number_integer() || (size != 3 && size != 4))
                throw Error("InvalidMesh", "Polygon sizes must be 3 or 4");
            const auto count = size.get<std::uint8_t>();
            const auto length = count == 4 ? 6u : 3u;
            if (cursor + length > mesh->indices.size() ||
                (count == 4 && !saved && (mesh->indices[cursor] != mesh->indices[cursor + 3] ||
                                mesh->indices[cursor + 2] != mesh->indices[cursor + 4])))
                throw Error("InvalidMesh", "Quad triangles must share the polygon diagonal");
            cursor += length;
            mesh->face_sizes.push_back(count);
        }
        if (cursor != mesh->indices.size()) throw Error("InvalidMesh", "Polygon list does not cover the mesh");
    }
    if (data.contains("face_materials")) read_face_materials(*mesh, data.at("face_materials"));
    if (saved) split_cut_quads(*mesh);
    const auto normals = data.find("normals"), corners = data.find("corner_normals");
    const auto unit_normal = [&](const Json& value, const char* list, std::size_t at, std::size_t vertex) {
        const auto n = vector(value);
        if (glm::dot(n, n) < 1e-16f) {
            const auto p = mesh->vertices.at(vertex).position;
            throw Error("InvalidMesh", "Normals must be nonzero: " + std::string(list) + "[" + std::to_string(at) + "] is zero, at vertex " +
                std::to_string(vertex) + " (" + std::to_string(p.x) + ", " + std::to_string(p.y) + ", " + std::to_string(p.z) +
                "). Leave the normals out to have them computed");
        }
        return glm::normalize(n);
    };
    if (normals != data.end()) {
        if (corners != data.end()) throw Error("InvalidMesh", "Choose vertex or polygon corner normals");
        if (!normals->is_array() || normals->size() != positions.size())
            throw Error("InvalidMesh", "Expected one normal per position");
        mesh->custom_normals = !data.value("computed_normals", false);
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const auto normal = unit_normal(normals->at(i), "normals", i, i);
            mesh->vertices[i].normal = mesh->custom_normals ? normal : vector(normals->at(i));
        }
    } else calculate_normals(*mesh);
    const auto corner_colors = data.find("corner_colors");
    if (corners != data.end() || corner_colors != data.end()) {
        // Polygon order, not triangulated order. Preserve UVs, slots and quad diagonals.
        const auto count = mesh->face_count() * 3 + std::ranges::count(mesh->face_sizes, 4);
        if (corners != data.end() && (!corners->is_array() || corners->size() != count))
            throw Error("InvalidMesh", "Expected one normal per polygon corner (three per triangle, four per quad)");
        if (corner_colors != data.end()) {
            if (!corner_colors->is_array() || corner_colors->size() != count)
                throw Error("InvalidMesh", "Expected one RGBA per polygon corner");
            mesh->colors.resize(positions.size());
        }
        std::map<std::pair<std::uint32_t, std::array<float, 7>>, std::uint32_t> splits;
        std::size_t cursor = 0, index = 0;
        std::vector<bool> used(positions.size());
        for (std::size_t face = 0; face < mesh->face_count(); ++face) {
            const bool quad = mesh->face_width(face) == 6;
            for (int c = 0; c < (quad ? 4 : 3); ++c) {
                auto& v = mesh->indices[index + (c == 3 ? 5 : c)];
                const auto n = corners != data.end() ? unit_normal(corners->at(cursor), "corner_normals", cursor, v) : mesh->vertices[v].normal;
                const auto color = corner_colors != data.end() ? rgba(corner_colors->at(cursor)) : glm::vec4(0);
                ++cursor;
                auto [it, inserted] = splits.try_emplace({v, {n.x,n.y,n.z,color.r,color.g,color.b,color.a}}, v);
                if (inserted) {
                    if (used[v]) {
                        if (mesh->vertices.size() >= mesh_vertex_limit) throw Error("MeshLimit", "Too many vertex splits");
                        it->second = static_cast<std::uint32_t>(mesh->vertices.size());
                        mesh->vertices.push_back(mesh->vertices[v]);
                        mesh->copy_channels(*mesh, v);
                    }
                    used[v] = true;
                    mesh->vertices[it->second].normal = n;
                    if (corner_colors != data.end()) mesh->colors[it->second] = color;
                }
                v = it->second;
            }
            if (quad) {
                mesh->indices[index + 3] = mesh->indices[index];
                mesh->indices[index + 4] = mesh->indices[index + 2];
            }
            index += quad ? 6 : 3;
        }
        mesh->custom_normals = true;
    }
    return mesh;
}

Json coating_parameters(const Material& mat);
Json socket_info(const Object& obj,const ModuleSocket& s,bool world);
ModuleSocket read_socket(const Json& item);

void import_sockets(Object& object, const Json& entry) {
    if (!entry.contains("sockets")) return;
    if (!entry.at("sockets").is_array()) throw Error("InvalidProject","Invalid socket list");
    std::map<std::string,bool> names;
    for (const auto& spec:entry.at("sockets")) {
        auto s=read_socket(spec);
        if (!names.emplace(s.name,true).second) throw Error("InvalidProject","Duplicate socket name");
        object.sockets.push_back(std::move(s));
    }
}

Json describe_morphs(const Object& object, bool full, BinaryWriter* file = nullptr);
void read_morphs(Object& object, const Json& entry, BinaryReader* file = nullptr);

Json export_meshes(const Scene& scene, std::uint64_t selected, const std::filesystem::path& paint_directory,
                   const cymcp::Cancellation& cancellation, bool animation, bool transforms, bool include_hidden, bool fbx, bool glb,
                   bool link = false) {
    Json objects = Json::array();
    std::map<std::string, Json> shared_bakes;
    std::map<const TextureImage*, std::string> converted;
    // Objects sharing their geometry refer to the first of them. Morph targets and skins stay independent.
    std::map<std::pair<const Mesh*, bool>, std::size_t> written;
    std::size_t samples = 0;
    const auto write_pose = [](const ObjectPose& pose) {
        const auto orientation = object_orientation(pose.rotation);
        return Json{{"position", array(pose.position)}, {"rotation", {orientation.w, orientation.x, orientation.y, orientation.z}},
                    {"scale", array(pose.scale)}};
    };
    const auto write_samples = [&](const ObjectPose& rest, const std::vector<TransformKey>& keys, vec3 offset) {
        auto values = Json::array();
        for (int frame = scene.animation.first; frame <= scene.animation.last; ++frame) {
            if (++samples > 48'000) throw Error("AnimationExport", "Shorten the range or export fewer animated tracks");
            auto pose = evaluate_track(rest, keys, frame);
            pose.position += offset;
            auto value = write_pose(pose);
            value["frame"] = frame;
            values.push_back(std::move(value));
        }
        return values;
    };
    for (const auto& object : scene.objects) {
        if (selected && object.id != selected) continue;
        if (object.decal && object.mesh->indices.empty()) continue;
        if (!selected && !include_hidden && !object.visible) continue;
        cancellation.check();
        const bool targets = transforms && !object.morphs.empty();
        if (targets && object.modifier_mesh)
            throw Error("MorphTopology", "Disable modifiers before exporting morph targets");
        const auto& mesh = targets ? object.mesh : fbx ? render_mesh(object) : transforms ? modified_mesh(object) : effective_mesh(object);
        const auto& rig = object.modifier_rig ? object.modifier_rig : object.rig;
        const bool sharable = link && !targets && !(transforms && rig) && !(object.source == "bim" && object.design);
        const std::pair geometry{mesh.get(), fbx && object.wear_mesh};
        const auto original = sharable ? written.find(geometry) : written.end();
        auto entry = original != written.end() ? Json{{"linked", original->second}} : mesh_json(*mesh, true);
        if (sharable) written.try_emplace(geometry, objects.size());
        if (!object.layer_names.empty() && !entry.contains("linked")) entry["layer_names"] = object.layer_names;
        if (targets) entry["morphs"] = describe_morphs(object, true);
        if (fbx) for (const auto& socket : object.sockets) {
            const auto pose = socket_info(object, socket, true);
            auto local = pose;
            local["position"] = array(local_to_object(object, socket.position));
            local["normal"] = pose.at("world").at("normal");
            local["up"] = pose.at("world").at("up");
            local.erase("world");
            entry["sockets"].push_back(std::move(local));
        }
        if (fbx && object.wear_mesh && !entry.contains("colors") && !entry.contains("linked")) {
            auto values = Json::array();
            for (const auto& v : mesh->vertices) values.push_back(v.wear);
            entry["vertex_wear"] = std::move(values);
        }
        if (transforms) {
            const auto rotation = object_orientation(object.rotation);
            entry["rotation_quaternion"] = {rotation.w, rotation.x, rotation.y, rotation.z};
            entry["scale"] = array(object.scale);
            if (rig) {
                entry["rig"]["bones"] = Json::array();
                if (rig->skin) {
                    auto weights = Json::array();
                    for (const auto& row : *rig->skin) weights.push_back(describe_skin_row(row));
                    entry["rig"]["weights"] = std::move(weights);
                }
            }
        }
        for (std::size_t slot = 0; slot < object.material_count(); ++slot) {
            const auto& mat = object.material_at(slot);
            Json value{{"color", array(mat.color)}, {"roughness", mat.roughness}, {"metallic", mat.metallic}};
            if (!mat.name.empty()) value["name"] = mat.name;
            if (object.decal) value["decal_opacity"]=object.decal->opacity;
            if (mat.textures && mat.texture_files && mat.texture_files->contains("height"))
                value["parallax"] = {{"depth", mat.parallax.depth}, {"min_steps", mat.parallax.min_steps}, {"max_steps", mat.parallax.max_steps}};
            if (mat.textures) value["maps"] = mat.textures->files;
            else if (mat.texture_files && !glb) value["missing_textures"] = true;
            if (glb && mat.gltf && mat.gltf->contains("extras") && mat.gltf->at("extras").is_object() &&
                mat.gltf->at("extras").value("maskProfile","")=="qanga.ice.v1" && mesh->colors.empty())
                throw Error("InvalidMesh","Reproject missing COLOR_0 masks before exporting "+object.name);
            if (glb && mat.gltf) value["gltf"] = *mat.gltf;
            if (glb && mat.texture_files && !mat.unpainted_textures)
                throw Error("TextureRead", "Missing or unreadable texture on " + object.name + ", slot " + std::to_string(slot));
            // Only glTF multiplies a texture by the colour, roughness and metallic factors.
            const bool tinted = !glb && !paint_directory.empty() && mat.textures && mat.texture_files &&
                ((mat.textures->files.contains("base_color") && mat.color != vec3(1)) ||
                 (mat.textures->files.contains("orm") && (mat.roughness != 1 || mat.metallic != 1)) ||
                 (!transforms && mat.textures->files.contains("occlusion")));
            if (!paint_directory.empty() && (mat.coating || tinted || (mat.paint && !mat.paint->empty_pixels() && mat.textures))) {
                cancellation.check();
                // Reuse a flattened tile across identical instances. Painted layers are independent.
                Json local;
                auto& baked = !mat.paint && mat.texture_files
                    ? shared_bakes[Json::array({*mat.texture_files, mat.coating ? coating_parameters(mat) : Json(),
                                                array(mat.color), mat.roughness, mat.metallic}).dump()] : local;
                if (baked.is_null())
                    baked = export_pbr(mat, paint_directory,
                        "Material_" + std::to_string(object.id) + "_" + std::to_string(slot), cancellation);
                value["maps"] = baked.at("maps");
                if (!glb) for (const auto& [channel, size] : baked.at("texture_sizes").items())
                    if (size == Json{1, 1} && !(mat.texture_files && mat.texture_files->contains(channel)))
                        value["maps"].erase(channel); // A neutral placeholder. The factor says the same.
                value["emissive_strength"] = baked.at("emissive_strength");
                value["flattened"] = true;
            } else if ((glb || !transforms) && !paint_directory.empty() && mat.textures && mat.textures->directx_normal && mat.textures->files.contains("normal")) {
                auto& file = converted[mat.textures->images[1].get()];
                if (file.empty()) {
                    const auto path = paint_directory / ("NormalGL_" + std::to_string(converted.size()) + ".png");
                    write_normal_gl(*mat.textures, path);
                    file = cymcp::path_utf8(path);
                }
                value["maps"]["directx_normal"] = false;
                value["maps"]["normal"] = file;
                value["normal_converted"] = true;
            }
            if (slot) entry["extra_materials"].push_back(std::move(value));
            else entry["material"] = std::move(value);
        }
        if (object.source == "bim" && object.design) {
            entry["bim"] = *object.design;
            entry["dimensions"] = array(object.dimensions);
        }
        for (std::uint32_t copy = 0; copy < object.array_count; ++copy) {
            const auto offset = object.array_step * static_cast<float>(copy);
            const auto position = object.position + offset;
            entry["name"] = copy ? object.name + " " + std::to_string(copy + 1) : object.name;
            entry["position"] = array(position);
            if (animation && object.keys) entry["animation"] = write_samples(object_pose(object), *object.keys, offset);
            if (transforms && rig) {
                auto bones = Json::array();
                for (const auto& bone : rig->bones) {
                    auto value = describe_bone(bone);
                    value["up"] = array(vec3(bone_rest(bone)[2]));
                    value["pose"] = write_pose(bone.pose);
                    if (animation && bone.keys) value["animation"] = write_samples(bone.pose, *bone.keys, vec3(0));
                    bones.push_back(std::move(value));
                }
                entry["rig"]["bones"] = std::move(bones);
            }
            if (copy && entry.contains("bim")) entry["bim"].erase("guid");
            if (copy + 1 == object.array_count) objects.push_back(std::move(entry));
            else {
                objects.push_back(entry);
                if (sharable && !copy && !entry.contains("linked")) {
                    for (const auto* key : {"positions", "normals", "indices", "uv", "uv1", "uv2", "uv3", "colors", "mask",
                                            "vertex_wear", "face_materials", "face_sizes", "layer_names"}) entry.erase(key);
                    entry["linked"] = objects.size() - 1;
                }
            }
        }
    }
    if (objects.empty()) throw Error("EmptyScene", "No matching geometry to export");
    return objects;
}

Material read_material(const Json& material);

// UV and colour layers have fixed keys here. Their names come from the source file and go back to the exported one.
const Json layer_names_schema{{"type", "object"}, {"additionalProperties", false}, {"properties", [] {
    Json fields = Json::object();
    for (const auto* key : {"uv", "uv1", "uv2", "uv3", "colors"}) fields[key] = {{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};
    return fields;
}()}};
void read_layer_names(Object& object, const Json& entry) {
    if (!entry.contains("layer_names")) return;
    cymcp::validate(entry.at("layer_names"), layer_names_schema);
    object.layer_names = entry.at("layer_names").get<std::map<std::string, std::string>>();
}

// Say which of the two causes applies, and what to do about it.
void check_import_count(const Json& entries, std::size_t present) {
    if (!entries.is_array() || entries.empty())
        throw Error("NoMesh", "The file has no mesh to import. Check that its objects hold faces and are linked to a scene");
    if (entries.size() + present > max_objects)
        throw Error("SceneLimit", "The file has " + std::to_string(entries.size()) + " objects and the scene " + std::to_string(present) +
            ". The limit is " + std::to_string(max_objects) + " objects. Join parts before the import, or split the file");
}

Object imported_mesh(const Json& entry, std::string source) {
    Object object;
    object.name = entry.at("name").get<std::string>();
    object.source = std::move(source);
    object.visible = entry.value("visible", true);
    if (entry.contains("position")) object.position = vector(entry.at("position"));
    if (entry.contains("dimensions")) object.dimensions = vector(entry.at("dimensions"), 0.001f, 10000);
    if (entry.contains("bim")) object.design = std::make_shared<Json>(entry.at("bim"));
    read_layer_names(object, entry);
    if (entry.contains("material")) object.material = read_material(entry.at("material"));
    if (entry.contains("extra_materials"))
        for (const auto& value : entry.at("extra_materials")) object.extra_materials.push_back(read_material(value));
    import_sockets(object, entry);
    object.mesh = read_mesh(entry);
    validate_slots(object);
    if (entry.contains("placement")) {
        set_object_pose(object, read_pose(entry.at("placement"), object_pose(object)));
        update_pose_mesh(object);
    }
    if (entry.contains("keyframes")) object.keys = read_track(entry.at("keyframes"));
    if (entry.contains("rig")) object.rig = read_rig(entry.at("rig"), object.mesh->vertices.size());
    read_morphs(object, entry);
    return object;
}

Json arguments(Json props, std::vector<std::string> required) {
    return {{"type", "object"}, {"properties", std::move(props)},
            {"required", std::move(required)}, {"additionalProperties", false}};
}

#include "session_sockets.inl"
#include "session_instances.inl"
#include "session_coating.inl"
#include "session_relief.inl"
#include "session_decals.inl"
#include "session_faces.inl"
#include "session_measure.inl"
#include "session_supports.inl"

Material read_shaderixel(const Json& preset) {
    const auto& layers = preset.at("layers");
    if (!preset.at("name").is_string() || !layers.is_array() || layers.empty())
        throw Error("InvalidMaterial", "Expected a Shaderixel smart material with layers");
    const auto& base = layers.front();
    for (std::size_t i = 1; i < std::min<std::size_t>(layers.size(), 32); ++i) {
        const auto& layer = layers[i];
        vector(layer.at("color"), 0, 1);
        number(layer.at("rough"), 0, 1);
        number(layer.at("metal"), 0, 1);
        if (!layer.contains("mask")) continue;
        const auto& mask = layer.at("mask");
        if (!mask.is_object()) throw Error("InvalidMaterial", "Expected a Shaderixel mask object");
        number(mask.value("type", Json(7)), 0, 100);
        number(mask.value("dir", Json(0)), 0, 5);
        number(mask.value("amount", Json(.5)), 0, 1);
        number(mask.value("contrast", Json(4)), 0, 100);
        number(mask.value("noise", Json(.3)), 0, 1);
        number(mask.value("scale", Json(6)), 0, 10000);
        number(mask.value("seed", Json(0)), -100000, 100000);
        if (mask.contains("invert") && !mask.at("invert").is_boolean())
            throw Error("InvalidMaterial", "Shaderixel mask inversion must be true or false");
    }
    return {vector(base.at("color"), 0, 1), number(base.at("rough"), 0, 1),
            number(base.at("metal"), 0, 1), std::make_shared<Json>(preset)};
}

// A project stores a primitive by its dimensions. An edited one must keep its own vertices.
void keep_edited_mesh(Object& object) {
    if (is_primitive(object.source)) object.source = "mesh";
}

void apply_sculpt_edit(Object& object, std::shared_ptr<const Mesh> edited, bool positions_changed = true) {
    if (!object.sculpt_levels.empty()) {
        auto previous = object.mesh;
        auto next = edited;
        object.sculpt_levels[object.sculpt_level] = edited;
        for (std::size_t i = object.sculpt_level + 1; i < object.sculpt_levels.size(); ++i) {
            auto finer = std::make_shared<Mesh>(*object.sculpt_levels[i]);
            try {
                transfer_subdivision_edit(*previous, *next, *finer, positions_changed);
            } catch (const std::invalid_argument& invalid) {
                throw Error("InvalidSculptTopology", invalid.what());
            }
            previous = object.sculpt_levels[i];
            next = finer;
            object.sculpt_levels[i] = std::move(finer);
        }
    }
    object.mesh = std::move(edited);
    keep_edited_mesh(object);
}

#include "session_morph_io.inl"

Material read_material(const Json& material) {
    Material mat;
    if (material.contains("shaderixel")) mat = read_shaderixel(material.at("shaderixel"));
    mat.color = vector(material.at("color"), 0, 1);
    mat.roughness = number(material.at("roughness"), 0, 1);
    mat.metallic = number(material.at("metallic"), 0, 1);
    if (material.contains("gltf")) {
        if (!material.at("gltf").is_object()) throw Error("InvalidMaterial", "Expected glTF material metadata");
        mat.gltf = std::make_shared<Json>(material.at("gltf"));
    }
    if (material.contains("textures")) {
        mat.texture_files = std::make_shared<Json>(material.at("textures"));
        try {
            mat.unpainted_textures = load_textures(*mat.texture_files);
        } catch (const Error& error) {
            if (error.code != "TextureRead") throw;
        }
    }
    if (material.contains("parallax")) {
        cymcp::validate(material.at("parallax"),arguments(pom_fields,{}));
        set_parallax(mat,material.at("parallax"));
    }
    if (material.contains("coating")) {
        if (mat.shaderixel || !mat.texture_files) throw Error("InvalidMaterial", "Invalid coating binding");
        for (auto key : coating_maps)
            if (!mat.texture_files->contains(key)) throw Error("InvalidMaterial", "Missing coating map");
        apply_coating(mat, material.at("coating"));
    }
    if (material.contains("paint_stack")) mat.paint = read_paint_stack(material.at("paint_stack"));
    else if (material.contains("paint")) {
        auto stack = std::make_shared<PaintStack>();
        auto& layer = stack->layers.emplace_back();
        layer.id = stack->next_id++;
        layer.name = "Paint 1";
        layer.pixels = decode_paint(material.at("paint"));
        mat.paint = std::move(stack);
    }
    compose_paint(mat);
    mat.name = material.value("name", "");
    return mat;
}

Json describe_material(const Material& mat, bool include_mesh) {
    Json out{{"color", array(mat.color)}, {"roughness", mat.roughness}, {"metallic", mat.metallic}};
    if (!mat.name.empty()) out["name"] = mat.name;
    if (mat.gltf) out["gltf"] = *mat.gltf;
    if (mat.parallax!=Parallax{} || (mat.texture_files && mat.texture_files->contains("height")))
        out["parallax"]={{"depth",mat.parallax.depth},{"min_steps",mat.parallax.min_steps},{"max_steps",mat.parallax.max_steps}};
    if (!include_mesh && mat.link) out["live_source"] = cymcp::path_utf8(mat.link->source);
    if (mat.coating)
        out["coating"] = {{"parent", mat.coating->parent}, {"parameters", coating_parameters(mat)}};
    if (mat.shaderixel)
        out["shaderixel"] = *mat.shaderixel;
    if (mat.texture_files) {
        out["textures"] = *mat.texture_files;
        if (!include_mesh) out["textures_ready"] = static_cast<bool>(mat.unpainted_textures);
    }
    if (mat.paint) {
        if (include_mesh) out["paint_stack"] = describe_paint_stack(*mat.paint, true);
        else {
            auto names = Json::array();
            for (std::size_t i = 0; i < paint_names.size(); ++i)
                if (mat.paint->has(static_cast<PaintChannel>(i))) names.push_back(paint_names[i]);
            out["paint_channels"] = std::move(names);
            out["paint_layers"] = mat.paint->layers.size();
            out["paint_resolution"] = mat.paint->resolution;
        }
    }
    if (!include_mesh && mat.textures) {
        for (std::size_t i = 0; i < TextureSet::layers; ++i) {
            const auto& image = *mat.textures->images[i];
            if (mat.textures->files.contains(TextureSet::names[i]) || image.width > 1 || image.height > 1)
                out["texture_sizes"][TextureSet::names[i]] = {image.width, image.height};
        }
    }
    return out;
}

Json describe(const Object& object, bool include_mesh = false, BinaryWriter* file = nullptr) {
    Json out{{"id", object.id}, {"name", object.name}, {"source", object.source},
             {"position", array(object.position)}, {"dimensions", array(object.dimensions)},
             {"array_count", object.array_count}, {"array_step", array(object.array_step)},
             {"material", describe_material(object.material, include_mesh)}};
    if (!object.group.empty()) out["group"] = object.group;
    if (!object.layer_names.empty()) out["layer_names"] = object.layer_names;
    if (is_primitive(object.source)) {
        if (object.segments) out["segments"] = object.segments;
        if (object.rings) out["rings"] = object.rings;
        if (include_mesh && object.seamless) out["seamless"] = true;
    }
    if (object.instance_of) out["instance_of"]=object.instance_of;
    if (object.lod_of) {
        out["lod_of"]=object.lod_of;
        out["lod_distance"]=object.lod_distance;
    }
    for (const auto& s:object.sockets) out["sockets"].push_back(socket_info(object,s,!include_mesh));
    if (object.decal) out["decal"]=decal_properties(*object.decal);
    if (object.support) out["support"] = describe_support(*object.support);
    if (!include_mesh) out["material_count"] = object.material_count();
    for (const auto& mat : object.extra_materials) out["extra_materials"].push_back(describe_material(mat, include_mesh));
    if (include_mesh && !object.mesh->face_materials.empty() && object.sculpt_levels.empty() &&
        object.source != "mesh" && object.source != "cad" && object.source != "bim")
        out["face_materials"] = object.mesh->face_materials;
    if (object.design) out["design"] = *object.design;
    if (object.body) out["physics_body"] = *object.body;
    if (!object.visible) out["visible"] = false;
    if (object.rotation != vec3(0) || object.scale != vec3(1)) {
        out["rotation"] = array(object.rotation);
        out["scale"] = array(object.scale);
    }
    if (object.keys) {
        if (include_mesh) {
            out["keyframes"] = Json::array();
            for (const auto& key : *object.keys) out["keyframes"].push_back(describe_key(key));
        } else out["keyframes"] = object.keys->size();
    }
    if (!object.morphs.empty()) out["morphs"] = describe_morphs(object, include_mesh, file);
    if (!object.morph_edit.empty()) out["morph_edit"] = object.morph_edit;
    if (!object.zones.empty()) out["zones"] = describe_zones(object, include_mesh, file);
    if (object.photos) {
        if (include_mesh) out["photos"] = describe_photos(*object.photos);
        else for (const auto& view : object.photos->views)
            out["photos"].push_back({{"name", view.name}, {"solved", view.solved}, {"landmarks", view.landmarks.size()}, {"contours", view.contours.size()}});
    }
    if (object.rig) out["rig"] = include_mesh ? describe_rig(*object.rig, true, file) :
        Json{{"bones", object.rig->bones.size()}, {"bound", bool(object.rig->skin)}};
    if (object.modifiers) {
        if (include_mesh) out["modifiers"] = describe_modifier_stack(object);
        else out["modifiers"] = {{"count", object.modifiers->size()}, {"vertices", modified_mesh(object)->vertices.size()},
                                 {"triangles", modified_mesh(object)->indices.size() / 3}};
    }
    if (include_mesh && !object.sculpt_levels.empty()) {
        auto levels = Json::array();
        for (const auto& mesh : object.sculpt_levels) levels.push_back(stored_mesh(*mesh, file));
        out["sculpt_levels"] = std::move(levels);
        out["sculpt_level"] = object.sculpt_level;
    } else if (include_mesh && (object.source == "mesh" || object.source == "cad" || object.source == "bim")) {
        if (!object.instance_of && (!object.decal || !object.decal->target)) out["mesh"] = stored_mesh(*object.mesh, file);
    }
    if (!include_mesh) {
        out["vertices"] = object.mesh->vertices.size();
        out["triangles"] = object.mesh->indices.size() / 3;
        if (!object.mesh->indices.empty()) {
            // Imported, baked and generated meshes have no authored size. Report the real one.
            if (!is_primitive(object.source) && object.source != "bim")
                out["dimensions"] = array(mesh_bounds(modified_mesh(object)).size());
            out["measure"] = measure_object(object, automatic_measure_limit);
        }
        if (!object.sculpt_levels.empty()) {
            out["sculpt_levels"] = object.sculpt_levels.size();
            out["sculpt_level"] = object.sculpt_level;
        }
    }
    return out;
}

Light read_light(const Json& args) {
    Light light;
    light.kind = args.at("kind").get<std::string>();
    if (light.kind != "sun" && light.kind != "point" && light.kind != "area" && light.kind != "off")
        throw Error("InvalidLight", "Unknown light type");
    light.vector = vector(args.value("vector", array(vec3{0, 0, 1})));
    if (light.kind == "sun" && glm::dot(light.vector, light.vector) < 0.000001f)
        throw Error("InvalidLight", "A sun light needs a direction");
    light.color = vector(args.value("color", array(vec3{1})), 0, 1);
    light.intensity = number(args.value("intensity", 1.0), 0, 10000);
    light.radius = number(args.value("radius", 0.2), 0.001f, 1000);
    return light;
}

Json describe_lighting(const Scene& scene) {
    auto lights = Json::array();
    for (const auto& light : scene.lights) {
        lights.push_back({{"kind", light.kind}, {"vector", array(light.vector)}, {"color", array(light.color)},
                          {"intensity", light.intensity}, {"radius", light.radius}});
    }
    return {{"sky", scene.sky}, {"lights", std::move(lights)}};
}

Json describe(const Scene& scene, bool document = false, BinaryWriter* file = nullptr) {
    Json objects = Json::array();
    for (const auto& object : scene.objects) objects.push_back(describe(object, document, file));
    Json result{{"version", 1}, {"revision", scene.revision}, {"selected", scene.selected},
                {"units", "metre"}, {"objects", std::move(objects)}, {"lighting", describe_lighting(scene)}};
    if (document && std::ranges::any_of(scene.objects, [](const Object& object) { return bool(object.material.paint); }))
        result["version"] = 2;
    if (scene.animation != AnimationRange{} || std::ranges::any_of(scene.objects, [](const Object& object) {
            return object.rotation != vec3(0) || object.scale != vec3(1) || bool(object.keys);
        })) {
        result["animation"] = describe_range(scene.animation);
        if (document) result["version"] = 3;
    }
    if (scene.physics) result["physics"] = describe_physics_cache(*scene.physics, document);
    if (document && std::ranges::any_of(scene.objects, [](const Object& object) {
            return object.rig || (object.keys && std::ranges::any_of(*object.keys,
                [](const TransformKey& key) { return key.interpolation == KeyInterpolation::bezier; }));
        }))
        result["version"] = 4;
    if (document && std::ranges::any_of(scene.objects, [](const Object& object) {
            return !object.visible || object.modifiers || (object.source == "mesh" &&
                std::ranges::find(object.mesh->face_sizes, 4) != object.mesh->face_sizes.end());
        })) result["version"] = 5;
    if (scene.retopology) {
        result["retopology"] = describe_retopology(*scene.retopology, document);
        if (document) result["version"] = 5;
    }
    if (document && std::ranges::any_of(scene.objects, [](const Object& object) {
            return object.material.coating || !object.extra_materials.empty() || !object.mesh->face_materials.empty() ||
                (object.material.paint && object.material.paint->resolution != default_paint_side);
        })) result["version"] = 6;
    if (document && std::ranges::any_of(scene.objects, [](auto& o) {return bool(o.decal);})) result["version"]=7;
    if (document && std::ranges::any_of(scene.objects, [](const auto& o) {
            return !o.mesh->colors.empty() || !o.mesh->uv1.empty() || o.material.gltf ||
                std::ranges::any_of(o.extra_materials, [](const Material& m){return bool(m.gltf);});
        })) result["version"]=8;
    if (!scene.connections.empty()) result["connections"]=scene.connections;
    if (document && (!scene.connections.empty() || std::ranges::any_of(scene.objects,
        [](const auto& o){return o.instance_of!=0 || o.lod_of!=0;}))) result["version"]=9;
    if (document && std::ranges::any_of(scene.objects, [](const auto& o) {
            return !o.morphs.empty() || (o.rig && (o.rig->bones.size() > 128 || o.rig->max_influences == 8));
        })) result["version"] = 10;
    if (document && std::ranges::any_of(scene.objects, [](const Object& o) {
            return !o.group.empty() || o.support || !o.mesh->uv2.empty() || (is_primitive(o.source) && (o.segments || o.rings || o.seamless)) || (seam_changed(o) && (o.rig || !o.morphs.empty() || o.body));
        })) result["version"] = 11;
    if (document && std::ranges::any_of(scene.objects, [](const Object& o) { return !o.zones.empty() || o.photos; })) result["version"] = 12;
    if (file) result["version"] = 12;
    if (scene.plan) {
        result["version"] = 13;
        result["plan"] = {{"wall_object", scene.plan->object}, {"definition", scene.plan->definition}};
        if (scene.plan->facility) {
            result["version"] = scene.plan->facility->station ? 15 : 14;
            result["plan"]["bindings"] = scene.plan->facility->ids;
        }
    }
    if (scene.layout && document) {
        result["version"]=16;
        result["walk_layout"]={{"catalogue",*scene.layout->catalogue},{"changes",scene.layout->changes}};
        if (scene.layout->building) {
            result["version"]=std::ranges::any_of(scene.layout->building->source,
                [](const auto& entry){return entry.contains("contours");}) ? 18 : 17;
            result["walk_layout"]["building"]=scene.layout->building->save();
            if (auto& env=scene.layout->building->envelope)
                result["version"]=env->explicit_step()?env->step_format():env->subquectometres()?36:env->quectometres()?35:env->rontometres()?34:
                    env->yoctometres()?33:env->zeptometres()?32:
                    env->attometres()?31:env->femtometres()?30:
                    env->picometres()?29:env->nanometres()?28:env->micrometres()?27:env->fine()?26:
                    env->seal?25:env->connections?24:env->integrity?23:env->topology?22:env->models?21:env->profiles?20:19;
        }
    }
    return result;
}

Mesh primitive_mesh(const Object& object) {
    try { return make_primitive({object.source, object.dimensions, object.segments, object.rings, object.seamless}); }
    catch (const std::invalid_argument& e) { throw Error("InvalidPrimitive", e.what()); }
}

Object primitive(std::string source, std::string name, vec3 dimensions, vec3 position,
                 unsigned segments = 0, unsigned rings = 0, bool seamless = false) {
    Object object;
    object.name = std::move(name);
    object.source = std::move(source);
    object.position = position;
    object.dimensions = dimensions;
    object.segments = segments;
    object.rings = rings;
    object.seamless = seamless;
    object.mesh = std::make_shared<Mesh>(primitive_mesh(object));
    return object;
}

Object primitive_from(const Json& params) {
    const auto type = params.at("type").get<std::string>();
    return primitive(type, params.value("name", type),
        vector(params.value("dimensions", array(vec3{1})), 0.001f, 10000.f),
        vector(params.value("position", array(vec3{0, 0, 0.5f}))),
        params.value("segments", 0u), params.value("rings", 0u));
}

template<class Visitor>
void for_each_texture_path(Json& document, Visitor visit) {
    const auto resolve = [&](Json& material) {
        if (!material.contains("textures")) return;
        for (auto& file : material.at("textures"))
            if (file.is_string()) visit(file);
    };
    for (auto& object : document.at("objects")) {
        resolve(object.at("material"));
        if (object.contains("extra_materials"))
            for (auto& mat : object.at("extra_materials")) resolve(mat);
        if (object.contains("photos")) for (auto& view : object.at("photos").at("views")) visit(view.at("image"));
    }
}

// load_scene() refuses these values. Refuse them during the edit, while the project can still be saved.
void check_placement(const Object& object) {
    try {
        read_pose(describe_pose(object_pose(object)));
        vector(array(object.array_step));
    } catch (const Error&) {
        throw Error("InvalidPose", "The edit would move, turn or scale " + object.name + " outside the supported range");
    }
    read_group(Json(object.group));
}

Scene load_scene(const Json& data, std::uint64_t& next_id, BinaryReader* file = nullptr) {
    const auto& version = data.at("version");
    if (!version.is_number_integer() || version < 1 || version > WalkEnvelope::latest_scale().format || data.at("units") != "metre" ||
        (version>=16)!=data.contains("walk_layout") ||
        (version>=16 && (version>=17)!=data.at("walk_layout").contains("building")) ||
        (version >= 13) != data.contains("plan"))
        throw Error("UnsupportedProject", "Unsupported project version or unit system");
    Scene next;
    if (version>=16) next.layout=std::make_shared<WalkLayout>(data.at("walk_layout"));
    if (version>=17 && (bool(next.layout->building->envelope)!=(version>=19) ||
        (version>=19 && next.layout->building->envelope->profiles!=(version>=20)) ||
        (version>=20 && bool(next.layout->building->envelope->models)!=(version>=21)) ||
        (version>=19 && next.layout->building->envelope->topology!=(version>=22)) ||
        (version>=19 && next.layout->building->envelope->integrity!=(version>=23)) ||
        (version>=19 && bool(next.layout->building->envelope->connections)!=(version>=24)) ||
        (version>=19 && bool(next.layout->building->envelope->seal)!=(version>=25)) ||
        (version>=19 && next.layout->building->envelope->fine()!=(version>=26)) ||
        (version>=19 && next.layout->building->envelope->micrometres()!=(version>=27)) ||
        (version>=19 && next.layout->building->envelope->nanometres()!=(version>=28)) ||
        (version>=19 && next.layout->building->envelope->picometres()!=(version>=29)) ||
        (version>=19 && next.layout->building->envelope->femtometres()!=(version>=30)) ||
        (version>=19 && next.layout->building->envelope->attometres()!=(version>=31)) ||
        (version>=19 && next.layout->building->envelope->zeptometres()!=(version>=32)) ||
        (version>=19 && next.layout->building->envelope->yoctometres()!=(version>=33)) ||
        (version>=19 && next.layout->building->envelope->rontometres()!=(version>=34)) ||
        (version>=19 && next.layout->building->envelope->quectometres()!=(version>=35)) ||
        (version>=19 && next.layout->building->envelope->subquectometres()!=(version>=36)) ||
        (version>=19 && next.layout->building->envelope->explicit_step()!=(version>=37)) ||
        (version>=37 && next.layout->building->envelope->step_format()!=version)))
        throw Error("InvalidProject","Les parois ne correspondent pas au format du projet.");
    if (version>=17) for (auto& item:next.layout->building->source)
        if (item.at("type")=="level" && item.contains("contours")!=(version>=18))
            throw Error("InvalidProject","Les contours ne correspondent pas au format du projet.");
    if (data.contains("plan")) {
        const auto& plan = data.at("plan");
        cymcp::validate(plan.at("wall_object"), id_schema);
        if (version >= 14) {
            if (plan.at("definition").at("version")!=std::min(15,version.get<int>())-12)
                throw Error("InvalidPlan","Inconsistent plan and project versions");
            Scene generated;
            construct_facility(generated, plan.at("definition"), nullptr,
                plan.at("bindings").get<std::map<std::string,std::uint64_t>>());
            next.plan = generated.plan;
            if (next.plan->object != plan.at("wall_object")) throw Error("InvalidPlan", "Bad plan owner");
        } else next.plan = read_plan(plan.at("definition"), plan.at("wall_object").get<std::uint64_t>());
    }
    if (data.contains("animation")) {
        const auto& range = data.at("animation");
        next.animation.first = animation_integer(range.at("first"), 1, animation_limit);
        next.animation.last = animation_integer(range.at("last"), next.animation.first, animation_limit);
        next.animation.fps = animation_integer(range.at("fps"), 1, 120);
    }
    if (data.contains("lighting")) {
        const auto& lighting = data.at("lighting");
        next.sky = number(lighting.at("sky"), 0, 100);
        const auto& lights = lighting.at("lights");
        if (!lights.is_array() || lights.size() != next.lights.size())
            throw Error("InvalidProject", "Invalid lighting document");
        for (std::size_t i = 0; i < lights.size(); ++i) next.lights[i] = read_light(lights[i]);
    }
    const auto& objects = data.at("objects");
    if (!objects.is_array() || objects.size() > max_objects)
        throw Error("InvalidProject", "Invalid or oversized object list");
    if (data.contains("connections")) {
        if (!data.at("connections").is_array()) throw Error("Connection","Expected a connection list");
        next.connections=data.at("connections").get<std::vector<Json>>();
    }
    for (const auto& entry : objects) {
        Object object;
        const auto source = entry.at("source").get<std::string>();
        const auto name = entry.at("name").get<std::string>();
        // The size of a stored mesh is informative. A primitive is built from it.
        const bool stored = source == "mesh" || source == "cad" || source == "bim" || source == "graph";
        const auto dimensions = glm::clamp(vector(entry.at("dimensions"), stored ? -1e30f : .001f, stored ? 1e30f : 10000.f), .001f, 10000.f);
        const auto position = vector(entry.at("position"));
        if (entry.contains("design"))
            object.design = std::make_shared<Json>(entry.at("design"));
        if (stored) {
            object.name = name;
            object.source = source;
            object.dimensions = dimensions;
            object.position = position;
            if (entry.contains("lod_of")) {
                cymcp::validate(entry.at("lod_of"),id_schema);
                object.lod_of=entry.at("lod_of").get<std::uint64_t>();
                object.lod_distance=number(entry.at("lod_distance"),.0001f,4000000.f);
            }
            if (entry.contains("instance_of")) {
                cymcp::validate(entry.at("instance_of"),id_schema);
                if (source!="mesh" || entry.contains("mesh") || entry.contains("sculpt_levels") || entry.contains("face_materials") ||
                    entry.contains("rig") || entry.contains("modifiers") || entry.contains("decal") || object.design)
                    throw Error("InstanceSource","Linked placements cannot own geometry");
                object.instance_of=entry.at("instance_of").get<std::uint64_t>();
                object.mesh=std::make_shared<Mesh>();
            } else if (source == "graph") {
                if (!object.design) throw Error("InvalidProject", "Graph is missing");
                object.mesh = evaluate_graph(*object.design);
            } else if (entry.contains("decal") && entry.at("decal").at("mode")=="projected") {
                object.mesh=std::make_shared<Mesh>();
            } else if (entry.contains("sculpt_levels") && source == "mesh") {
                const auto& levels = entry.at("sculpt_levels");
                const auto& index = entry.at("sculpt_level");
                if (!levels.is_array() || levels.empty() || levels.size() > 8 ||
                    !index.is_number_integer() || index.get<std::uint64_t>() >= levels.size())
                    throw Error("InvalidProject", "Invalid sculpt levels");
                for (const auto& level : levels) object.sculpt_levels.push_back(read_mesh(level, file, true));
                object.sculpt_level = index.get<std::size_t>();
                object.mesh = object.sculpt_levels[object.sculpt_level];
            } else {
                object.mesh = read_mesh(entry.at("mesh"), file, true);
            }
        } else {
            const auto detail = [&](const char* key) {
                const auto value = entry.value(key, Json(0));
                if (!value.is_number_integer() || value.get<std::int64_t>() < 0 || value.get<std::int64_t>() > primitive_detail_limit)
                    throw Error("InvalidProject", "Invalid primitive detail");
                return value.get<unsigned>();
            };
            // Skins, morphs and soft bodies saved before version 11 index the older vertex layout.
            const bool legacy = data.at("version") < 11 && (entry.contains("rig") || entry.contains("morphs") ||
                                                           entry.contains("physics_body"));
            object = primitive(source, name, dimensions, position, detail("segments"), detail("rings"),
                (source == "sphere" || source == "knot") && (legacy || entry.value("seamless", false)));
        }
        if (entry.contains("support")) object.support = read_support(entry.at("support"));
        if (entry.contains("group")) object.group = read_group(entry.at("group"));
        read_layer_names(object, entry);
        cymcp::validate(entry.at("id"), id_schema);
        object.id = entry.at("id").get<std::uint64_t>();
        object.visible = entry.value("visible", true);
        if (entry.contains("decal")) {
            const auto& spec=entry.at("decal");
            object.decal=Decal{};
            if (spec.at("mode")=="projected") {
                if (source!="mesh") throw Error("InvalidDecal","Invalid projector type");
                cymcp::validate(spec.at("target"),id_schema);
                object.decal->target=spec.at("target").get<std::uint64_t>();
            } else if (spec.at("mode")!="mesh") throw Error("InvalidDecal","Unsupported decal mode");
            read_decal_fields(*object.decal,spec);
        }
        if (std::ranges::find(next.objects, object.id, &Object::id) != next.objects.end())
            throw Error("InvalidProject", "Duplicate object ID");
        const auto& count = entry.at("array_count");
        if (!count.is_number_integer() || count.get<std::uint64_t>() < 1 ||
            count.get<std::uint64_t>() > 32)
            throw Error("InvalidProject", "Invalid repetition count");
        object.array_count = count.get<std::uint32_t>();
        object.array_step = vector(entry.at("array_step"));
        object.material = read_material(entry.at("material"));
        if (entry.contains("extra_materials")) {
            if (!entry.at("extra_materials").is_array()) throw Error("InvalidMaterial", "Expected a slot list");
            for (const auto& value : entry.at("extra_materials")) object.extra_materials.push_back(read_material(value));
        }
        if (entry.contains("face_materials") && !entry.contains("mesh") && object.sculpt_levels.empty()) {
            auto mesh = std::make_shared<Mesh>(*object.mesh);
            read_face_materials(*mesh, entry.at("face_materials"));
            object.mesh = std::move(mesh);
        }
        import_sockets(object, entry);
        validate_slots(object);
        if (entry.contains("physics_body")) {
            const auto& body = entry.at("physics_body");
            cymcp::validate(body, physics_body_schema());
            if (body.at("kind") != "none") object.body = std::make_shared<Json>(body);
        }
        set_object_pose(object, read_pose(entry, object_pose(object)));
        if (object.design && (!next.plan || (next.plan->object != object.id &&
            !(next.plan->facility && next.plan->facility->station && object.design->contains("component") &&
              next.plan->facility->ids.contains(object.design->at("component").get<std::string>())))) &&
            (object.rotation != vec3(0) || object.scale != vec3(1)))
            throw Error("InvalidProject", "A procedural or engineering design must be baked before rotating or scaling");
        if (entry.contains("keyframes")) {
            if (object.design) throw Error("InvalidProject", "Bake a design before attaching an animation track");
            object.keys = read_track(entry.at("keyframes"));
        }
        if (entry.contains("rig")) {
            if (object.design) throw Error("InvalidProject", "Bake a design before attaching an armature");
            object.rig = read_rig(entry.at("rig"), object.mesh->vertices.size(), file);
        }
        read_morphs(object, entry, file);
        read_zones(object, entry, file);
        if (entry.contains("photos")) object.photos = std::make_shared<const PhotoSet>(read_photos(entry.at("photos"), object.mesh->vertices.size()));
        if (entry.contains("modifiers")) {
            if (object.design) throw Error("InvalidProject", "Bake the design before adding mesh modifiers");
            object.modifiers = read_modifier_stack(entry.at("modifiers"));
        }
        refresh_modifiers(object);
        if (!object.instance_of) {
            update_pose_mesh(object);
            refresh_wear(object);
        }
        next_id = std::max(next_id, object.id + 1);
        // A new object must not become the target of a support whose own target is gone.
        if (object.support) next_id = std::max(next_id, object.support->target + 1);
        next.objects.push_back(std::move(object));
    }
    for (auto& obj:next.objects) if (obj.instance_of) {
        share_geometry(obj,instance_source(next,obj.instance_of));
        update_pose_mesh(obj);
        refresh_wear(obj);
    }
    for (auto& obj:next.objects) if (obj.lod_of) {
        const auto& base=instance_source(next,obj.lod_of);
        if (!is_static_level(obj,base)) detach_level(obj);
    }
    if (!next.connections.empty()) check_connections(next);
    refresh_projectors(next);
    const auto& selected = data.at("selected");
    if (!selected.is_number_integer())
        throw Error("InvalidProject", "Selected object ID must be an integer");
    if (selected != 0) cymcp::validate(selected, id_schema);
    next.selected = selected.get<std::uint64_t>();
    if (next.selected && std::ranges::find(next.objects, next.selected, &Object::id) == next.objects.end())
        throw Error("InvalidProject", "Selected object is missing");
    check_plan_binding(next);
    if (data.contains("physics")) next.physics = read_physics_cache(next, data.at("physics"));
    if (data.contains("retopology")) next.retopology = read_retopology(data.at("retopology"), next.objects);
    return next;
}

template<class Document>
auto& find_object(Document& scene, const Json& params) {
    const auto id = params.at("id").get<std::uint64_t>();
    const auto found = std::ranges::find(scene.objects, id, &Object::id);
    if (found == scene.objects.end()) throw Error("ObjectNotFound", "Object does not exist");
    return *found;
}

Object duplicate_object(const Scene& scene, const Object& source, bool linked, vec3 offset) {
    if (source.design) throw Error("InvalidOperation", "Bake the design to a mesh before duplicating it");
    auto copy = source;
    copy.material.link.reset();
    for (auto& m : copy.extra_materials) m.link.reset();
    copy.id = 0; // A linked copy compares its ID with the source, which cannot be zero.
    copy.lod_of = 0;
    copy.lod_distance = 0;
    copy.support.reset();
    if (linked) {
        const auto& root = instance_source(scene, source.instance_of ? source.instance_of : source.id);
        copy.modifiers.reset();
        copy.modifier_mesh.reset();
        share_geometry(copy, root);
    } else copy.instance_of = 0;
    copy.position = vector(array(copy.position + offset));
    if (copy.keys) {
        auto keys = std::make_shared<std::vector<TransformKey>>(*copy.keys);
        for (auto& key : *keys) key.pose.position = vector(array(key.pose.position + offset));
        copy.keys = std::move(keys);
    }
    copy.body.reset();
    return copy;
}

void remove_objects(Scene& scene, const std::set<std::uint64_t>& ids) {
    std::erase_if(scene.connections, [&](const auto& link) {
        return ids.contains(link[0][0].template get<std::uint64_t>()) || ids.contains(link[1][0].template get<std::uint64_t>());
    });
    std::erase_if(scene.objects, [&](const Object& object) {
        return ids.contains(object.id) || (object.decal && ids.contains(object.decal->target));
    });
    if (std::ranges::find(scene.objects, scene.selected, &Object::id) == scene.objects.end()) scene.selected = 0;
    if (scene.retopology && ids.contains(scene.retopology->target)) scene.retopology.reset();
}

void push_history(std::vector<Scene>& history, const Scene& scene) {
    if (history.size() == max_history) history.erase(history.begin());
    history.push_back(scene);
}

bool same_drawables(const Scene& first, const Scene& second) {
    return std::ranges::equal(first.objects, second.objects, [](const Object& a, const Object& b) {
        return a.decal == b.decal && a.visible == b.visible && a.mesh == b.mesh && a.morph_mesh == b.morph_mesh && a.modifier_mesh == b.modifier_mesh && a.position == b.position &&
            a.rotation == b.rotation && a.scale == b.scale &&
            a.array_step == b.array_step &&
            a.array_count == b.array_count && a.extra_materials == b.extra_materials && a.material.color == b.material.color &&
            a.material.roughness == b.material.roughness && a.material.metallic == b.material.metallic &&
            a.material.coating == b.material.coating && a.material.textures == b.material.textures &&
            a.material.parallax == b.material.parallax && a.material.shaderixel == b.material.shaderixel;
    });
}

bool same_document(const Scene& first, const Scene& second) {
    return first.layout==second.layout && first.plan == second.plan && first.connections==second.connections && first.physics == second.physics && first.retopology == second.retopology &&
        first.animation == second.animation && first.sky == second.sky && first.lights == second.lights &&
        std::ranges::equal(first.objects, second.objects, [](const Object& a, const Object& b) {
            return a.group==b.group && a.layer_names==b.layer_names && a.support==b.support && a.segments==b.segments && a.rings==b.rings && a.seamless==b.seamless && a.material.gltf==b.material.gltf && a.lod_of==b.lod_of && a.lod_distance==b.lod_distance && a.instance_of==b.instance_of && a.sockets == b.sockets && a.id == b.id && a.name == b.name && a.source == b.source && a.design == b.design &&
                a.dimensions == b.dimensions && a.sculpt_levels == b.sculpt_levels &&
                a.sculpt_level == b.sculpt_level && a.material.name == b.material.name && a.material.texture_files == b.material.texture_files &&
                a.material.paint == b.material.paint && a.body == b.body && a.keys == b.keys && a.rig == b.rig &&
                a.morphs == b.morphs && a.zones == b.zones && a.photos == b.photos && a.morph_edit == b.morph_edit && a.modifiers == b.modifiers;
        });
}

std::filesystem::path blender_executable() {
    return find_blender();
}

std::vector<Object> import_blender(const std::filesystem::path& resources, const std::filesystem::path& images,
                                   const Json& params, const cymcp::CallContext& context, Json& warnings) {
    const auto executable = blender_executable();
    if (executable.empty())
        throw Error("BlenderNotFound", "Add Blender to PATH or set MESHSHADE_BLENDER");
    const auto source = std::filesystem::absolute(path_of(params.at("path")));
    if (!std::filesystem::is_regular_file(source))
        throw Error("ReadError", "Cannot open the Blender project");
    const auto data = run_worker(resources, "blender_tools.py",
        {{"action", "import"}, {"path", cymcp::path_utf8(source)}, {"animation", false},
         {"image_directory", cymcp::path_utf8(images)}}, context, executable);
    const auto& entries = data.at("objects");
    check_import_count(entries, 0);
    warnings = data.value("warnings", Json::array());
    std::vector<Object> objects;
    for (const auto& entry : entries) objects.push_back(imported_mesh(entry, "mesh"));
    return objects;
}

#include "session_document.inl"
#include "session_framing.inl"
#include "session_photo.inl"

void prepare_render_document(Scene& document) {
    document.physics.reset();
    for (auto& object : document.objects) {
        object.keys.reset();
        object.rig.reset();
        object.modifier_rig.reset();
        object.zones.clear();
        if (object.deformed_mesh) {
            object.mesh = std::move(object.deformed_mesh);
            object.morphs.clear();
            object.morph_mesh.reset();
            object.morph_edit.clear();
            object.modifiers.reset();
            object.modifier_mesh.reset();
            object.sculpt_levels.clear();
            object.source = "mesh";
        }
    }
}

} // namespace

Session::Session(std::filesystem::path resources, bool control_mcp_operations)
    : resources_(std::move(resources)),
      tools_(control_mcp_operations ? cymcp::Policy([this](const cymcp::CallContext& context,
                                                          const std::string& name, const Json&) {
          if (context.principal != controlled_mcp_principal) return cymcp::Decision::allow;
          const auto description = tools_.describe(name);
          return description.at("annotations").at("readOnlyHint").get<bool>()
              ? cymcp::Decision::allow : cymcp::Decision::deny;
      }) : cymcp::Policy::allow_all()) {
    register_tools();
    register_engineering();
    register_modeling();
    register_modifiers();
    register_retopology();
    register_paint();
    register_physics();
    register_animation();
    register_rig();
    register_character();
    register_photo();
    register_face();
    register_face_bake();
    register_unreal_update();
    register_shapes();
    register_plugins();
}

std::shared_ptr<TextureImage> Session::cyveyl_frame(Scene document, const ViewportState& view,
        int width, int height, int frames, const cymcp::Cancellation& cancellation) const {
    if (!cyveyl_) throw Error("RenderMode","The Cyveyl worker is unavailable");
    cymcp::PrivateFile output("viewport.rgba","");
    Json settings{{"path",cymcp::path_utf8(output.path())},{"viewport",true},{"mode","cyveyl_rt"},
                  {"samples",frames},{"bounces",2},{"denoise",true},{"width",width},{"height",height},
                  {"view",{{"target",array(view.target)},{"yaw",view.yaw},{"pitch",view.pitch},{"distance",view.distance}}}};
    Json key=Json::array({"viewport",document.document_stamp,document.content_revision,document.display_revision,
                          view.animation_frame,view.physics_frame,view.workspace});
    prepare_render_document(document);
    cymcp::CallContext context;
    context.cancellation=cancellation;
    cyveyl_(std::move(settings),key,[&]{return describe(document,true);},context);
    cancellation.check();
    auto image=std::make_shared<TextureImage>();
    image->width=width;
    image->height=height;
    image->rgba.resize(std::size_t(width)*height*4);
    std::ifstream input(output.path(),std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(image->rgba.data()),image->rgba.size()))
        throw Error("RenderFailed","Incomplete Cyveyl viewport frame");
    return image;
}

Scene Session::snapshot() const {
    std::lock_guard lock(mutex_);
    return scene_;
}

ViewportState Session::viewport() const {
    std::lock_guard lock(mutex_);
    return viewport_;
}

std::shared_ptr<const MeshSurface> Session::surface_for(const Object& object) const {
    const auto mesh = modified_mesh(object);
    {
        std::lock_guard lock(surface_mutex_);
        if (surface_ && surface_->mesh() == mesh) return surface_;
    }
    auto surface = std::make_shared<MeshSurface>(mesh);
    std::lock_guard lock(surface_mutex_);
    if (surface_ && surface_->mesh() == mesh) return surface_;
    surface_ = surface;
    return surface;
}

std::shared_ptr<const DeformationIndex> Session::deformation_index(const std::shared_ptr<const Mesh>& mesh) const {
    std::shared_ptr<const DeformationIndex> previous;
    {
        std::lock_guard lock(surface_mutex_);
        previous = deformation_;
    }
    if (previous && previous->mesh() == mesh) return previous;
    auto index = std::make_shared<DeformationIndex>(mesh, previous.get());
    std::lock_guard lock(surface_mutex_);
    deformation_ = index;
    return index;
}

std::uint64_t Session::document_stamp() const {
    std::lock_guard lock(mutex_);
    return scene_.document_stamp;
}

std::uint64_t Session::revision() const {
    std::lock_guard lock(mutex_);
    return scene_.revision;
}

DocumentFile Session::document_file() const {
    std::lock_guard lock(mutex_);
    return document_file_;
}

void Session::set_document_file(std::filesystem::path path, std::optional<std::uint64_t> saved_stamp) {
    std::lock_guard lock(mutex_);
    document_file_ = {std::move(path), saved_stamp.value_or(std::numeric_limits<std::uint64_t>::max()),
                      document_file_.generation + 1, document_file_.document};
}

void Session::protect_unsaved_changes(bool enabled) {
    std::lock_guard lock(mutex_);
    protect_unsaved_ = enabled;
}

void Session::check_replacement(const Json& params) const {
    if (!protect_unsaved_ || params.value("discard_changes", false) ||
        scene_.document_stamp == document_file_.saved_stamp) return;
    const auto name = document_file_.path.empty() ? std::string("The untitled scene open in the editor") :
        cymcp::path_utf8(document_file_.path.filename());
    throw Error("UnsavedChanges", name + " has unsaved changes. Call scene.save first, or pass discard_changes=true "
                                         "to lose them");
}

std::uint64_t Session::save_copy(const std::filesystem::path& path) const {
    Scene scene;
    ViewportState view;
    {
        std::lock_guard lock(mutex_);
        scene = scene_;
        view = viewport_;
    }
    return write_document(scene, view, path, false);
}

std::uint64_t Session::write_document(const Scene& scene, const ViewportState& view,
                                      const std::filesystem::path& path, bool bundle_textures,
                                      std::optional<bool> binary) const {
    std::shared_ptr<cymcp::PrivateFile> assets;
    {
        std::lock_guard lock(mutex_);
        assets = exchange_assets_;
    }
    ProjectArrays arrays(path, binary.value_or(array_bytes(scene) >= binary_threshold));
    auto document = describe(scene, true, arrays.file());
    document["view"] = describe_view(view);
    for_each_texture_path(document, [&](Json& file) {
        const auto source = path_of(file);
        const auto folder=source.parent_path();
        const bool bundle=bundle_textures ||
            folder.parent_path().parent_path().filename()==".meshshade-ai" ||
            (cymcp::path_utf8(folder.filename()).starts_with("uv-") && folder.filename().native().size()==35);
        if (bundle || (assets && source.parent_path() == assets->path().parent_path()) ||
            (folder.extension() == ".assets" && source.stem().native().size() == 64)) {
            auto directory = path;
            directory.replace_extension(".assets");
            std::filesystem::create_directories(directory);
            const auto dest = directory / (bundle ? path_of(cymcp::sha256_file(source)) += source.extension() : source.filename());
            if (source != dest && !std::filesystem::copy_file(source, dest, std::filesystem::copy_options::skip_existing)
                && cymcp::sha256_file(dest) != dest.stem().string())
                throw Error("TextureWrite", "A different image already exists at " + cymcp::path_utf8(dest));
            file = cymcp::path_utf8(dest);
        }
        const auto rel = path_of(file).lexically_relative(path.parent_path());
        if (!rel.empty() && *rel.begin() != "..") {
            const auto wire = rel.generic_u8string();
            file = std::string(wire.begin(), wire.end());
        }
    });
    arrays.save(document);
    return scene.document_stamp;
}

void ToolRegistry::add(cymcp::Operation operation) {
    describe_parameters(operation.name, operation.input_schema);
    if (!operation.schema_validation) {
        static const auto checks = std::make_shared<const cymcp::SchemaValidation>(cymcp::SchemaValidation{cymcp::check_schema,
            [](const Json& value, const Json& schema) {
                try {
                    cymcp::validate(value, schema);
                } catch (const Error& error) {
                    if (error.code != "InvalidParameters") throw;
                    throw Error(error.code, explain_rejection(error.what(), value, schema), error.provider_code);
                }
            }});
        operation.schema_validation = checks;
    }
    operation.handler = [handler = std::move(operation.handler)](const Json& params, const cymcp::CallContext& context) {
        try {
            return handler(params, context);
        } catch (const Error& e) {
            auto text = to_utf8(e.what());
            if (text == e.what()) throw;
            throw Error(e.code, std::move(text), e.provider_code);
        } catch (const Json::exception&) {
            throw;
        } catch (const std::filesystem::filesystem_error& e) {
            throw Error("FileError", to_utf8(e.what()));
        } catch (const std::exception& e) {
            throw Error("InvalidRequest", to_utf8(e.what()));
        }
    };
    Registry::add(std::move(operation));
}

void Session::register_extension(cymcp::Operation operation) {
    tools_.add(std::move(operation));
}

void Session::commit(Scene next) {
    prepare(scene_, next);
    finish(std::move(next));
}

LevelPaint level_paint(const Object& object) {
    return {object.rig ? object.rig->skin : nullptr, object.zones, object.photos};
}

// Going down a level and back up must not blur what was painted on the fine one.
// The paint of a level comes back as long as nothing was repainted on the levels visited since.
bool recall_level(const Object& old, Object& object) {
    auto& kept = object.level_paint;
    const auto now = level_paint(old);
    if (const auto left = kept.find(old.sculpt_level); left != kept.end() && left->second != now) kept.clear();
    kept.insert_or_assign(old.sculpt_level, now);
    const auto found = kept.find(object.sculpt_level);
    if (found == kept.end()) return false;
    const auto& paint = found->second;
    if (bool(paint.skin) != bool(now.skin) || (paint.skin && paint.skin->size() != object.mesh->vertices.size())) return false;
    if (paint.skin) {
        auto rig = std::make_shared<Rig>(*object.rig);
        std::set<BoneId> bones;
        for (const auto& bone : rig->bones) bones.insert(bone.id);
        for (const auto& weights : *paint.skin) for (const auto& influence : weights)
            if (influence.weight > 0 && !bones.contains(influence.bone)) return false;
        rig->skin = paint.skin;
        object.rig = std::move(rig);
    }
    object.zones = paint.zones;
    object.photos = paint.photos;
    return true;
}

void Session::prepare(const Scene& base, Scene& next) {
    check_plan_binding(next, &base);
    for (const auto& object : next.objects) {
        const auto old = std::ranges::find(base.objects, object.id, &Object::id);
        if (old == base.objects.end() || object_pose(*old) != object_pose(object) || old->array_step != object.array_step ||
            old->group != object.group) check_placement(object);
    }
    // Evaluate owners first, independently of object list order.
    for (auto& object : next.objects) {
        if (object.instance_of) continue;
        const auto old = std::ranges::find(base.objects, object.id, &Object::id);
        if (!object.morphs.empty() && old != base.objects.end() && old->mesh != object.mesh &&
            !same_topology(*old->mesh, *object.mesh))
            throw Error("MorphTopology", "Remove morph targets before changing indexed topology");
        const bool level_changed = old != base.objects.end() && object.sculpt_level != old->sculpt_level &&
            object.sculpt_levels == old->sculpt_levels && level_paint(*old) == level_paint(object);
        const bool recalled = level_changed && recall_level(*old, object);
        if (!recalled && object.rig && object.rig->skin && old != base.objects.end() && old->rig && old->mesh != object.mesh &&
            old->rig->skin == object.rig->skin && (old->mesh->vertices.size() != object.mesh->vertices.size() ||
                                              old->mesh->indices != object.mesh->indices)) {
            auto rig = std::make_shared<Rig>(*object.rig);
            rig->skin = std::make_shared<std::vector<SkinWeights>>(transfer_skin(*old->mesh, *object.mesh, *rig->skin, {rig->max_influences}));
            object.rig = std::move(rig);
        }
        if (!recalled && !object.zones.empty() && old != base.objects.end() && old->mesh != object.mesh && old->zones == object.zones &&
            (old->mesh->vertices.size() != object.mesh->vertices.size() || old->mesh->indices != object.mesh->indices))
            object.zones = transfer_zones(*old->mesh, *object.mesh, object.zones);
        if (!recalled && object.photos && old != base.objects.end() && old->mesh != object.mesh && old->photos == object.photos &&
            (old->mesh->vertices.size() != object.mesh->vertices.size() || old->mesh->indices != object.mesh->indices))
            object.photos = std::make_shared<const PhotoSet>(transfer_photos(*old->mesh, *object.mesh, *object.photos));
        if (level_changed && !recalled) object.level_paint.insert_or_assign(object.sculpt_level, level_paint(object));
        if (old == base.objects.end() || old->mesh != object.mesh || old->modifiers != object.modifiers ||
            old->morphs != object.morphs || old->morph_edit != object.morph_edit ||
            (object.modifiers && old->rig != object.rig))
            refresh_modifiers(object, old == base.objects.end() ? nullptr : &*old);
        if (object.rotation == vec3(0) && object.scale == vec3(1)) {
            object.pose_mesh.reset();
            refresh_wear(object);
            continue;
        }
        if (!object.pose_mesh || old == base.objects.end() || old->mesh != object.mesh ||
            old->morph_mesh != object.morph_mesh || old->modifier_mesh != object.modifier_mesh ||
            old->rotation != object.rotation || old->scale != object.scale)
            update_pose_mesh(object);
        refresh_wear(object);
    }
    for (auto& obj:next.objects) if (obj.instance_of) {
        const auto old=std::ranges::find(base.objects,obj.id,&Object::id);
        if (old!=base.objects.end() && (old->mesh!=obj.mesh || old->sockets!=obj.sockets ||
            old->source!=obj.source || old->dimensions!=obj.dimensions))
            throw Error("LinkedGeometry","Edit the source or call object.detach first");
        const auto& root=instance_source(next,obj.instance_of);
        // A slot added to the source after linking also appears on its instances.
        if (old!=base.objects.end() && old->mesh!=modified_mesh(root))
            while (obj.material_count()<root.material_count()) {
                obj.extra_materials.push_back(root.material_at(obj.material_count()));
                obj.extra_materials.back().link.reset();
            }
        share_geometry(obj,root);
        if (old==base.objects.end() || old->mesh!=obj.mesh || old->rotation!=obj.rotation || old->scale!=obj.scale)
            update_pose_mesh(obj);
        refresh_wear(obj);
    }
    // An edited base invalidates old static levels, which remain available as independent meshes.
    for (auto& obj:next.objects) if (obj.lod_of) {
        const auto before=std::ranges::find(base.objects,obj.lod_of,&Object::id);
        const auto after=std::ranges::find(next.objects,obj.lod_of,&Object::id);
        if (after==next.objects.end() || !is_static_level(obj,*after) || (before!=base.objects.end() &&
            modified_mesh(*before)!=modified_mesh(*after))) detach_level(obj);
    }
    refresh_projectors(next,&base);
    if (next.physics && next.physics == base.physics && !same_physics_inputs(base, next)) next.physics.reset();
}

void Session::finish(Scene next) {
    if (!next.physics) viewport_.physics_frame = 0;
    next.revision = scene_.revision + 1;
    const bool same_geometry = same_drawables(scene_, next);
    next.content_revision = scene_.content_revision + (same_geometry ? 0 : 1);
    next.document_stamp = same_geometry && same_document(scene_, next) ? scene_.document_stamp : next_document_stamp_++;
    push_history(undo_, scene_);
    redo_.clear();
    scene_ = std::move(next);
}

bool Session::publish(const Scene& base, Scene next) {
    std::lock_guard lock(mutex_);
    if (scene_.revision != base.revision) {
        if (scene_.document_stamp != base.document_stamp || scene_.content_revision != base.content_revision) return false;
        // Only the selection moved while the edit ran.
        if (next.selected == base.selected && std::ranges::find(next.objects, scene_.selected, &Object::id) != next.objects.end())
            next.selected = scene_.selected;
    }
    finish(std::move(next));
    return true;
}

template<class Apply>
Json Session::transact(const Json& params, const cymcp::CallContext& context, const Apply& apply) {
    std::lock_guard serial(edit_mutex_);
    for (int attempt = 0; attempt < 4; ++attempt) {
        const Scene base = snapshot();
        Scene next = base;
        Json result;
        if constexpr (std::is_invocable_v<const Apply&, Scene&, const Json&, const cymcp::CallContext&>)
            result = apply(next, params, context);
        else result = apply(next, params);
        prepare(base, next);
        // The handler described its object before modifiers, poses and links were evaluated.
        if (result.is_object() && result.contains("id") && result.contains("source") && result.contains("material")) {
            const auto id = result.at("id").template get<std::uint64_t>();
            const auto found = std::ranges::find(next.objects, id, &Object::id);
            if (found != next.objects.end()) {
                auto fresh = describe(*found);
                for (const auto& [key, value] : result.items()) if (!fresh.contains(key)) fresh[key] = value;
                result = std::move(fresh);
            }
        }
        if (publish(base, std::move(next))) return result;
        context.cancellation.check();
    }
    throw Error("SceneChanged", "The scene kept changing during this edit. Try again");
}

bool Session::has_links() const {
    std::lock_guard lock(mutex_);
    if (!unreal_live_.empty() && unreal_stamp_ != scene_.document_stamp) return true;
    for (const auto& obj : scene_.objects)
        for (std::size_t i = 0; i < obj.material_count(); ++i)
            if (obj.material_at(i).link) return true;
    return false;
}

std::filesystem::path Session::unreal_link() const {
    std::lock_guard lock(mutex_);
    return unreal_live_;
}

Json Session::sync_links(bool debounce) {
    std::lock_guard serial(sync_mutex_);
    auto scene = snapshot();
    struct Update {
        std::uint64_t id;
        std::size_t slot;
        Material material;
        ShaderixelLink::Files stamps;
    };
    std::vector<Update> updates;
    Json errors = Json::array();
    for (const auto& object : scene.objects) {
        for (std::size_t slot = 0; slot < object.material_count(); ++slot) {
            auto mat = object.material_at(slot);
            if (!mat.link) continue;
            auto& link = *mat.link;
            try {
                const auto current = source_stamps(link.source, *mat.texture_files);
                if (current == link.loaded) { link.pending = {}; continue; }
                if (debounce && link.pending != current) { link.pending = current; continue; }
                if (current[0] != link.loaded[0])
                    apply_coating(mat, {{"parameters", sxl_parameters(link.source)}});
                // A changed PNG must not reset locally edited sliders.
                if (!std::equal(current.begin() + 1, current.end(), link.loaded.begin() + 1))
                    mat.unpainted_textures = load_textures(*mat.texture_files);
                if (source_stamps(link.source, *mat.texture_files) != current) continue;
                compose_paint(mat);
                updates.push_back({object.id, slot, std::move(mat), current});
            } catch (const std::exception& e) {
                errors.push_back(object.name + " / " + std::to_string(slot) + " - " + to_utf8(e.what()));
            }
        }
    }
    std::lock_guard lock(mutex_);
    if (!updates.empty()) {
        // Never overwrite edits, an unlink or an open operation made while PNGs decoded.
        Scene next = scene_;
        bool changed = false;
        for (const auto& update : updates) {
            auto found = std::ranges::find(next.objects, update.id, &Object::id);
            if (found == next.objects.end() || update.slot >= found->material_count()) continue;
            auto& dest = found->material_at(update.slot);
            const auto before = std::ranges::find(scene.objects, update.id, &Object::id);
            if (dest != before->material_at(update.slot)) continue;
            dest = update.material;
            changed = true;
        }
        if (changed) {
            commit(std::move(next));
            for (const auto& update : updates) {
                const auto found = std::ranges::find(scene_.objects, update.id, &Object::id);
                if (found != scene_.objects.end() && update.slot < found->material_count() &&
                    found->material_at(update.slot) == update.material)
                    update.material.link->loaded = update.stamps;
            }
        }
    }
    bool published = false;
    if (!unreal_live_.empty() && unreal_stamp_ != scene_.document_stamp) {
        const auto result = export_instances(scene_, unreal_live_, true);
        published = !result.value("unchanged", false);
        unreal_stamp_ = scene_.document_stamp;
    }
    return {{"updated", updates.size()}, {"unreal", published}, {"errors", std::move(errors)}};
}

void Session::register_tools() {
    auto add = [&](const char* name, const char* description, bool read_only, Json properties,
                   std::vector<std::string> required, auto handler) {
        tools_.add({name, description,
                    {{"type", "object"}, {"properties", std::move(properties)},
                     {"required", std::move(required)}, {"additionalProperties", false}},
                    {{"type", "object"}}, read_only, std::move(handler), {}});
    };
    auto change = [&](const char* name, const char* description, Json properties,
                      std::vector<std::string> required, auto apply) {
        add(name, description, false, std::move(properties), std::move(required),
            [this, apply = std::move(apply)](const Json& params, const cymcp::CallContext& context) {
                return transact(params, context, apply);
            });
    };

    add("scene.exchange_info", "Check the Blender executable used for mesh import and export before a batch.",
        true, empty, {}, [](const Json&, const auto&) {
            const auto path = blender_executable();
            std::error_code ec;
            return Json{{"blender", cymcp::path_utf8(path)}, {"available", std::filesystem::is_regular_file(path, ec)},
                        {"configure", "MESHSHADE_BLENDER"}};
        });
    add("scene.sync_links", "Refresh changed linked SXL parameters, shared PNGs and the live Unreal manifest.",
        false, empty, {}, [this](const Json&, const auto&) { return sync_links(false); });
    add("scene.stop_unreal", "Disconnect live instance export for this editor session.",
        false, empty, {}, [this](const Json&, const auto&) {
            std::lock_guard lock(mutex_);
            unreal_live_.clear();
            return Json{{"disconnected", true}};
        });
    add("scene.inspect", "List scene objects, source geometry, material and selection.", true, empty, {},
        [this](const Json&, const auto&) {
            const auto scene = snapshot();
            auto result = describe(scene);
            result["content_revision"] = scene.content_revision;
            result["document_stamp"] = scene.document_stamp;
            return result;
        });
    add("view.inspect", "Read the camera, workspace and preview mode.", true, empty, {},
        [this](const Json&, const auto&) { return describe_view(viewport()); });
    add("view.set", "Set camera orbit in radians and metres, or switch Vulkan preview mode.", false,
        {{"target", vec_schema(-4000000, 4000000)}, {"yaw", numeric(-100000, 100000)},
         {"pitch", numeric(-1.53f, 1.53f)}, {"distance", numeric(closest_view, farthest_view)},
         {"path_preview", {{"type", "boolean"}}}, {"cyveyl_preview", {{"type", "boolean"}}},
         {"photo", {{"type", {"object", "null"}}, {"required", {"id", "view"}}, {"additionalProperties", false}, {"properties",
             {{"id", id_schema}, {"view", photo_name_schema}, {"mode", photo_modes}, {"opacity", numeric(0, 1)}, {"zoom", numeric(1, 64)},
              {"centre", pixel_schema}}}}},
         {"workspace", {{"enum", {"model", "sculpt", "cad", "architecture", "graph", "paint", "physics", "animation", "retopo"}}}},
         {"physics_frame", {{"type", "integer"}, {"minimum", 0}, {"maximum", physics_max_frames}}},
         {"paint_layout", {{"enum", {"model", "split", "uv"}}}},
         {"animation_frame", {{"type", "integer"}, {"minimum", 0}, {"maximum", animation_limit}}},
         {"animation_panel", {{"enum", {"keys", "rig"}}}}, {"model_panel", {{"enum", {"tools", "modifiers"}}}}}, {},
        [this](const Json& params, const auto&) {
            std::lock_guard lock(mutex_);
            auto candidate = apply_view(viewport_, params);
            if (candidate.physics_frame && (!scene_.physics || candidate.physics_frame > scene_.physics->frames))
                throw Error("PhysicsFrame", "The requested frame is not in a simulation cache");
            viewport_ = std::move(candidate);
            return Json{{"updated", true}};
        });
    const auto render_executable = resources_.parent_path() /
#ifdef _WIN32
                                   "meshshade.exe";
#else
                                   "meshshade";
#endif
    Json render_modes = Json::array({"path", "raster"});
    CyveylRender render_cyveyl;
#ifdef MESHSHADE_HAS_CYVEYL
    if (const auto cyveyl = cyveyl_worker(resources_); !cyveyl.empty()) {
        cyveyl_ = render_cyveyl = make_cyveyl_render(std::filesystem::absolute(cyveyl));
        render_modes.push_back("cyveyl_rt");
        render_modes.push_back("cyveyl_pt");
    }
#endif
    if (!resources_.empty() && std::filesystem::is_regular_file(render_executable)) {
        Json render_fields = {{"path", path_schema}, {"width", {{"type", "integer"}, {"minimum", 64}, {"maximum", 4096}}},
             {"height", {{"type", "integer"}, {"minimum", 64}, {"maximum", 4096}}},
             {"samples", {{"type", "integer"}, {"minimum", 1}, {"maximum", 64}}},
             {"mode", {{"enum", render_modes}}},
             {"ray_backend", {{"enum", {"auto", "software"}}}},
             {"denoise", {{"type", "boolean"}, {"description", render_cyveyl ?
                "Only path and cyveyl_rt support denoising." : "Only path supports denoising."}}},
             {"animation_frame", animation_frame_schema}, {"view", {{"type", "object"}}}};
        if (render_cyveyl)
        {
            render_fields["bounces"] = {{"type", "integer"}, {"minimum", 1}, {"maximum", 8},
                                         {"description", "Cyveyl only. Maximum light path depth."}};
            render_fields["tone"] = {{"enum", {"aces", "agx"}}, {"description", "Cyveyl only. Display curve. Default aces, the one of path and "
                                      "raster. agx lifts dark tones and holds back bright ones."}};
        }
        render_fields["isolate"]=id_schema;
        render_fields["frame_isolated"]={{"type","boolean"}};
        render_fields["fit"]={{"type","boolean"},{"description","Aim at the visible objects and choose the distance, keeping yaw and pitch."}};
        render_fields["include_image"]=include_image;
        render_fields["focus"]=focus_schema;
        add("render.image", "Render the current scene to PNG on Vulkan without opening a window. "
            "Without a path the picture is returned directly.", false,
            render_fields, {},
            [this, render_executable, render_cyveyl](const Json& input, const cymcp::CallContext& context) {
                auto params = input;
                const auto mode = params.value("mode", "path");
                const bool external = mode == "cyveyl_rt" || mode == "cyveyl_pt";
                if (external && (!render_cyveyl || params.value("ray_backend", "auto") == "software"))
                    throw Error("RenderMode", "Cyveyl needs the optional renderer and a hardware ray-query device");
                if (!external && (params.contains("bounces") || params.contains("tone")))
                    throw Error("RenderMode", "Only Cyveyl exposes a bounce count and a display curve");
                if (params.value("denoise", false) && (mode == "raster" || mode == "cyveyl_pt"))
                    throw Error("RenderMode", "Denoising is available with path and cyveyl_rt");
                Scene document;
                ViewportState camera;
                {
                    std::lock_guard lock(mutex_);
                    document = scene_;
                    camera = viewport_;
                }
                if (params.contains("animation_frame") || camera.workspace == "animation")
                    document = sample_animation(std::move(document), params.value("animation_frame", camera.animation_frame));
                else if (camera.physics_frame) document = sample_physics(std::move(document), camera.physics_frame);
                if (params.contains("isolate")) {
                    const auto id=params.at("isolate").get<std::uint64_t>();
                    const auto& subject=instance_source(document,id);
                    if (params.value("frame_isolated",false)) {
                        const auto& mesh=*effective_mesh(subject);
                        if (mesh.vertices.empty()) throw Error("Render","Cannot frame an empty mesh");
                        auto lo=mesh.vertices.front().position, hi=lo;
                        for (const auto& v:mesh.vertices) {
                            lo=glm::min(lo,v.position);
                            hi=glm::max(hi,v.position);
                        }
                        const auto last=subject.array_step*float(subject.array_count-1);
                        hi+=glm::max(last,vec3(0));
                        lo+=glm::min(last,vec3(0));
                        camera.target=subject.position+(lo+hi)*.5f;
                        camera.distance=std::clamp(glm::length(hi-lo)*1.75f,closest_view,farthest_view);
                    }
                    for (auto& obj:document.objects) obj.visible=obj.id==id;
                    document.selected=0;
                }
                if (params.contains("view")) {
                    cymcp::validate(params.at("view"), tools_.describe("view.set").at("inputSchema"));
                    camera = apply_view(camera, params.at("view"));
                }
                if (params.value("fit", false) || params.contains("focus") || params.value("frame_isolated", false)) camera.photo.object = 0;
                const auto photo = photo_frame(document, camera, 1);
                if (camera.photo.object && !photo) throw Error("Photo", "This photo is not calibrated. Run view.photo.solve first");
                if (photo && external) throw Error("RenderMode", "A photo camera needs path or raster");
                if (photo && !params.contains("width") && !params.contains("height")) {
                    const auto size = photo->photo->size;
                    const double reduce = std::min(1., 4096. / std::max(size.x, size.y));
                    params["width"] = std::max(64, int(size.x * reduce));
                    params["height"] = std::max(64, int(size.y * reduce));
                }
                const auto aspect = params.value("width", 1280) / float(params.value("height", 720));
                bool grid = true;
                if (params.contains("focus")) {
                    auto [near, bounds] = focus_scene(document, params.at("focus"));
                    document = std::move(near);
                    frame_camera(camera, bounds, aspect);
                    grid = false;
                } else if (params.value("fit", false)) {
                    const auto bounds = visible_bounds(document);
                    frame_camera(camera, bounds, aspect);
                    grid = !below_grid(bounds);
                }
                drop_hidden(document);
                prepare_render_document(document);
                auto options = params;
                for (const auto* key : {"isolate", "frame_isolated", "fit", "focus", "include_image"}) options.erase(key);
                std::optional<cymcp::PrivateFile> temporary;
                if (!params.contains("path")) temporary.emplace("render.png", "");
                const auto path = temporary ? temporary->path() : std::filesystem::absolute(path_of(params.at("path")));
                const auto reply = [&](Json result) {
                    if (params.value("include_image", !params.contains("path"))) result["image"] = inline_image(path, inline_image_side);
                    if (temporary) result.erase("path");
                    return result;
                };
                if (path.extension() != ".png") throw Error("ImageFormat", "Choose a .png output path");
                options["path"] = cymcp::path_utf8(path);
                options["view"] = Json{{"target", array(camera.target)}, {"yaw", camera.yaw},
                                        {"pitch", camera.pitch}, {"distance", camera.distance}};
                if (photo) options["view"]["photo"] = describe_view(camera).at("photo");
                for (auto& object : document.objects) if (object.photos && object.id != camera.photo.object) object.photos.reset();
                if (external) {
                    // Camera moves can reuse the same GPU meshes. Deformation and external
                    // texture changes must invalidate the cache even on the same document.
                    Json key = Json::array({document.revision, document.document_stamp,params.value("isolate",std::uint64_t{})});
                    if (camera.physics_frame || camera.workspace == "animation" || params.contains("animation_frame") || params.contains("focus"))
                        key = nullptr;
                    if (!key.is_null()) for (const auto& object : document.objects) {
                        if (!object.visible) continue;
                        for (std::size_t i = 0; i < object.material_count(); ++i) {
                            const auto& files = object.material_at(i).texture_files;
                            if (!files) continue;
                            for (const auto& value : *files) if (value.is_string()) {
                                const auto file = path_of(value);
                                std::error_code ec;
                                const auto stamp = std::filesystem::last_write_time(file, ec);
                                if (ec) throw Error("TextureRead", "Missing Cyveyl texture: " + cymcp::path_utf8(file));
                                key.push_back(stamp.time_since_epoch().count());
                            }
                        }
                    }
                    return reply(render_cyveyl(std::move(options), key, [&] { return describe(document, true); }, context));
                }
                auto request = describe(document, true);
                options["grid"] = grid;
                request["render"] = std::move(options);
                return reply(run_render_job(std::filesystem::absolute(render_executable), request, context));
            });
#include "session_sheet.inl"
    }
    const Json discard_schema{{"type", "boolean"},
        {"description", "Replace a document with unsaved changes when an editor hosts this session."}};
    add("scene.new", "Clear the scene, optionally starting a separate document with fresh history.", false,
        {{"reset_history", {{"type", "boolean"}}}, {"discard_changes", discard_schema}}, {},
        [this](const Json& params, const auto&) {
            std::lock_guard lock(mutex_);
            check_replacement(params);
            unreal_live_.clear();
            commit({});
            document_file_ = {{}, scene_.document_stamp, document_file_.generation + 1, document_file_.document + 1};
            if (params.value("reset_history", false)) {
                undo_.clear();
                viewport_ = {};
            }
            return Json{{"cleared", true}, {"document_stamp", scene_.document_stamp}};
        });
    add("light.inspect", "Read the scene lights and environment intensity.", true, empty, {},
        [this](const Json&, const auto&) { return describe_lighting(snapshot()); });
    change("light.set", "Set a sun direction, point position or area light with color and intensity.",
        {{"slot", {{"type", "integer"}, {"minimum", 0}, {"maximum", 7}}},
         {"kind", {{"enum", {"sun", "point", "area", "off"}}}}, {"vector", vec_schema()},
         {"color", vec_schema(0, 1)}, {"intensity", numeric(0, 10000)}, {"radius", numeric(0.001f, 1000)}},
        {"slot", "kind"}, [](Scene& next, const Json& args) {
            next.lights[args.at("slot").get<std::size_t>()] = read_light(args);
            return describe_lighting(next);
        });
    change("light.environment", "Set the brightness multiplier of the procedural sky.",
        {{"sky", numeric(0, 100)}}, {"sky"}, [](Scene& next, const Json& args) {
            next.sky = number(args.at("sky"), 0, 100);
            return describe_lighting(next);
        });
    change("scene.demo", "Load the MeshShade study scene.", empty, {},
        [this](Scene& next, const Json&) {
            {
                std::lock_guard lock(mutex_);
                unreal_live_.clear();
            }
            next = {};
            auto focus = primitive("knot", "Trefoil study", vec3{2.99f, 2.82f, 1.64f}, vec3{0, 0, 1.52f});
            focus.id = next_id_++;
            next.selected = focus.id;
            next.objects.push_back(std::move(focus));
            auto base = primitive("box", "Display plinth", vec3{3.4f, 3.4f, 0.25f}, vec3{0, 0, 0.125f});
            base.material = {{0.135f, 0.19f, 0.225f}, 0.5f, 0.3f, {}};
            base.id = next_id_++;
            next.objects.push_back(std::move(base));
            return Json{{"id", next.selected}};
        });
    const Json primitive_fields{
        {"type", {{"enum", {"box", "sphere", "knot", "plane", "cylinder", "cone", "torus"}}}},
        {"name", {{"type", "string"}, {"minLength", 1}, {"maxLength", 128}}},
        {"dimensions", vec_schema(0.001f, 10000.f)}, {"position", vec_schema()},
        {"segments", primitive_detail(1, "Sides around the shape, or cells per axis of a box or plane.")},
        {"rings", primitive_detail(1, "Bands along a sphere or cylinder, or sides of a torus or knot tube.")}};
    change("mesh.add", "Add a parametric mesh. Distances are in metres. Position is the centre. Default spheres are dense, lower segments for light assets.",
        primitive_fields, {"type"},
        [this](Scene& next, const Json& params) {
            if (next.objects.size() == max_objects) throw Error("SceneLimit", "Object limit reached");
            auto object = primitive_from(params);
            object.id = next_id_++;
            next.selected = object.id;
            next.objects.push_back(std::move(object));
            return describe(next.objects.back());
        });
    const Json assembly_fields{{"objects", {{"type", "array"}, {"minItems", 1}, {"maxItems", 16},
        {"items", {{"type", "object"}, {"properties", primitive_fields}, {"required", {"type"}},
                   {"additionalProperties", false}}}}}};
    change("scene.add_primitives", "Add an assembly of up to 16 primitives as one undoable edit.",
        assembly_fields, {"objects"}, [this](Scene& next, const Json& params) {
            const auto& parts = params.at("objects");
            if (next.objects.size() + parts.size() > max_objects) throw Error("SceneLimit", "Object limit reached");
            Json ids = Json::array();
            for (const auto& part : parts) {
                auto object = primitive_from(part);
                object.id = next_id_++;
                ids.push_back(object.id);
                next.objects.push_back(std::move(object));
            }
            next.selected = next.objects.back().id;
            return Json{{"ids", std::move(ids)}};
        });
    change("architecture.room", "Create a rectangular room shell using editable mesh components in metres.",
        {{"width", numeric(1, 1000)}, {"length", numeric(1, 1000)}, {"height", numeric(1, 1000)},
         {"thickness", numeric(0.02f, 100)}, {"origin", vec_schema()}},
        {"width", "length", "height", "thickness"},
        [this](Scene& next, const Json& params) {
            if (next.objects.size() + 5 > max_objects) throw Error("SceneLimit", "Object limit reached");
            const float x = number(params.at("width"), 1, 1000);
            const float y = number(params.at("length"), 1, 1000);
            const float z = number(params.at("height"), 1, 1000);
            const float t = number(params.at("thickness"), 0.02f, 100);
            if (2 * t + 0.001f > std::min(x, y))
                throw Error("InvalidDimensions", "Wall thickness must leave interior space");
            const auto origin = vector(params.value("origin", array(vec3{})));
            Json ids = Json::array();
            const auto panel = [&](const char* name, vec3 size, vec3 offset, vec3 color) {
                auto object = primitive("box", name, size, vector(array(origin + offset)));
                object.material = {color, 0.7f, 0, {}};
                object.source = "bim";
                object.design = std::make_shared<Json>(Json{{"class", std::string_view(name) == "Floor" ?
                    "IfcSlab" : "IfcWall"}, {"parametric", true}, {"ifc_uuid", cymcp::random_token(16)}, {"axis",
                    std::string_view(name) == "East wall" || std::string_view(name) == "West wall" ? "y" : "x"}});
                object.id = next_id_++;
                ids.push_back(object.id);
                next.objects.push_back(std::move(object));
            };
            const vec3 wall{0.68f, 0.72f, 0.74f};
            panel("Floor", {x, y, t}, {0, 0, -t / 2}, {0.34f, 0.41f, 0.42f});
            panel("North wall", {x, t, z}, {0, (y - t) / 2, z / 2}, wall);
            panel("South wall", {x, t, z}, {0, (t - y) / 2, z / 2}, wall);
            panel("East wall", {t, y - 2 * t, z}, {(x - t) / 2, 0, z / 2}, wall);
            panel("West wall", {t, y - 2 * t, z}, {(t - x) / 2, 0, z / 2}, wall);
            next.selected = ids[0].get<std::uint64_t>();
            return Json{{"ids", std::move(ids)}};
        });
#ifdef MESHSHADE_HAS_AI
    register_ai();
#endif
    const auto add_profile = [this](Scene& next, const Json& params, std::string name, Mesh mesh) {
        if (next.objects.size() == max_objects) throw Error("SceneLimit", "Object limit reached");
        Object object;
        object.source = "mesh";
        object.name = params.value("name", name);
        object.position = vector(params.value("position", array(vec3(0))));
        object.mesh = std::make_shared<Mesh>(std::move(mesh));
        object.id = next.selected = next_id_++;
        next.objects.push_back(std::move(object));
        return describe(next.objects.back());
    };
    const Json profile_name{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};
#include "session_profiles.inl"
#include "session_plan.inl"
#include "session_walk.inl"
#include "session_building.inl"
#include "session_decal_tools.inl"
    change("mesh.frame", "Create a hollow frame in the XZ plane with optional clipped corners and UVs.",
        {{"name", profile_name}, {"position", vec_schema()}, {"dimensions", vec_schema(.001f, 10000)},
         {"thickness", numeric(.0001f, 5000)}, {"chamfer", numeric(0, 5000)}}, {"dimensions", "thickness"},
        [add_profile](Scene& next, const Json& params) {
            const auto size = vector(params.at("dimensions"), .001f, 10000);
            const auto thickness = params.at("thickness").get<float>(), chamfer = params.value("chamfer", 0.f);
            if (2 * (thickness + chamfer) >= std::min(size.x, size.z))
                throw Error("InvalidFrame", "Reduce wall thickness or corner size to leave an opening");
            return add_profile(next, params, "Hollow frame", make_frame(size, thickness, chamfer));
        });
    change("mesh.cable", "Create a capped cable along X with parabolic sag in Z. Use zero sag for a straight rod.",
        {{"name", profile_name}, {"position", vec_schema()}, {"length", numeric(.001f, 10000)},
         {"radius", numeric(.0001f, 1000)}, {"sag", numeric(0, 10000)},
         {"segments", {{"type", "integer"}, {"minimum", 1}, {"maximum", 10000}}},
         {"sides", {{"type", "integer"}, {"minimum", 3}, {"maximum", 1024}}}}, {"length", "radius"},
        [add_profile](Scene& next, const Json& params) {
            const auto segments = params.value("segments", 32u), sides = params.value("sides", 12u);
            const auto length = params.at("length").get<float>(), sag = params.value("sag", 0.f);
            const auto radius = params.at("radius").get<float>();
            if (!fits_generation((segments + 3ull) * (sides + 1ull), 6ull * sides * (segments + 1)))
                throw Error("MeshLimit", "Cable exceeds the procedural memory budget");
            if (sag > 0 && (segments < 2 || radius * 8.f * sag >= length * length))
                throw Error("InvalidCable", "Use at least two segments and a radius smaller than the bend radius");
            return add_profile(next, params, "Cable", make_cable(length, sag, radius, segments, sides));
        });
    const Json material_name{{"type", "string"}, {"maxLength", 128}};
    const auto material_fields = arguments({{"name", material_name}, {"color", vec_schema(0, 1)},
        {"roughness", numeric(0, 1)}, {"metallic", numeric(0, 1)}}, {});
    const auto make_material = [](const Json& value) {
        Material mat;
        mat.name = value.value("name", "");
        if (value.contains("color")) mat.color = vector(value.at("color"), 0, 1);
        mat.roughness = value.value("roughness", mat.roughness);
        mat.metallic = value.value("metallic", mat.metallic);
        return mat;
    };
    const Json color_channel{{"type","array"}, {"items", {{"type","array"}, {"items",numeric(0,1)},
                             {"minItems",4}, {"maxItems",4}}}};
    const Json uv_layer{{"type", "array"}, {"items", {{"type","array"}, {"items", numeric(-100000,100000)}, {"minItems",2}, {"maxItems",2}}}};
    const Json mesh_fields =
        {{"name", {{"type", "string"}, {"minLength", 1}, {"maxLength", 128}}},
         {"positions", {{"type", "array"}, {"minItems", 3}, {"maxItems", mesh_vertex_limit},
                        {"items", vec_schema()}}},
         {"normals", {{"type", "array"}, {"minItems", 3}, {"maxItems", mesh_vertex_limit}, {"items", vec_schema()}}},
         {"mask_profile", {{"enum",{"qanga.ice.v1"}}}},
         {"colors", color_channel}, {"corner_colors", color_channel},
         {"uv1", uv_layer}, {"uv2", uv_layer}, {"uv3", uv_layer},
         {"corner_normals", {{"type", "array"}, {"minItems", 3}, {"maxItems", mesh_index_limit}, {"items", vec_schema()}}},
         {"uv", {{"type", "array"}, {"minItems", 3}, {"maxItems", mesh_vertex_limit}, {"items",
            {{"type", "array"}, {"items", numeric(-100000, 100000)}, {"minItems", 2}, {"maxItems", 2}}}}},
         {"position", vec_schema()}, {"layer_names", layer_names_schema},
         {"materials", {{"type", "array"}, {"minItems", 1}, {"items", material_fields}}},
         {"face_materials", {{"type", "array"}, {"minItems", 1}, {"maxItems", mesh_index_limit / 3},
                             {"items", slot_schema}}},
         {"face_sizes", {{"type", "array"}, {"minItems", 1}, {"maxItems", mesh_index_limit / 3},
                          {"items", {{"enum", {3, 4}}}}}},
         {"indices", {{"type", "array"}, {"minItems", 3}, {"maxItems", mesh_index_limit},
                      {"items", {{"type", "integer"}, {"minimum", 0}}}}}};
    const auto create_mesh = [this, make_material](Scene& next, const Json& params) {
        if (next.objects.size() == max_objects) throw Error("SceneLimit", "Object limit reached");
        Object object;
        object.name = params.at("name").get<std::string>();
        object.source = "mesh";
        object.mesh = read_mesh(params);
        read_layer_names(object, params);
        if (params.contains("materials")) {
            const auto& materials = params.at("materials");
            object.material = make_material(materials.at(0));
            for (std::size_t i = 1; i < materials.size(); ++i)
                object.extra_materials.push_back(make_material(materials.at(i)));
        }
        if (params.contains("mask_profile")) {
            if (object.mesh->colors.empty())
                throw Error("InvalidMesh","qanga.ice.v1 requires explicit linear RGBA values");
            auto low=object.mesh->vertices.front().position, high=low;
            for (const auto& v:object.mesh->vertices) {
                low=glm::min(low,v.position);
                high=glm::max(high,v.position);
            }
            const auto cm=(high-low)*100.f;
            const auto span=std::max({cm.x,cm.y,cm.z});
            if (span<=0) throw Error("InvalidMesh","Mask span must be positive");
            for (std::size_t i=0;i<object.material_count();++i) {
                auto& mat=object.material_at(i);
                if (mat.name.empty()) mat.name="Surface_"+std::to_string(i);
                const Json meta{{"schemaVersion",1},{"assetId",object.name},{"materialSlot",mat.name},
                    {"dimensionsCm",array(cm)},{"maskProfile","qanga.ice.v1"},{"maskSource","COLOR_0"},
                    {"colorSpace","linear"},{"maskBasis","asset_local_z_up"},{"spanCm",span},{"alphaUsage","data"},
                    {"channels",{{"r","curvature_neutral_0.5"},{"g","normal_z_times_0.5_plus_0.5"},
                                 {"b","height_normalized"},{"a","sqrt_thickness_over_span"}}}};
                mat.gltf=std::make_shared<Json>(Json{{"extras",meta},{"alphaMode","OPAQUE"}});
            }
        }
        validate_slots(object);
        object.position = vector(params.value("position", array(vec3(0))));
        object.id = next_id_++;
        next.selected = object.id;
        next.objects.push_back(std::move(object));
        return describe(next.objects.back());
    };
    change("mesh.create", "Create a mesh in metres. Optional normals per vertex or corner_normals per polygon corner. "
                          "One zero-based material slot per polygon. Optional linear RGBA colors or corner_colors and further UV sets uv1 to uv3.",
        mesh_fields, {"name", "positions", "indices"}, create_mesh);
    change("mesh.create_file", "Create one mesh from a local JSON file containing mesh.create arguments.",
        {{"path", path_schema}}, {"path"},
        [create_mesh, schema = arguments(mesh_fields, {"name", "positions", "indices"})](Scene& next, const Json& params) {
            const auto data = read_json(path_of(params.at("path")), max_scene_bytes);
            cymcp::validate(data, schema);
            return create_mesh(next, data);
        });
#include "session_instance_tools.inl"
#include "session_production_tools.inl"
    // Surface editing, optional inference workers and staged workflows.
#include "session_reconstruction.inl"
#include "session_transfer_tools.inl"
    change("object.remove", "Delete an object by ID.", {{"id", id_schema}}, {"id"},
        [](Scene& next, const Json& params) {
            const auto id = find_object(next, params).id;
            remove_objects(next, {id});
            return Json{{"id", id}};
        });
    change("object.visibility", "Show or hide an object in the viewport, render and default mesh export.",
        {{"id", id_schema}, {"visible", {{"type", "boolean"}}}}, {"id", "visible"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            object.visible = params.at("visible").get<bool>();
            return describe(object);
        });
    add("object.select", "Select an object, or pass zero to clear the selection.", false,
        {{"id", {{"type", "integer"}, {"minimum", 0}, {"maximum", 9007199254740991ULL}}}}, {"id"},
        [this](const Json& params, const auto&) {
            std::lock_guard lock(mutex_);
            const auto id = params.at("id").get<std::uint64_t>();
            if (id) find_object(scene_, params);
            if (scene_.selected != id) {
                scene_.selected = id;
                ++scene_.revision;
            }
            return Json{{"id", id}};
        });
#include "session_socket_tools.inl"
    change("object.transform", "Set object translation in metres, XYZ rotation in degrees, scale or primitive dimensions.",
        {{"id", id_schema}, {"position", vec_schema()}, {"dimensions", vec_schema(0.001f, 10000.f)},
         {"rotation", vec_schema(-36000, 36000)}, {"scale", vec_schema(.001f, 1000)},
         {"segments", primitive_detail(0, "Primitive sides. Zero restores the default.")},
         {"rings", primitive_detail(0, "Primitive bands. Zero restores the default.")},
         {"expected_content_revision", {{"type", "integer"}, {"minimum", 0}}}}, {"id"},
        [](Scene& next, const Json& params) {
            if (params.value("expected_content_revision", next.content_revision) != next.content_revision)
                throw Error("SceneChanged", "The scene changed during the transform");
            auto& object = find_object(next, params);
            if (object.design && (params.contains("rotation") || params.contains("scale")))
                throw Error("InvalidOperation", "Bake the design to a mesh before rotating or scaling");
            set_object_pose(object, read_pose(params, object_pose(object)));
            if (params.contains("dimensions") || params.contains("segments") || params.contains("rings")) {
                if (!is_primitive(object.source))
                    throw Error("InvalidOperation", "Dimensions and segments are only editable on primitives. Use scale on a mesh");
                if (params.contains("dimensions")) object.dimensions = vector(params.at("dimensions"), 0.001f, 10000.f);
                object.segments = params.value("segments", object.segments);
                object.rings = params.value("rings", object.rings);
                auto mesh = std::make_shared<Mesh>(primitive_mesh(object));
                if (mesh->face_count() == object.mesh->face_count()) mesh->face_materials = object.mesh->face_materials;
                object.mesh = std::move(mesh);
            }
            return describe(object);
        });
    change("object.duplicate", "Duplicate independently or link geometry to its source. Materials and transforms remain local.",
        {{"id", id_schema}, {"linked",{{"type","boolean"}}}, {"offset", vec_schema()}, {"name", {{"type", "string"}, {"minLength", 1}, {"maxLength", 128}}}},
        {"id"}, [this](Scene& next, const Json& params) {
            if (next.objects.size() == max_objects) throw Error("SceneLimit", "Object limit reached");
            const auto& source = find_object(next, params);
            auto copy = duplicate_object(next, source, params.value("linked", false),
                                         vector(params.value("offset", array(vec3(.25f, 0, 0)))));
            copy.id = next_id_++;
            copy.name = params.value("name", source.name.size() <= 123 ? source.name + " copy" : source.name);
            next.selected = copy.id;
            next.objects.push_back(std::move(copy));
            return describe(next.objects.back());
        });
    change("mesh.array", "Set the non-destructive linear array stage for an object.",
        {{"id", id_schema}, {"count", {{"type", "integer"}, {"minimum", 1}, {"maximum", 32}}},
         {"step", vec_schema()}}, {"id", "count", "step"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            object.array_count = params.at("count").get<std::uint32_t>();
            object.array_step = vector(params.at("step"));
            return describe(object);
        });
    change("mesh.sculpt", "Inflate or deflate a mesh around a local point with one brush dab.",
        {{"id", id_schema}, {"center", vec_schema()}, {"radius", numeric(0.001f, 10000.f)},
         {"amount", numeric(-1000, 1000)}}, {"id", "center", "radius", "amount"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            if (object.design) throw Error("InvalidOperation", "Bake a design to a mesh before sculpting");
            auto mesh = std::make_shared<Mesh>(*sculpt_source(object));
            if (!sculpt_inflate(*mesh, vector(params.at("center")),
                                number(params.at("radius"), 0.001f, 10000),
                                number(params.at("amount"), -1000, 1000)))
                throw Error("EmptyBrushStroke", "No vertices inside the brush");
            sculpt_target(object, std::move(mesh));
            object.source = "mesh";
            return describe(object);
        });
    auto add_fields = material_fields.at("properties");
    add_fields["id"] = id_schema;
    add_fields["copy_from"] = arguments({{"id", id_schema}, {"slot", slot_schema}}, {"id"});
    change("material.add", "Append an independent material and return its zero-based slot.",
        std::move(add_fields), {"id"}, [make_material](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            auto material = make_material(params);
            if (params.contains("copy_from")) {
                const auto& source = params.at("copy_from");
                material = target_material(find_object(next, source), source);
                material.link.reset();
                if (params.contains("name")) material.name = params.at("name").get<std::string>();
                if (params.contains("color")) material.color = vector(params.at("color"), 0, 1);
                material.roughness = params.value("roughness", material.roughness);
                material.metallic = params.value("metallic", material.metallic);
                if (params.contains("color") || params.contains("roughness") || params.contains("metallic"))
                    compose_paint(material);
            }
            object.extra_materials.push_back(std::move(material));
            return Json{{"id", object.id}, {"slot", object.material_count() - 1}};
        });
    const Json selection{{"type", "array"}, {"minItems", 1}, {"items", slot_schema}};
    const auto face_filter=arguments({{"slot",slot_schema},{"normal",vec_schema()},{"angle",numeric(0,180)},
        {"min_area",numeric(0,1.e12f)},{"max_area",numeric(0,1.e12f)},{"box",box_region},{"sphere",sphere_region}},{});
    add("mesh.select_faces","Filter base polygons by local normal, angle, area in square metres, slot, or centre inside a local box or sphere.",
        true,{{"id",id_schema},{"where",face_filter}},{"id","where"},[this](const Json& args,const auto&) {
            const auto scene=snapshot();
            return Json{{"faces",select_faces(find_object(scene,args),args.at("where"))}};
        });
    change("material.assign", "Assign a slot to polygon indices or to whole polygons touched by selected triangles.",
        {{"id", id_schema}, {"slot", slot_schema}, {"faces", selection}, {"triangles", selection}, {"where",face_filter},
         {"all", {{"type", "boolean"}}}}, {"id", "slot"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            target_material(object, params);
            const auto slot = params.at("slot").get<std::uint32_t>();
            const auto all = params.value("all", false);
            if (int(all) + params.contains("faces") + params.contains("triangles") + params.contains("where") != 1)
                throw Error("MissingSelection", "Choose faces, triangles, a filter or all");
            auto mesh = std::make_shared<Mesh>(*object.mesh);
            auto& values = mesh->face_materials;
            values.resize(mesh->face_count());
            if (all) std::ranges::fill(values, slot);
            else if (params.contains("where")) {
                if (params.at("where").empty()) throw Error("MissingSelection","Use all for the entire mesh");
                const auto filtered=select_faces(object,params.at("where"));
                if (filtered.empty()) throw Error("MissingSelection","No matching polygons");
                for (auto f:filtered) values[f]=slot;
            }
            else if (params.contains("faces")) {
                for (const auto& item : params.at("faces")) {
                    const auto face = item.get<std::size_t>();
                    if (face >= values.size()) throw Error("InvalidSelection", "Polygon index out of range");
                    values[face] = slot;
                }
            } else {
                auto selected = params.at("triangles").get<std::vector<std::uint32_t>>();
                std::ranges::sort(selected);
                if (selected.back() >= mesh->indices.size() / 3)
                    throw Error("InvalidSelection", "Triangle index out of range");
                std::size_t end = 0, cursor = 0;
                for (std::size_t i = 0; i < values.size() && cursor < selected.size(); ++i) {
                    end += mesh->face_width(i) / 3;
                    while (cursor < selected.size() && selected[cursor] < end) {
                        values[i] = slot;
                        ++cursor;
                    }
                }
            }
            if (std::ranges::all_of(values, [](auto index) { return index == 0; })) values.clear();
            object.mesh = mesh;
            if (!object.sculpt_levels.empty()) object.sculpt_levels[object.sculpt_level] = mesh;
            return describe(object);
        });
    change("material.remove", "Remove an extra slot and return its faces to the first material.",
        {{"id", id_schema}, {"slot", slot_schema}}, {"id", "slot"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            const auto slot = params.at("slot").get<std::uint32_t>();
            if (!slot || slot >= object.material_count())
                throw Error("InvalidMaterial", "Choose an extra material slot");
            const auto remap = [slot](std::shared_ptr<const Mesh>& source) {
                if (source->face_materials.empty()) return;
                auto mesh = std::make_shared<Mesh>(*source);
                for (auto& index : mesh->face_materials) {
                    if (index == slot) index = 0;
                    else if (index > slot) --index;
                }
                if (std::ranges::all_of(mesh->face_materials, [](auto index) { return index == 0; }))
                    mesh->face_materials.clear();
                source = std::move(mesh);
            };
            object.extra_materials.erase(object.extra_materials.begin() + slot - 1);
            for (auto& linked : next.objects) if (linked.instance_of == object.id && slot < linked.material_count())
                linked.extra_materials.erase(linked.extra_materials.begin() + slot - 1);
            if (object.sculpt_levels.empty()) remap(object.mesh);
            else {
                for (auto& level : object.sculpt_levels) remap(level);
                object.mesh = object.sculpt_levels[object.sculpt_level];
            }
            return describe(object);
        });
    change("material.set", "Set the preview material using RGB, roughness and metallic values.",
        {{"id", id_schema}, {"slot", slot_schema}, {"name", material_name}, {"color", vec_schema(0, 1)}, {"roughness", numeric(0, 1)},
         {"metallic", numeric(0, 1)}}, {"id", "color", "roughness", "metallic"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            auto& mat = target_material(object, params);
            if (params.contains("name")) mat.name = params.at("name").get<std::string>();
            mat.color = vector(params.at("color"), 0, 1);
            mat.roughness = number(params.at("roughness"), 0, 1);
            mat.metallic = number(params.at("metallic"), 0, 1);
            compose_paint(mat);
            return describe(object);
        });
    const auto coating_inputs = arguments({{"Patina", path_schema}, {"Deposit", path_schema},
        {"DetailNormal", path_schema}}, {"Patina", "Deposit", "DetailNormal"});
    add("material.shaderixel_import", "Load a Shaderixel material (.sxmat.json or .sxdecal.json, with its images, height map and parallax), "
        "layer JSON, SXL coating or a MeshShade coating preset. The result lists what could not be taken over in warnings.", false,
        {{"id", id_schema}, {"slot", slot_schema}, {"path", path_schema}, {"parent", path_schema},
         {"textures", coating_inputs}, {"live", {{"type", "boolean"}}}}, {"id"},
        [this](const Json& params, const auto&) {
            const auto path = std::filesystem::absolute(params.contains("path") ? path_of(params.at("path"))
                                                      : resources_ / "shaderixel-brass.json");
            const bool sxl = path.extension() == ".sxl" || path.extension() == ".SXL";
            auto spec = sxl ? Json{{"parameters", sxl_parameters(path)}} : read_json(path, 1024 * 1024);
            Material material;
            if (const auto profile = sxl ? std::nullopt : read_surface_profile(path, spec)) {
                if (params.value("live", false)) throw Error("InvalidMaterial", "Select an SXL coating for a live link");
                if (!profile->maps.contains("base_color") && !profile->maps.contains("normal") && !profile->maps.contains("orm"))
                    throw Error("TextureRead", "The profile lists no PBR image: " + cymcp::path_utf8(path));
                const auto textures = load_textures(profile->maps);
                std::lock_guard lock(mutex_);
                Scene next = scene_;
                auto& object = find_object(next, params);
                auto& mat = target_material(object, params);
                mat.link.reset();
                mat.coating.reset();
                mat.shaderixel.reset();
                mat.unpainted_textures = textures;
                mat.texture_files = std::make_shared<Json>(profile->maps);
                if (mat.gltf && mat.gltf->contains("bindings")) {
                    auto meta = *mat.gltf;
                    meta.erase("bindings");
                    mat.gltf = std::make_shared<Json>(std::move(meta));
                }
                if (profile->maps.contains("base_color")) mat.color = vec3{1};
                if (profile->maps.contains("orm")) mat.roughness = mat.metallic = 1;
                mat.parallax = {};
                if (!profile->parallax.is_null()) set_parallax(mat, profile->parallax);
                compose_paint(mat);
                auto result = describe(object);
                result["warnings"] = profile->warnings;
                commit(std::move(next));
                return result;
            }
            if (sxl || spec.contains("parameters")) {
                if (params.contains("textures")) spec["textures"] = params.at("textures");
                if (params.contains("parent")) spec["parent"] = params.at("parent");
                material.texture_files = std::make_shared<Json>(coating_files(path, spec));
                material.unpainted_textures = load_textures(*material.texture_files);
            } else material = read_shaderixel(spec);
            if (params.value("live", false)) {
                if (!sxl) throw Error("InvalidMaterial", "Select an SXL coating for a live link");
                material.link = std::make_shared<ShaderixelLink>();
                material.link->source = path;
                material.link->loaded = source_stamps(path, *material.texture_files);
            }
            std::lock_guard lock(mutex_);
            Scene next = scene_;
            auto& object = find_object(next, params);
            auto& mat = target_material(object, params);
            material.name = mat.name;
            material.paint = mat.paint;
            if (!material.shaderixel) {
                material.roughness = mat.coating ? mat.roughness : .48f;
                material.metallic = mat.coating ? mat.metallic : .14f;
                if (sxl) material.coating = mat.coating;
                if (!material.coating && !spec.contains("parent") && path.stem() == "N17_Patina")
                    spec["parent"] = "/Game/Nadir/Materials/M_N17_Coating";
                apply_coating(material, spec);
            } else if (!mat.coating) {
                material.parallax = mat.parallax;
                material.texture_files = mat.texture_files;
                material.unpainted_textures = mat.unpainted_textures;
            }
            compose_paint(material);
            mat = std::move(material);
            auto result = describe(object);
            commit(std::move(next));
            return result;
        });
    Json coating_fields{{"Paint", vec_schema(0, 1)}, {"Alloy", vec_schema(0, 1)}, {"Oxide", vec_schema(0, 1)},
                        {"Roughness", numeric(0, 1)}, {"Metallic", numeric(0, 1)}};
    coating_fields["VertexWear"] = numeric(0, 1);
    for (auto control : Coating::controls) coating_fields[control.name] = numeric(0, control.maximum);
    change("material.coating", "Edit a Shaderixel coating instance without changing shared maps or other slots.",
        {{"id", id_schema}, {"slot", slot_schema}, {"parent", path_schema},
         {"parameters", arguments(coating_fields, {})}}, {"id"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            auto& mat = target_material(object, params);
            if (!mat.coating) throw Error("InvalidMaterial", "Load a Shaderixel coating first");
            apply_coating(mat, params);
            compose_paint(mat);
            return describe(object);
        });
    add("material.unlink", "Stop watching Shaderixel while keeping the current coating values.", false,
        {{"id", id_schema}, {"slot", slot_schema}}, {"id"}, [this](const Json& params, const auto&) {
            std::scoped_lock lock(edit_mutex_, mutex_);
            auto& mat = target_material(find_object(scene_, params), params);
            const auto link = mat.link;
            if (link) {
                for (auto history : {&undo_, &redo_})
                    for (auto& scene : *history)
                        for (auto& object : scene.objects)
                            for (std::size_t i = 0; i < object.material_count(); ++i)
                                if (object.material_at(i).link == link) object.material_at(i).link.reset();
                mat.link.reset();
            }
            return Json{{"disconnected", true}};
        });
    add("scene.export_unreal_materials", "Export visible instances, optionally keeping a live JSON file for Unreal.",
        false, {{"path", path_schema}, {"live", {{"type", "boolean"}}}}, {"path"}, [this](const Json& params, const auto&) {
            const auto path = std::filesystem::absolute(path_of(params.at("path")));
            if (!params.value("live", false)) return export_instances(snapshot(), path);
            std::lock_guard lock(mutex_);
            auto result = export_instances(scene_, path, true);
            unreal_live_ = path;
            unreal_stamp_ = scene_.document_stamp;
            return result;
        });
    add("material.shaderixel_export", "Export a layer document or a reusable coating JSON preset.", false,
        {{"id", id_schema}, {"slot", slot_schema}, {"path", path_schema}}, {"id", "path"},
        [this](const Json& params, const auto&) {
            auto scene = snapshot();
            const auto& mat = target_material(find_object(scene, params), params);
            const auto path = std::filesystem::absolute(path_of(params.at("path")));
            if (mat.coating) {
                if (path.extension() != ".json") throw Error("InvalidPath", "Choose a .json coating preset path");
                Json maps = Json::object();
                for (auto key : coating_maps)
                    maps[key] = texture_reference(mat.texture_files->at(key), path);
                write_json(path, {{"parent", mat.coating->parent}, {"parameters", coating_parameters(mat)},
                           {"textures", maps}}, 1024 * 1024);
            } else if (mat.shaderixel) write_json(path, *mat.shaderixel, 1024 * 1024);
            else throw Error("InvalidMaterial", "No Shaderixel document was applied");
            return Json{{"exported", true}};
        });
    const Json map_fields{{"type", "object"}, {"properties", {
        {"base_color", path_schema}, {"normal", path_schema}, {"orm", path_schema}, {"emissive", path_schema},
        {"mesh_maps", path_schema}, {"height", path_schema},
        {"directx_normal", {{"type", "boolean"}}}}}, {"additionalProperties", false}};
    add("material.shaderixel_textures", "Load Shaderixel's BaseColor, Normal, ORM and Emissive PNG maps.",
        false, {{"id", id_schema}, {"slot", slot_schema}, {"directory", path_schema},
          {"prefix", {{"type", "string"}, {"minLength", 1}, {"maxLength", 128}}},
          {"directx", {{"type", "boolean"}}}, {"maps", map_fields}}, {"id"},
        [this](const Json& params, const auto&) {
            Json files;
            if (params.contains("maps")) {
                files = params.at("maps");
                for (auto it = files.begin(); it != files.end(); ++it)
                    if (it.key() != "directx_normal")
                        *it = cymcp::path_utf8(std::filesystem::absolute(path_of(*it)));
            } else {
                if (!params.contains("directory") || !params.contains("prefix"))
                    throw Error("TextureRead", "Provide the Shaderixel directory and export prefix");
                if (path_of(params.at("prefix")).has_parent_path())
                    throw Error("TextureRead", "The export prefix must be a filename");
                files = shaderixel_files(path_of(params.at("directory")), params.at("prefix").get<std::string>(),
                                        params.value("directx", false));
            }
            if (files.empty() || (files.size() == 1 && files.contains("directx_normal")))
                throw Error("TextureRead", "At least one PBR map is required");
            const auto textures = load_textures(files);
            std::lock_guard lock(mutex_);
            Scene next = scene_;
            auto& object = find_object(next, params);
            auto& mat = target_material(object, params);
            mat.link.reset();
            mat.coating.reset();
            mat.unpainted_textures = textures;
            if (mat.gltf && mat.gltf->contains("bindings")) {
                auto meta=*mat.gltf;
                meta.erase("bindings");
                mat.gltf=std::make_shared<Json>(std::move(meta));
            }
            mat.texture_files = std::make_shared<Json>(std::move(files));
            if (!textures->files.contains("height")) mat.parallax={};
            if (textures->files.contains("base_color")) mat.color = vec3{1};
            if (textures->files.contains("orm")) {
                mat.roughness = 1;
                mat.metallic = 1;
            }
            compose_paint(mat);
            auto result = describe(object);
            commit(std::move(next));
            return result;
        });
#include "session_material_audit.inl"
    auto controls=pom_fields;
    controls["id"]=id_schema;
    controls["slot"]=slot_schema;
    controls["height"]=path_schema;
    change("material.parallax","Per-slot parallax occlusion mapping. Depth in UV units, zero disables it. Linear height in red.",
        controls,{"id","depth"},[](Scene& scene,const Json& p) {
            auto& obj=find_object(scene,p);
            auto& mat=target_material(obj,p);
            if (p.contains("height")) {
                auto files=mat.texture_files?*mat.texture_files:Json::object();
                files["height"]=cymcp::path_utf8(std::filesystem::absolute(path_of(p.at("height"))));
                mat.unpainted_textures=load_textures(files);
                mat.texture_files=std::make_shared<Json>(std::move(files));
                compose_paint(mat);
            }
            set_parallax(mat,p);
            return describe_material(mat,false);
        });
    change("material.clear_textures", "Remove the bound PBR texture set.",
        {{"id", id_schema}, {"slot", slot_schema}}, {"id"}, [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            auto& mat = target_material(object, params);
            mat.link.reset();
            mat.coating.reset();
            mat.unpainted_textures.reset();
            mat.parallax={};
            mat.texture_files.reset();
            if (mat.gltf && mat.gltf->contains("bindings")) {
                auto meta=*mat.gltf;
                meta.erase("bindings");
                mat.gltf=std::make_shared<Json>(std::move(meta));
            }
            compose_paint(mat);
            return describe(object);
        });
    const Json bake_channel{{"enum", {"uv", "uv1"}}, {"description", "UV channel that lays out the baked images. Default uv. "
        "Use uv1 for a lightmap layout when the first channel repeats. Its images are not attached."}};
    const Json edge_radius{{"type", "number"}, {"minimum", 1e-6}, {"maximum", 100000}, {"description", "How far convexity and concavity spread "
        "from an edge, in metres. Reduce it around screws and small fillets. Default a fraction of the object radius, given in the result."}};
    const Json ao_distance{{"type", "number"}, {"minimum", 1e-6}, {"maximum", 100000}, {"description", "Longest distance at which a surface "
        "shades another one, in metres. Default a fraction of the object radius, given in the result."}};
    add("material.bake_high_to_low",
        "Project a detailed mesh onto the low object's UVs. Front and back are cage distances in metres. "
        "Writes normal, curvature, AO, thickness, height and packed Shaderixel PNGs into a new or empty directory.",
        false, {{"high", id_schema}, {"low", id_schema}, {"slot", slot_schema}, {"directory", path_schema},
                {"channel", bake_channel}, {"edge_radius", edge_radius}, {"ao_distance", ao_distance},
                {"resolution", {{"type", "integer"}, {"minimum", 64}, {"maximum", 8192}}},
                {"rays", {{"type", "integer"}, {"minimum", 4}, {"maximum", 96}}},
                {"padding", {{"type", "integer"}, {"minimum", 2}, {"maximum", 128}}},
                {"expected_document_stamp",{{"type","integer"},{"minimum",0}}},{"review_mask",{{"type","boolean"}}},
                {"transfer_material", {{"type","boolean"}}},{"fit_bounds",{{"type","boolean"}}},{"nearest_distance",numeric(0,4000000)},
                {"max_miss_ratio",numeric(0,1)},{"prefer_source_masks",{{"type","boolean"}}},{"stabilize_normals",{{"type","boolean"}}},
                {"front", numeric(.000001f, 100000)}, {"back", numeric(.000001f, 100000)},
                {"directx_normal", {{"type", "boolean"}}}, {"attach", {{"type", "boolean"}}}},
        {"high", "low", "directory"}, [this](const Json& params, const cymcp::CallContext& context) {
            const auto snapshot = this->snapshot();
            if (params.value("expected_document_stamp",snapshot.document_stamp)!=snapshot.document_stamp)
                throw Error("SceneChanged","Recalculate the projection cage");
            const Json target{{"id", params.at("low")}};
            const auto& low = find_object(snapshot, target);
            const auto high = projection_source(find_object(snapshot, Json{{"id", params.at("high")}}),low,params.value("fit_bounds",false));
            if (low.id == high.id || low.decal || high.decal)
                throw Error("MeshBake", "Choose two distinct mesh objects");
            if (high.array_count != 1 || low.array_count != 1)
                throw Error("MeshBake", "Apply or disable the array before projecting between objects");
            const auto& original = target_material(low, params);
            if (params.value("transfer_material",false) && params.value("attach",false) &&
                (original.coating || original.link || original.paint))
                throw Error("MeshBake","Choose an unpainted, unlinked target or bake with attach=false");
            const auto surface = effective_mesh(low);
            const auto directory = std::filesystem::absolute(path_of(params.at("directory")));
            const auto bake = [&](const Mesh& mesh) {
                return bake_high_to_low(mesh, high, high.position - low.position,
                                        directory, params, context.cancellation);
            };
            if (params.value("attach", false) && params.value("channel", "uv") == "uv1")
                throw Error("MeshBake", "Materials read their textures through the first UV channel. Bake UV1 with attach=false");
            auto result = bake(bake_surface(low, surface, params));
            if (!params.value("attach", false)) return result;
            if (result.at("miss_ratio").get<double>()>params.value("max_miss_ratio",1.)) {
                result["reason"]="coverage";
                return result;
            }
            auto files = original.texture_files ? *original.texture_files : Json::object();
            if (params.value("transfer_material",false)) {
                files["base_color"]=result.at("maps").at("base_color");
                files["orm"]=result.at("maps").at("orm");
                files.erase("occlusion");
                files.erase("occlusion_strength");
                files.erase("mr_only");
                if (result.at("maps").contains("emissive")) files["emissive"]=result.at("maps").at("emissive");
                else files.erase("emissive");
            }
            files["height"] = result.at("maps").at("height");
            files["normal"] = result.at("maps").at("normal");
            files["mesh_maps"] = result.at("maps").at(params.value("prefer_source_masks",false) &&
                result.at("maps").contains("source_mesh_maps") ? "source_mesh_maps" : "mesh_maps");
            files["directx_normal"] = result.at("directx_normal");
            auto textures = load_textures(files);
            std::lock_guard lock(mutex_);
            context.cancellation.check();
            if (scene_.content_revision != snapshot.content_revision)
                throw Error("SceneChanged", "Scene changed. Maps saved at " + cymcp::path_utf8(directory));
            auto next = scene_;
            auto& mat = target_material(find_object(next, target), params);
            if (params.value("transfer_material",false)) {
                mat.color=vec3(1);
                mat.roughness=mat.metallic=1;
                mat.gltf.reset();
            }
            mat.unpainted_textures = std::move(textures);
            mat.texture_files = std::make_shared<Json>(std::move(files));
            compose_paint(mat);
            commit(std::move(next));
            result["attached"] = true;
            return result;
        });
    add("material.shaderixel_bake", "Bake Shaderixel AO, convexity, concavity and thickness to a packed PNG. The first row of the image is the top, "
        "where v is 1. One is an open surface in red, a sharp edge in green, a groove in blue and a thin wall in alpha.",
        false, {{"id", id_schema}, {"channel", bake_channel}, {"edge_radius", edge_radius}, {"ao_distance", ao_distance}, {"slot", slot_schema}, {"path", path_schema}, {"attach", {{"type", "boolean"}}},
                {"resolution", {{"type", "integer"}, {"minimum", 64}, {"maximum", 8192}}},
                {"rays", {{"type", "integer"}, {"minimum", 4}, {"maximum", 96}}}}, {"id", "path"},
        [this](const Json& params, const cymcp::CallContext& context) {
            auto snapshot = this->snapshot();
            const auto& source = find_object(snapshot, params);
            const auto& original = target_material(source, params);
            const auto file = std::filesystem::absolute(path_of(params.at("path")));
            const auto output = cymcp::path_utf8(file);
            const auto resolution = params.value("resolution", 512);
            const auto rays = params.value("rays", 24);
            const bool second = params.value("channel", "uv") == "uv1";
            if (second && params.value("attach", false))
                throw Error("MeshBake", "Materials read their textures through the first UV channel. Bake UV1 with attach=false");
            auto result = bake_shaderixel_maps(bake_surface(source, source.mesh, params), file, resolution, rays, context.cancellation,
                params.value("edge_radius", 0.), params.value("ao_distance", 0.));
            result.update(Json{{"path", output}, {"resolution", resolution}, {"attached", false},
                {"rgba", {"occlusion", "convexity", "concavity", "thickness"}}, {"first_row", "top"}});
            if (!params.value("attach", !second)) return result;
            auto files = original.texture_files ? *original.texture_files : Json::object();
            files["mesh_maps"] = output;
            auto textures = load_textures(files);
            std::lock_guard lock(mutex_);
            context.cancellation.check();
            auto next = scene_;
            auto& object = find_object(next, params);
            auto& mat = target_material(object, params);
            if (source.mesh != object.mesh || original.texture_files != mat.texture_files)
                throw Error("SceneChanged", "The mesh or texture set changed during the bake. The PNG is available at " + output);
            mat.unpainted_textures = std::move(textures);
            mat.texture_files = std::make_shared<Json>(std::move(files));
            compose_paint(mat);
            commit(std::move(next));
            result["attached"] = true;
            return result;
        });
    add("scene.import_blender", "Import evaluated Blender mesh objects as static triangles.", false,
        {{"path", path_schema}}, {"path"},
        [this](const Json& params, const auto& context) {
            std::shared_ptr<cymcp::PrivateFile> images;
            {
                std::lock_guard lock(mutex_);
                if (!exchange_assets_) exchange_assets_ = std::make_shared<cymcp::PrivateFile>("images", "");
                images = exchange_assets_;
            }
            Json warnings;
            auto objects = import_blender(resources_, images->path().parent_path(), params, context, warnings);
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            Scene next = scene_;
            if (next.objects.size() + objects.size() > max_objects)
                throw Error("SceneLimit", "Object limit exceeded");
            const auto first = next.objects.size();
            for (auto& object : objects) {
                object.id = next_id_++;
                next.objects.push_back(std::move(object));
            }
            next.selected = next.objects.at(first).id;
            commit(std::move(next));
            Json report{{"imported", objects.size()}, {"selected", scene_.selected}};
            if (!warnings.empty()) report["warnings"] = std::move(warnings);
            return report;
        });
    add("scene.save", "Save the current project to a .meshshade file.", false,
        {{"path", path_schema},{"bundle_textures",{{"type","boolean"}}},{"binary",{{"type","boolean"},
            {"description","Put large arrays in a binary file under the .assets folder. Automatic from 16 MiB."}}}}, {"path"},
        [this](const Json& params, const auto&) {
            Scene scene;
            ViewportState view;
            std::uint64_t document;
            {
                std::lock_guard lock(mutex_);
                scene = scene_;
                view = viewport_;
                document = document_file_.document;
            }
            const auto path = std::filesystem::absolute(path_of(params.at("path")));
            write_document(scene, view, path, params.value("bundle_textures", false),
                           params.contains("binary") ? std::optional(params.at("binary").get<bool>()) : std::nullopt);
            std::lock_guard lock(mutex_);
            // Another client may have opened a different document while this one was written.
            if (document == document_file_.document)
                document_file_ = {path, scene.document_stamp, document_file_.generation + 1, document};
            return Json{{"revision", scene.revision}, {"document_stamp", scene.document_stamp}};
        });
    add("scene.open", "Open a .meshshade project and reset document history.", false,
        {{"path", path_schema}, {"discard_changes", discard_schema}}, {"path"},
        [this](const Json& params, const auto&) {
            {
                std::lock_guard lock(mutex_);
                check_replacement(params);
            }
            std::uint64_t imported_id = 1;
            const auto path = std::filesystem::absolute(path_of(params.at("path")));
            auto document = read_json(path, max_scene_bytes);
            std::optional<ViewportState> view;
            if (document.contains("view")) {
                // A camera out of range must not make the project unreadable.
                try {
                    const auto& input = document.at("view");
                    cymcp::validate(input, tools_.describe("view.set").at("inputSchema"));
                    view = apply_view(ViewportState{}, input);
                } catch (const std::exception&) { view = ViewportState{}; }
            }
            for_each_texture_path(document, [&](Json& file) {
                const auto asset = path_of(file);
                if (asset.is_relative()) file = cymcp::path_utf8(path.parent_path() / asset);
            });
            const auto arrays = open_arrays(document, path);
            auto next = load_scene(document, imported_id, arrays.get());
            std::lock_guard lock(mutex_);
            // The document may have changed while the file was being read.
            check_replacement(params);
            next_id_ = std::max(next_id_.load(), imported_id);
            next.revision = scene_.revision + 1;
            next.content_revision = scene_.content_revision + 1;
            next.document_stamp = next_document_stamp_++;
            unreal_live_.clear();
            scene_ = std::move(next);
            document_file_ = {path, scene_.document_stamp, document_file_.generation + 1, document_file_.document + 1};
            if (view) viewport_ = *view;
            if (!scene_.physics || viewport_.physics_frame > scene_.physics->frames) viewport_.physics_frame = 0;
            undo_.clear();
            redo_.clear();
            return Json{{"objects", scene_.objects.size()}, {"revision", scene_.revision},
                        {"document_stamp", scene_.document_stamp}};
        });
    for (const bool redo : {false, true}) {
        add(redo ? "history.redo" : "history.undo", redo ? "Redo a scene edit." : "Undo a scene edit.",
            false, empty, {}, [this, redo](const Json&, const auto&) {
                std::lock_guard lock(mutex_);
                auto& from = redo ? redo_ : undo_;
                auto& to = redo ? undo_ : redo_;
                if (from.empty()) return Json{{"changed", false}};
                const auto revision = scene_.revision + 1;
                const auto content_revision = scene_.content_revision + (same_drawables(scene_, from.back()) ? 0 : 1);
                push_history(to, scene_);
                scene_ = std::move(from.back());
                from.pop_back();
                scene_.revision = revision;
                scene_.content_revision = content_revision;
                if (!scene_.physics || viewport_.physics_frame > scene_.physics->frames) viewport_.physics_frame = 0;
                return Json{{"changed", true}};
            });
    }
}

void Session::register_engineering() {
    auto add = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                   auto handler) {
        tools_.add({name, description, arguments(std::move(fields), std::move(required)),
                    {{"type", "object"}}, false, std::move(handler), {}});
    };
    const Json dict{{"type", "object"}};
    const Json label{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};
    tools_.add({"cad.sketch_solve", "Solve planar sketch constraints and report residual and degrees of freedom.",
        arguments({{"sketch", dict}}, {"sketch"}), {{"type", "object"}}, true,
        [this](const Json& params, const cymcp::CallContext& context) {
            return run_worker(resources_, "engineering_worker.py",
                {{"action", "cad.sketch_solve"}, {"sketch", params.at("sketch")}}, context);
        }, {}});
    add("cad.set", "Create or edit an exact OCCT solid from a parameterized feature tree.",
        {{"id", id_schema}, {"name", label}, {"recipe", dict}, {"tolerance", numeric(0.00001f, 1)}}, {"recipe"},
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            const auto id = params.value("id", std::uint64_t{});
            if (id && std::ranges::find(before.objects, id, &Object::id) == before.objects.end())
                throw Error("ObjectNotFound", "Object does not exist");
            const auto& recipe = params.at("recipe");
            const auto tolerance = params.value("tolerance", 0.001);
            const auto result = run_worker(resources_, "engineering_worker.py",
                {{"action", "cad.evaluate"}, {"recipe", recipe}, {"tolerance", tolerance}}, context);
            const auto mesh = read_mesh(result);
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (id && scene_.content_revision != before.content_revision)
                throw Error("SceneConflict", "Scene changed during CAD evaluation");
            Scene next = scene_;
            if (!id && next.objects.size() >= max_objects) throw Error("SceneLimit", "Object limit reached");
            if (!id) next.objects.emplace_back();
            auto& object = id ? find_object(next, params) : next.objects.back();
            if (!id) object.id = next_id_++;
            else if (object.source != "cad") throw Error("InvalidOperation", "Only CAD objects accept a CAD recipe");
            object.source = "cad";
            object.name = params.value("name", object.name.empty() ? std::string("CAD solid") : object.name);
            if (!id) object.material.color = {0.57f, 0.64f, 0.82f};
            object.mesh = mesh;
            Json design{{"recipe", recipe}, {"tolerance", tolerance}, {"volume_m3", result.at("volume_m3")}};
            if (result.contains("sketch_solution")) design["sketch_solution"] = result.at("sketch_solution");
            object.design = std::make_shared<Json>(std::move(design));
            next.selected = object.id;
            auto response = describe(object);
            commit(std::move(next));
            return response;
        });
    add("cad.import_step", "Import exact STEP topology and create an editable CAD object.",
        {{"path", path_schema}, {"tolerance", numeric(0.00001f, 1)}}, {"path"},
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto path = std::filesystem::absolute(path_of(params.at("path")));
            const auto tolerance = params.value("tolerance", 0.001);
            const auto result = run_worker(resources_, "engineering_worker.py",
                {{"action", "cad.import_step"}, {"path", cymcp::path_utf8(path)}, {"tolerance", tolerance}}, context);
            Object object;
            object.name = cymcp::path_utf8(path.stem());
            object.source = "cad";
            object.mesh = read_mesh(result);
            object.design = std::make_shared<Json>(Json{{"recipe", result.at("recipe")},
                                                       {"tolerance", tolerance}, {"volume_m3", result.at("volume_m3")}});
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            auto next = scene_;
            if (next.objects.size() >= max_objects) throw Error("SceneLimit", "Object limit reached");
            object.id = next_id_++;
            next.selected = object.id;
            const auto description = describe(object);
            next.objects.push_back(std::move(object));
            commit(std::move(next));
            return description;
        });
    add("cad.export_step", "Export a CAD object's exact OCCT topology as STEP.",
        {{"id", id_schema}, {"path", path_schema}}, {"id", "path"},
        [this](const Json& params, const cymcp::CallContext& context) {
            auto scene = snapshot();
            const auto& object = find_object(scene, params);
            if (object.source != "cad" || !object.design) throw Error("InvalidOperation", "Select a CAD solid");
            Json recipe = object.design->at("recipe");
            const auto at = vector(recipe.value("at", array(vec3{}))) + object.position;
            recipe["at"] = array(at);
            return run_worker(resources_, "engineering_worker.py", {{"action", "cad.export_step"},
                {"recipe", std::move(recipe)}, {"path", cymcp::path_utf8(std::filesystem::absolute(
                    path_of(params.at("path"))))}}, context);
        });

    const Json storey_fields = arguments({{"name", label}, {"elevation", numeric(-100000, 100000)}},
                                        {"name", "elevation"});
    add("architecture.element", "Create or edit an IFC wall, slab, beam or column on a named storey.",
        {{"id", id_schema}, {"name", label}, {"class", {{"enum", {"IfcWall", "IfcSlab", "IfcBeam", "IfcColumn"}}}},
         {"dimensions", vec_schema(0.001f, 10000)}, {"position", vec_schema()}, {"storey", storey_fields},
         {"axis", {{"enum", {"x", "y"}}}}},
        {"class", "dimensions", "position"},
        [this](const Json& params, const cymcp::CallContext&) {
            auto object = primitive("box", params.value("name", params.at("class").get<std::string>()),
                vector(params.at("dimensions"), 0.001f, 10000), vector(params.at("position")));
            object.source = "bim";
            object.material.color = {0.60f, 0.68f, 0.72f};
            Json metadata{{"class", params.at("class")}, {"parametric", true}};
            std::lock_guard lock(mutex_);
            auto next = scene_;
            if (params.contains("id")) {
                auto& previous = find_object(next, params);
                if (previous.source != "bim") throw Error("InvalidOperation", "Select a BIM element");
                if (previous.design) {
                    for (const auto key : {"storey", "guid", "ifc_uuid", "axis"}) {
                        if (previous.design->contains(key)) metadata[key] = previous.design->at(key);
                    }
                    if (metadata["class"] == "IfcWall" && previous.design->contains("openings")) {
                        metadata["openings"] = previous.design->at("openings");
                    }
                }
                if (params.contains("axis")) metadata["axis"] = params.at("axis");
                if (metadata.contains("openings"))
                    object.mesh = wall_mesh(object.dimensions, metadata["openings"], metadata.value("axis", "x") == "y");
                if (params.contains("storey")) metadata["storey"] = params.at("storey");
                if (!metadata.contains("guid") && !metadata.contains("ifc_uuid"))
                    metadata["ifc_uuid"] = cymcp::random_token(16);
                previous.design = std::make_shared<Json>(std::move(metadata));
                previous.name = params.value("name", previous.name);
                previous.position = object.position;
                previous.dimensions = object.dimensions;
                if (object.mesh->face_count() == previous.mesh->face_count() && !previous.mesh->face_materials.empty()) {
                    auto mesh = std::make_shared<Mesh>(*object.mesh);
                    mesh->face_materials = previous.mesh->face_materials;
                    object.mesh = std::move(mesh);
                }
                previous.mesh = std::move(object.mesh);
                object = previous;
            } else {
                if (next.objects.size() >= max_objects) throw Error("SceneLimit", "Object limit reached");
                object.id = next_id_++;
                if (params.contains("axis")) metadata["axis"] = params.at("axis");
                if (params.contains("storey")) metadata["storey"] = params.at("storey");
                metadata["ifc_uuid"] = cymcp::random_token(16);
                object.design = std::make_shared<Json>(std::move(metadata));
                next.objects.push_back(object);
            }
            next.selected = object.id;
            commit(std::move(next));
            return describe(object);
        });
    const Json opening_id{{"type", "integer"}, {"minimum", 1}, {"maximum", 1000000}};
    for (const bool remove : {false, true}) {
        const Json properties = remove ? Json{{"id", id_schema}, {"opening", opening_id}} :
            Json{{"id", id_schema}, {"opening", opening_id}, {"name", label},
                 {"offset", numeric(0, 10000)}, {"sill", numeric(0, 10000)},
                 {"width", numeric(0.001f, 10000)}, {"height", numeric(0.001f, 10000)}};
        const std::vector<std::string> required = remove ? std::vector<std::string>{"id", "opening"} :
            std::vector<std::string>{"id", "offset", "sill", "width", "height"};
        add(remove ? "architecture.opening_remove" : "architecture.opening_set",
            remove ? "Remove a rectangular wall opening." : "Add or edit a rectangular opening in a parametric wall.",
            properties, required, [this, remove](const Json& params, const cymcp::CallContext&) {
                std::lock_guard lock(mutex_);
                auto next = scene_;
                auto& object = find_object(next, params);
                if (object.source != "bim" || !object.design ||
                    !object.design->value("parametric", false) || object.design->value("class", "") != "IfcWall")
                    throw Error("InvalidOperation", "Openings require an editable BIM wall");
                auto design = *object.design;
                auto openings = design.value("openings", Json::array());
                const auto key = params.value("opening", 0u);
                const auto found = std::ranges::find_if(openings, [=](const Json& entry) { return entry.at("id") == key; });
                if (key && found == openings.end()) throw Error("OpeningNotFound", "The wall has no opening with that ID");
                if (const auto* bay = bound_bay(next, object.id)) {
                    if (remove || key != 1)
                        throw Error("PlanOwner", "The delivery route requires its original opening");
                    edit_plan(next, Json::array({{{"id", bay->opening}, {"width", params.at("width")},
                        {"center_from_start", params.at("offset").get<double>() + params.at("width").get<double>() * .5},
                        {"height", params.at("height")}, {"sill", params.at("sill")}}}));
                    if (params.contains("name") && !next.plan->facility) {
                        auto updated = *object.design;
                        updated["openings"][0]["name"] = params.at("name");
                        object.design = std::make_shared<const Json>(std::move(updated));
                    }
                    auto result = describe(object);
                    commit(std::move(next));
                    return result;
                }
                if (remove) {
                    openings.erase(found);
                } else {
                    unsigned id = key;
                    if (!id) {
                        id = 1;
                        while (std::ranges::any_of(openings, [=](const Json& entry) { return entry.at("id") == id; })) ++id;
                    }
                    auto opening = found == openings.end() ? Json::object() : *found;
                    if (!opening.contains("guid") && !opening.contains("ifc_uuid"))
                        opening["ifc_uuid"] = cymcp::random_token(16);
                    opening.update(Json{{"id", id}, {"name", params.value("name", opening.value("name", "Opening"))},
                        {"offset", params.at("offset")}, {"sill", params.at("sill")},
                        {"width", params.at("width")}, {"height", params.at("height")}});
                    if (found == openings.end()) openings.push_back(std::move(opening));
                    else *found = std::move(opening);
                }
                object.mesh = wall_mesh(object.dimensions, openings, design.value("axis", "x") == "y");
                design["openings"] = std::move(openings);
                object.design = std::make_shared<Json>(std::move(design));
                const auto result = describe(object);
                commit(std::move(next));
                return result;
            });
    }
    add("architecture.export_plan", "Export an SVG plan at a given cut height with metre dimensions.",
        {{"path", path_schema}, {"storey", label}, {"cut_height", numeric(0, 10000)}}, {"path"},
        [this](const Json& params, const cymcp::CallContext& context) {
            Json objects = Json::array();
            const auto storey = params.value("storey", "Level 0");
            const auto scene=snapshot();
            if (scene.plan && scene.plan->facility)
                throw Error("PlanFormat","Use plan.section or mesh.export for a construction with slab reservations");
            for (const auto& object : scene.objects) {
                if (object.source != "bim" || !object.design || !object.design->value("parametric", false))
                    continue;
                const auto level = object.design->value("storey", Json{{"name", "Level 0"}, {"elevation", 0}});
                if (level.at("name") != storey) continue;
                if (object.rotation != vec3(0))
                    throw Error("PlanFormat", "SVG storeys require axis-aligned walls. Use the local plan section for a rotated bay");
                objects.push_back({{"name", object.name}, {"kind", object.design->at("class")},
                    {"size", array(object.dimensions)}, {"center", array(object.position)},
                    {"elevation", level.at("elevation")}, {"axis", object.design->value("axis", "x")},
                    {"openings", object.design->value("openings", Json::array())}});
            }
            if (objects.empty()) throw Error("EmptyPlan", "This storey has no editable BIM elements");
            const auto path = std::filesystem::absolute(path_of(params.at("path")));
            if (path.extension() != ".svg") throw Error("PlanFormat", "Choose an .svg path");
            return run_worker(resources_, "engineering_worker.py",
                {{"action", "architecture.export_plan"}, {"path", cymcp::path_utf8(path)}, {"storey", storey},
                 {"cut_height", params.value("cut_height", 1.2)}, {"objects", std::move(objects)}}, context);
        });
    for (const bool ifc : {false, true}) {
        Json import_fields{{"path", path_schema}};
        if (!ifc) {
            import_fields["animation"] = {{"type", "boolean"}};
            import_fields["clip"] = {{"type", "string"}, {"minLength", 1}, {"maxLength", 256},
                {"description", "Animation to import. The first one by default. The others are listed in warnings."}};
            import_fields["vertex_colors"] = {{"enum", {"linear", "srgb"}}, {"description", "Encoding of the vertex colours of an FBX, which "
                "the file does not state. Default linear, for masks and MeshShade files. Use srgb for a file written with Blender's default settings."}};
        }
        add(ifc ? "architecture.import_ifc" : "scene.import_file",
            ifc ? "Import IFC model geometry and entity identities." : "Import mesh and skeletal animation from BLEND, glTF or FBX, or static mesh from OBJ, STL and PLY.",
            std::move(import_fields), {"path"},
            [this, ifc](const Json& params, const cymcp::CallContext& context) {
                const auto path = cymcp::path_utf8(std::filesystem::absolute(path_of(params.at("path"))));
                const auto blender = ifc ? std::filesystem::path{} : blender_executable();
                if (!ifc && blender.empty()) throw Error("BlenderNotFound", "Blender is needed to import this file");
                Json request{{"action", ifc ? "architecture.import_ifc" : "import"}, {"path", path}};
                if (!ifc) {
                    request["animation"] = params.value("animation", true);
                    if (params.contains("clip")) request["clip"] = params.at("clip");
                    if (params.contains("vertex_colors")) request["vertex_colors"] = params.at("vertex_colors");
                    std::lock_guard lock(mutex_);
                    if (!exchange_assets_) exchange_assets_ = std::make_shared<cymcp::PrivateFile>("images", "");
                    request["image_directory"] = cymcp::path_utf8(exchange_assets_->path().parent_path());
                }
                const auto result = run_worker(resources_, ifc ? "engineering_worker.py" : "blender_tools.py",
                    request, context, blender);
                const auto& entries = result.at("objects");
                check_import_count(entries, 0);
                std::vector<Object> imported;
                for (const auto& entry : entries) imported.push_back(imported_mesh(entry, ifc ? "bim" : "mesh"));
                context.cancellation.check();
                std::lock_guard lock(mutex_);
                auto next = scene_;
                check_import_count(entries, next.objects.size());
                if (result.contains("timeline")) {
                    const auto& incoming = result.at("timeline");
                    const auto first = animation_integer(incoming.at("first"), 1, animation_limit);
                    const auto last = animation_integer(incoming.at("last"), first, animation_limit);
                    const auto fps = animation_integer(incoming.at("fps"), 1, 120);
                    const bool has_motion = std::ranges::any_of(next.objects, [](const Object& object) {
                        return object.keys || (object.rig && std::ranges::any_of(object.rig->bones,
                            [](const Bone& bone) { return bool(bone.keys); }));
                    });
                    if (has_motion) {
                        next.animation.first = std::min(next.animation.first, first);
                        next.animation.last = std::max(next.animation.last, last);
                    } else next.animation = {first, last, fps};
                }
                const auto rigs = std::ranges::count_if(imported, [](const Object& object) { return bool(object.rig); });
                const auto first = next.objects.size();
                for (auto& object : imported) {
                    object.id = next_id_++;
                    next.objects.push_back(std::move(object));
                }
                next.selected = next.objects.at(first).id;
                commit(std::move(next));
                Json report{{"imported", imported.size()}, {"selected", scene_.selected}};
                if (!ifc) report["blender"] = cymcp::path_utf8(blender);
                if (result.contains("exchange")) report["exchange"] = result.at("exchange");
                if (result.contains("warnings")) report["warnings"] = result.at("warnings");
                if (rigs) report["armatures"] = rigs;
                if (result.contains("timeline")) report["timeline"] = describe_range(scene_.animation);
                return report;
            });
        Json export_fields{{"path", path_schema}, {"id", id_schema}, {"animation", {{"type", "boolean"}}},
                           {"include_hidden", {{"type", "boolean"}}}};
        if (!ifc) export_fields["textures"]={{"type","boolean"},{"description","FBX and OBJ. Default true. False leaves the maps out when another tool assigns them."}};
        if (!ifc) export_fields["local_fbx_name"]={{"type","string"},{"minLength",1},{"maxLength",60}};
        if (!ifc) export_fields["ucx"] = {{"type", "array"}, {"items", arguments(
            {{"centre", vec_schema()}, {"size", vec_schema(1e-7f, 100000)},
             {"axes", {{"type", "array"}, {"items", vec_schema(-1, 1)}, {"minItems", 3}, {"maxItems", 3}}}},
            {"centre", "size"})}};
        add(ifc ? "architecture.export_ifc" : "scene.export_file",
            ifc ? "Export geometry and BIM elements as IFC4." : "Export meshes and morphs to BLEND, glTF, GLB, or static FBX with red curvature, OBJ, STL or PLY.",
            std::move(export_fields), {"path"},
            [this, ifc](const Json& params, const cymcp::CallContext& context) {
                const auto path = std::filesystem::absolute(path_of(params.at("path")));
                auto extension = path.extension().string();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                               [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
                auto scene = snapshot();
                const auto selected = params.value("id", std::uint64_t{});
                if (ifc && scene.plan && scene.plan->facility)
                    throw Error("PlanFormat", "Use mesh.export for a construction with slab reservations");
                if (ifc && scene.plan && scene.plan->yaw != 0 && (!selected || selected == scene.plan->object))
                    throw Error("PlanFormat", "IFC requires an axis-aligned BIM wall. Use mesh.export for a rotated bay");
                if (params.contains("local_fbx_name")) {
                    if (extension!=".fbx" || !selected) throw Error("Export","Local FBX needs a single selected source");
                    auto& obj=find_object(scene,params);
                    if (obj.rig || obj.decal || obj.keys) throw Error("Export","Expected static geometry");
                    obj.position=obj.rotation=vec3(0);
                    obj.scale=vec3(1);
                    obj.array_count=1;
                    obj.name=params.at("local_fbx_name");
                    update_pose_mesh(obj);
                    refresh_wear(obj);
                }
                const bool gltf = extension == ".glb" || extension == ".gltf";
                const bool transforms = !ifc && (gltf || extension == ".blend");
                const bool animated = transforms && params.value("animation", true);
                const bool portable = !ifc && (extension == ".fbx" || extension == ".obj");
                const auto blender = ifc ? std::filesystem::path{} : blender_executable();
                if (!ifc && !std::filesystem::is_regular_file(blender)) {
                    // Static geometry does not need Blender.
                    const bool moving = std::ranges::any_of(scene.objects, [&](const Object& object) {
                        return (selected ? object.id == selected : object.visible || params.value("include_hidden", false)) &&
                            (object.keys || object.rig || object.modifier_rig || !object.morphs.empty());
                    });
                    if (moving || params.contains("ucx") || (extension != ".glb" && extension != ".obj" && extension != ".stl" && extension != ".ply"))
                        throw Error("BlenderNotFound", "Blender is needed for skins, animation, morph targets, FBX, BLEND and glTF. "
                                                       "mesh.export writes static GLB, OBJ, STL and PLY");
                    NativeExport options;
                    options.selected = selected;
                    options.include_hidden = params.value("include_hidden", false);
                    options.y_up = extension != ".stl";
                    auto result = export_native(scene, path, options, context.cancellation);
                    result["native"] = true;
                    return result;
                }
                std::unique_ptr<cymcp::PrivateFile> paint_assets;
                if (gltf || portable || (!ifc && extension == ".blend"))
                    paint_assets = std::make_unique<cymcp::PrivateFile>("paint-export", "");
                auto objects = export_meshes(scene, selected, paint_assets ? paint_assets->path().parent_path() :
                    std::filesystem::path{}, context.cancellation, animated, transforms, params.value("include_hidden", ifc), extension == ".fbx", gltf, !ifc);
                if (ifc) {
                    for (auto& entry : objects) {
                        auto& positions = entry.at("positions");
                        const auto offset = vector(entry.at("position"));
                        for (auto& point : positions) point = array(vector(point) + offset);
                    }
                }
                Json request{{"action", ifc ? "architecture.export_ifc" : "export"}, {"objects", std::move(objects)},
                             {"path", cymcp::path_utf8(path)}};
                if (portable) request["textures"] = params.value("textures", true);
                if (animated) request["timeline"] = describe_range(scene.animation);
                if (params.contains("ucx")) {
                    if (extension != ".fbx" || request.at("objects").size() != 1)
                        throw Error("InvalidCollision", "Export one FBX module at a time with UCX boxes");
                    request["ucx"] = params.at("ucx");
                }
                auto result = run_worker(resources_, ifc ? "engineering_worker.py" : "blender_tools.py", request, context, blender);
                if (!ifc) result["blender"] = cymcp::path_utf8(blender);
                if (!ifc && !gltf) {
                    std::set<std::string> lost;
                    for (const auto& object : scene.objects) {
                        if (selected ? object.id != selected : !object.visible && !params.value("include_hidden", false)) continue;
                        for (std::size_t slot = 0; slot < object.material_count(); ++slot)
                            if (const auto& mat = object.material_at(slot); mat.parallax.depth > 0)
                                lost.insert(mat.name.empty() ? object.name + " / slot " + std::to_string(slot) : mat.name);
                    }
                    if (!lost.empty()) {
                        std::string names;
                        for (const auto& name : lost) names += (names.empty() ? "" : ", ") + name;
                        if (!result.contains("warnings") || !result.at("warnings").is_array()) result["warnings"] = Json::array();
                        result["warnings"].push_back("This format carries no parallax. Rebuild the relief from the height map of: " + names);
                    }
                }
                return result;
            });
    }
}

void Session::register_modeling() {
    auto edit = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                    auto handler) {
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type", "object"}},
            false, [this, handler](const Json& params, const cymcp::CallContext& context) {
                return transact(params, context, handler);
            }, {}});
    };
    const Json anything{{"type", "object"}};
    const Json name{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};
    const auto vertex_filter = arguments({{"box", box_region}, {"sphere", sphere_region}, {"normal", vec_schema()},
        {"angle", numeric(0, 180)}, {"slot", slot_schema}}, {});
    tools_.add({"mesh.select_vertices", "Return base vertex indices inside a local box or sphere, by normal direction or by material slot.",
        arguments({{"id", id_schema}, {"where", vertex_filter}}, {"id", "where"}), {{"type", "object"}}, true,
        [this](const Json& params, const cymcp::CallContext&) {
            const auto scene = snapshot();
            return Json{{"vertices", select_vertices(find_object(scene, params), params.at("where"))}};
        }, {}});
    const Json index_list{{"type", "array"}, {"minItems", 1}, {"maxItems", 500000},
                          {"items", {{"type", "integer"}, {"minimum", 0}, {"maximum", mesh_vertex_limit - 1}}}};
    const Json edge_list{{"type", "array"}, {"minItems", 1}, {"maxItems", 100000}, {"items",
        {{"type", "array"}, {"minItems", 2}, {"maxItems", 2},
         {"items", {{"type", "integer"}, {"minimum", 0}, {"maximum", mesh_vertex_limit - 1}}}}}};
    tools_.add({"mesh.read", "Get the base mesh or evaluated modifier result, including indexed polygons, vertex normals and UVs.",
        arguments({{"id", id_schema}, {"evaluated", {{"type", "boolean"}}}}, {"id"}), {{"type", "object"}}, true,
        [this](const Json& params, const cymcp::CallContext&) {
            auto scene = snapshot();
            const auto& object = find_object(scene, params);
            return mesh_json(*(params.value("evaluated", false) ? modified_mesh(object) : object.mesh), true);
        }, {}});
    tools_.add({"mesh.analyze_topology",
        "Audit original indices and position-welded topology without editing. Local metres. "
        "Enable intersections for non-adjacent triangle checks and contacts, uv_overlaps for UV interiors.",
        arguments({{"id",id_schema},{"evaluated",{{"type","boolean"}}},{"tolerance",numeric(0,100000)},
                   {"intersections",{{"type","boolean"}}},{"uv_overlaps",{{"type","boolean"}}},
                   {"resolution",{{"type","integer"},{"minimum",1},{"maximum",1048576}}},
                   {"limit",{{"type","integer"},{"minimum",1},{"maximum",4096}}}}, {"id"}),
        {{"type","object"}}, true, [this](const Json& params,const cymcp::CallContext& context) {
            const auto scene=snapshot();
            const auto& obj=find_object(scene,params);
            auto report=analyze_topology(*(params.value("evaluated",false)?modified_mesh(obj):obj.mesh),
                                         params, context.cancellation);
            report["id"]=obj.id;
            report["document_stamp"]=scene.document_stamp;
            locate_samples(obj,report.at("welded").at("samples"));
            return report;
        }, {}});
#include "session_surface_report.inl"
    tools_.add({"mesh.repair_orientation",
        "Preview polygon reversals across exact seams. Set apply=true to fix local winding. "
        "Leaves custom normals, openings and globally inverted components unchanged.",
        arguments({{"id",id_schema},{"apply",{{"type","boolean"}}},
                   {"expected_document_stamp",{{"type","integer"},{"minimum",0}}}},{"id"}),
        {{"type","object"}},false,[this](const Json& params,const cymcp::CallContext& context) {
            const auto scene=snapshot();
            const auto& obj=find_object(scene,params);
            if (obj.design || obj.decal || !obj.sculpt_levels.empty())
                throw Error("Orientation","Use a baked mesh without sculpt levels or decal binding");
            if (params.value("expected_document_stamp",scene.document_stamp)!=scene.document_stamp)
                throw Error("SceneChanged","Repeat the winding preview");
            const auto plan=orientation_plan(*obj.mesh,context.cancellation);
            Json result{{"id",obj.id},{"document_stamp",scene.document_stamp},{"applied",false},{"count",plan.size()},{"custom_normals",obj.mesh->custom_normals}};
            result["faces"]=std::vector<std::uint32_t>(plan.begin(),plan.begin()+std::min<std::size_t>(plan.size(),4096));
            if (plan.empty() || !params.value("apply",false)) return result;
            auto edited=std::make_shared<Mesh>(*obj.mesh);
            std::size_t index=0, cursor=0;
            for (std::size_t face=0;cursor<plan.size();++face) {
                const auto length=edited->face_width(face);
                if (plan[cursor]==face) {
                    auto* v=edited->indices.data()+index;
                    if (length==3) std::swap(v[1],v[2]);
                    else std::swap(v[1],v[5]);
                    ++cursor;
                }
                index+=length;
            }
            if (!edited->custom_normals) update_normals(*edited, *obj.mesh);
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (scene.document_stamp!=scene_.document_stamp) throw Error("SceneChanged","Repeat the winding check");
            auto next=scene_;
            auto& target=find_object(next,params);
            target.source="mesh";
            target.mesh=std::move(edited);
            commit(std::move(next));
            result["applied"]=true;
            return result;
        }, {}});
    tools_.add({"mesh.edge_mask", "Inspect convex edge weights and support topology used by VertexWear and FBX.",
        arguments({{"id", id_schema}, {"include_mesh", {{"type", "boolean"}}}}, {"id"}), {{"type", "object"}}, true,
        [this](const Json& params, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, params);
            const auto& mesh = render_mesh(object);
            Json result{{"enabled", bool(object.wear_mesh)}, {"vertices", mesh->vertices.size()},
                        {"triangles", mesh->indices.size() / 3}, {"channel", "R"},
                        {"support_edges", mesh->indices.size() != effective_mesh(object)->indices.size()}};
            if (params.value("include_mesh", false)) {
                result["mesh"] = mesh_json(*mesh);
                auto& values = result["vertex_wear"] = Json::array();
                for (const auto& v : mesh->vertices) values.push_back(v.wear);
            }
            return result;
        }, {}});
    tools_.add({"mesh.edge_path", "Follow a quad edge loop or an opposite-edge ring on the base topology.",
        arguments({{"id", id_schema}, {"edges", edge_list}, {"kind", {{"enum", {"loop", "ring"}}}}},
                  {"id", "edges", "kind"}), {{"type", "object"}}, true,
        [this](const Json& params, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, params);
            const auto seeds = params.at("edges").get<std::vector<std::array<std::uint32_t, 2>>>();
            const auto edges = quad_edge_selection(*object.mesh, seeds, params.at("kind") == "ring");
            return Json{{"edges", edges}};
        }, {}});
    edit("mesh.transform_vertices", "Move, rotate or scale vertex indices or a region in object coordinates. "
        "Vertices sharing a position move together. Omit both to edit the whole mesh.",
        {{"id", id_schema}, {"vertices", index_list}, {"where", vertex_filter}, {"operation", {{"enum", {"translate", "rotate", "scale"}}}},
         {"value", vec_schema()}, {"pivot", vec_schema()},
         {"expected_content_revision", {{"type", "integer"}, {"minimum", 0}}}}, {"id", "operation", "value"},
        [](Scene& next, const Json& params) {
            if (params.value("expected_content_revision", next.content_revision) != next.content_revision)
                throw Error("SceneChanged", "The scene changed during the component transform");
            auto& object = find_object(next, params);
            if (object.design) throw Error("InvalidOperation", "Bake the design before editing mesh vertices");
            const auto operation = params.at("operation").get<std::string>();
            const auto value = vector(params.at("value"));
            const auto pivot = vector(params.value("pivot", array(vec3{})));
            glm::mat4 transform{1};
            if (operation == "translate") transform = glm::translate(transform, value);
            else if (operation == "rotate") {
                transform = glm::rotate(transform, glm::radians(value.z), vec3{0, 0, 1});
                transform = glm::rotate(transform, glm::radians(value.y), vec3{0, 1, 0});
                transform = glm::rotate(transform, glm::radians(value.x), vec3{1, 0, 0});
            } else {
                if (std::min({value.x, value.y, value.z}) <= 0)
                    throw Error("InvalidScale", "Scale factors must be positive");
                transform = glm::scale(transform, value);
            }
            auto mesh = std::make_shared<Mesh>(*object.mesh);
            const auto apply = [&](std::size_t index) {
                auto& point = mesh->vertices[index].position;
                point = pivot + vec3(transform * glm::vec4(point - pivot, 1));
                if (std::max({std::abs(point.x), std::abs(point.y), std::abs(point.z)}) > 100000)
                    throw Error("InvalidCoordinate", "Result exceeds the document coordinate range");
            };
            if (params.contains("vertices") && params.contains("where"))
                throw Error("InvalidSelection", "Choose vertices or a region");
            if (params.contains("vertices") || params.contains("where")) {
                // Hard edges and UV seams store one point several times. Move every copy or the surface opens.
                const auto points = coincident_vertices(*mesh);
                std::vector<bool> moved(mesh->vertices.size());
                if (params.contains("where")) {
                    const auto selected = select_vertices(object, params.at("where"));
                    if (selected.empty()) throw Error("InvalidSelection", "No vertex inside this region");
                    for (const auto index : selected) moved[points[index]] = true;
                } else for (const auto& item : params.at("vertices")) {
                    const auto index = item.get<std::size_t>();
                    if (index >= points.size()) throw Error("InvalidVertex", "Vertex index is outside the selected mesh");
                    moved[points[index]] = true;
                }
                std::vector<bool> touched(mesh->vertices.size());
                for (std::size_t i = 0; i < mesh->vertices.size(); ++i) if (moved[points[i]]) apply(i);
                for (std::size_t i = 0; i < mesh->indices.size(); i += 3) {
                    const auto* corner = mesh->indices.data() + i;
                    if (moved[points[corner[0]]] || moved[points[corner[1]]] || moved[points[corner[2]]])
                        for (int k = 0; k < 3; ++k) touched[points[corner[k]]] = true;
                }
                // Authored normals stay outside the edited faces.
                auto updated = *mesh;
                update_normals(updated, *object.mesh);
                for (std::size_t i = 0; i < mesh->vertices.size(); ++i)
                    if (touched[points[i]] || !mesh->custom_normals) mesh->vertices[i].normal = updated.vertices[i].normal;
            } else {
                for (std::size_t index = 0; index < mesh->vertices.size(); ++index) apply(index);
                const glm::mat3 linear(transform);
                for (auto& vertex : mesh->vertices) {
                    // Inverse transpose. The rotation is orthonormal and the scale is diagonal.
                    const auto normal = operation == "scale" ? vertex.normal / value : linear * vertex.normal;
                    if (glm::dot(normal, normal) > 1e-16f) vertex.normal = glm::normalize(normal);
                }
            }
            apply_sculpt_edit(object, std::move(mesh));
            object.source = "mesh";
            return describe(object);
        });
    const Json graph_node = {{"type", "integer"}, {"minimum", 1}, {"maximum", 100000000}};
    tools_.add({"graph.describe", "List native geometry operators, input counts and parameter defaults.",
         arguments(empty, {}), anything, true, [](const Json&, const cymcp::CallContext&) {
            auto result = Json::array();
            for (const auto& op : graph_operators())
                result.push_back({{"op", op.name}, {"label", op.label}, {"inputs", op.inputs},
                                  {"defaults", cymcp::parse_json(op.defaults)}});
            return Json{{"operators", std::move(result)}};
         }, {}});
    tools_.add({"graph.evaluate", "Inspect the output of a graph or a specific intermediate node.",
         arguments({{"id", id_schema}, {"graph", anything}, {"node", graph_node},
                    {"include_mesh", {{"type", "boolean"}}}}, {}), anything, true,
         [this](const Json& params, const cymcp::CallContext& context) {
            if (params.contains("id") == params.contains("graph"))
                throw Error("InvalidGraph", "Provide an object ID or a graph");
            const auto graph = [&] {
                if (params.contains("graph")) return params.at("graph");
                auto scene = snapshot();
                const auto& object = find_object(scene, params);
                if (object.source != "graph" || !object.design) throw Error("InvalidGraph", "Select a graph object");
                return *object.design;
            }();
            const auto mesh = evaluate_graph(graph, params.value("node", 0u), context.cancellation);
            auto low = mesh->vertices.front().position, high = low;
            for (const auto& vertex : mesh->vertices) {
                low = glm::min(low, vertex.position);
                high = glm::max(high, vertex.position);
            }
            auto result = Json{{"vertices", mesh->vertices.size()}, {"triangles", mesh->indices.size() / 3},
                               {"bounds", {{"min", array(low)}, {"max", array(high)}}}};
            if (params.value("include_mesh", false)) result["mesh"] = mesh_json(*mesh);
            return result;
         }, {}});
    tools_.add({"graph.set", "Create or edit a geometry node graph. Connected nodes are evaluated as one transaction.",
         arguments({{"id", id_schema}, {"name", name}, {"graph", anything}, {"position", vec_schema()}}, {}), anything, false,
         [this](const Json& params, const cymcp::CallContext& context) {
            std::shared_ptr<const Json> previous;
            const bool replace = params.contains("id");
            if (replace) {
                std::lock_guard lock(mutex_);
                const auto& object = find_object(scene_, params);
                if (object.source != "graph" || !object.design)
                    throw Error("InvalidOperation", "Only graph objects accept a graph");
                previous = object.design;
            }
            auto graph = params.contains("graph") ? params.at("graph") : sample_graph();
            const auto mesh = evaluate_graph(graph, 0, context.cancellation);
            std::lock_guard lock(mutex_);
            context.cancellation.check();
            auto next = scene_;
            if (!replace) {
                if (next.objects.size() >= max_objects) throw Error("SceneLimit", "Object limit reached");
                next.objects.emplace_back();
                next.objects.back().id = next_id_++;
                next.objects.back().source = "graph";
                next.objects.back().name = "Geometry graph";
            }
            auto& object = replace ? find_object(next, params) : next.objects.back();
            if (replace && object.design != previous)
                throw Error("SceneChanged", "The graph changed while it was evaluating");
            object.name = params.value("name", object.name);
            if (params.contains("position")) object.position = vector(params.at("position"));
            if (replace && !object.mesh->face_materials.empty() && mesh->indices == object.mesh->indices &&
                mesh->face_sizes == object.mesh->face_sizes) {
                auto updated = std::make_shared<Mesh>(*mesh);
                updated->face_materials = object.mesh->face_materials;
                object.mesh = std::move(updated);
            } else object.mesh = mesh;
            object.design = std::make_shared<Json>(std::move(graph));
            const auto id = next.selected = object.id;
            commit(std::move(next));
            return describe(find_object(scene_, Json{{"id", id}}));
         }, {}});
    const Json graph_layout_point{{"type", "array"}, {"items", numeric(-100000, 100000)},
                                  {"minItems", 2}, {"maxItems", 2}};
    edit("graph.layout", "Move graph nodes without reevaluating their geometry.",
         {{"id", id_schema}, {"nodes", {{"type", "array"}, {"minItems", 1}, {"maxItems", 64},
             {"items", arguments({{"id", graph_node}, {"position", graph_layout_point}}, {"id", "position"})}}}},
         {"id", "nodes"}, [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            if (object.source != "graph" || !object.design) throw Error("InvalidGraph", "Select a graph object");
            auto graph = *object.design;
            auto& nodes = graph.at("nodes");
            for (const auto& update : params.at("nodes")) {
                const auto node = std::ranges::find_if(nodes, [&](const Json& item) { return item.at("id") == update.at("id"); });
                if (node == nodes.end()) throw Error("InvalidGraph", "Cannot move a node that does not exist");
                (*node)["ui"] = update.at("position");
            }
            object.design = std::make_shared<Json>(std::move(graph));
            return describe(object);
         });
    edit("mesh.bevel","Round selected vertex-pair edges or convex edges at an angle threshold. Radius in metres. "
         "Edges can stay sharp by pair, box or zone. Reports the radius obtained and where it had to shrink.",
        {{"id",id_schema},{"edges",edge_list},{"radius",numeric(1e-6f,10000)},{"angle",numeric(0,180)},
         {"segments",{{"type","integer"},{"minimum",1},{"maximum",32}}},{"slot",slot_schema},
         {"protect",edge_list},
         {"protect_boxes",{{"type","array"},{"minItems",1},{"maxItems",4096},
             {"items",arguments({{"min",vec_schema()},{"max",vec_schema()}},{"min","max"})}}},
         {"protect_zone",{{"type","string"},{"minLength",1},{"maxLength",64}}},
         {"adaptive",{{"type","boolean"}}},{"clamp",{{"type","boolean"}}},{"smooth",{{"type","boolean"}}}},{"id","radius"},
        [](Scene& scene,const Json& p) {
            auto& obj=find_object(scene,p);
            if (obj.design || obj.decal || !obj.sculpt_levels.empty())
                throw Error("Bevel","Use a baked mesh without sculpt levels or decal binding");
            if (p.contains("angle") && p.contains("edges")) throw Error("Bevel","Choose edges or angle");
            std::optional<std::uint32_t> slot;
            if (p.contains("slot")) {
                target_material(obj,p);
                slot=p.at("slot").get<std::uint32_t>();
            }
            auto edges=p.value("edges",std::vector<std::array<std::uint32_t,2>>{});
            const double radius=p.at("radius").get<double>();
            const auto protect=p.value("protect",std::vector<std::array<std::uint32_t,2>>{});
            std::vector<unsigned char> held;
            if (p.contains("protect_boxes") || p.contains("protect_zone")) held.resize(obj.mesh->vertices.size());
            for (const auto& box:p.value("protect_boxes",Json::array())) {
                const auto low=vector(box.at("min")),high=vector(box.at("max"));
                for (std::size_t i=0;i<held.size();++i) {
                    const auto at=obj.mesh->vertices[i].position;
                    if (glm::all(glm::greaterThanEqual(at,low)) && glm::all(glm::lessThanEqual(at,high))) held[i]=1;
                }
            }
            if (p.contains("protect_zone")) {
                const auto weights=zone_weights(find_zone(obj,p.at("protect_zone")),held.size());
                for (std::size_t i=0;i<held.size();++i) if (weights[i]>=.5f) held[i]=1;
            }
            BevelResult bevel;
            int attempts=0;
            try {
                double trial=radius;
                for (;;) {
                    ++attempts;
                    bevel=bevel_mesh(*obj.mesh,obj.scale,trial,p.value("segments",4u),p.value("angle",30.),
                                     edges,p.value("clamp",true),p.value("smooth",true),slot,{protect,held});
                    if (!p.value("adaptive",false)) break;
                    const auto check=analyze_topology(bevel.mesh,Json{{"limit",4},{"intersections",true}},{}).at("welded");
                    if (check.at("self_intersections")==0 && check.at("degenerate_triangles")==0 &&
                        check.at("non_manifold_edges")==0) break;
                    trial=bevel.radius*.5;
                    if (attempts>=8 || trial<1.e-6)
                        throw Error("Bevel","No safe radius found. Inspect input topology and edge selection");
                }
                project_channels(obj.mesh,bevel.mesh);
            } catch (const std::logic_error& e) { throw Error("Bevel",e.what()); }
            obj.source="mesh";
            obj.mesh=std::make_shared<Mesh>(std::move(bevel.mesh));
            auto result=describe(obj);
            result["attempts"]=attempts;
            result["beveled_edges"]=bevel.edges;
            if (!obj.mesh->colors.empty() || !obj.mesh->uv1.empty())
                result["attribute_transfer"]="nearest_surface";
            result["radius"]=bevel.radius;
            result["radius_max"]=bevel.largest;
            result["clamped"]=bevel.radius<radius;
            result["protected_edges"]=bevel.kept;
            if (!bevel.limits.empty()) {
                auto list=Json::array();
                for (const auto& limit:bevel.limits) {
                    if (list.size()==64) break;
                    list.push_back({{"edge",limit.edge},{"position",array(limit.position)},
                                    {"allowed",limit.allowed},{"radius",limit.radius}});
                }
                result["reduced_edges"]=bevel.limits.size();
                locate_samples(obj,list);
                result["reduced"]=std::move(list);
            }
            return result;
        });
    edit("mesh.bake", "Convert a parametric, CAD, BIM or graph object to an editable triangle mesh.",
         {{"id", id_schema}}, {"id"}, [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            object.source = "mesh";
            object.design.reset();
            return describe(object);
         });
    edit("mesh.subdivide", "Add an editable subdivision above the highest sculpt level, retaining existing detail.",
         {{"id", id_schema}}, {"id"}, [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            if (object.design) throw Error("InvalidOperation", "Bake the object before adding sculpt levels");
            if (object.sculpt_levels.empty()) object.sculpt_levels.push_back(object.mesh);
            if (object.sculpt_levels.size() == 8) throw Error("MeshLimit", "Sculpt level limit reached");
            object.mesh = std::make_shared<Mesh>(subdivide(*object.sculpt_levels.back()));
            object.sculpt_levels.push_back(object.mesh);
            object.sculpt_level = object.sculpt_levels.size() - 1;
            object.source = "mesh";
            return describe(object);
         });
    edit("mesh.sculpt_delete_higher", "Remove levels above the active sculpt level. Can be undone.",
         {{"id", id_schema}}, {"id"}, [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            if (object.sculpt_levels.size() <= object.sculpt_level + 1)
                throw Error("InvalidLevel", "No higher sculpt levels");
            object.sculpt_levels.resize(object.sculpt_level + 1);
            return describe(object);
         });
    edit("mesh.sculpt_level", "Select the active level of the sculpt mesh.",
         {{"id", id_schema}, {"level", {{"type", "integer"}, {"minimum", 0}, {"maximum", 7}}}},
         {"id", "level"}, [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            const auto level = params.at("level").get<std::size_t>();
            if (level >= object.sculpt_levels.size()) throw Error("InvalidLevel", "Sculpt level does not exist");
            object.sculpt_level = level;
            object.mesh = object.sculpt_levels[level];
            return describe(object);
         });
    const Json dab{{"type", "object"}, {"properties", {{"center", vec_schema()}, {"pressure", numeric(0, 1)},
                                                        {"motion", vec_schema()}}},
                   {"required", {"center"}}, {"additionalProperties", false}};
    edit("mesh.stroke", "Apply a pressure-sensitive sculpt stroke as one undoable edit.",
         {{"id", id_schema}, {"brush", {{"enum", {"inflate", "clay", "flatten", "smooth", "mask", "pinch", "crease",
             "grab", "clay_buildup", "scrape", "draw_sharp", "polish"}}}},
          {"radius", numeric(0.001f, 10000)}, {"strength", numeric(-1000, 1000)},
          {"expected_content_revision", {{"type", "integer"}, {"minimum", 0}}},
          {"symmetry", {{"type", "integer"}, {"minimum", 0}, {"maximum", 7}}},
          {"dabs", {{"type", "array"}, {"items", dab}, {"minItems", 1}, {"maxItems", 4096}}}},
         {"id", "brush", "radius", "strength", "dabs"}, [](Scene& next, const Json& params) {
            if (params.value("expected_content_revision", next.content_revision) != next.content_revision)
                throw Error("SceneChanged", "The scene changed during the stroke");
            auto& object = find_object(next, params);
            if (object.design) throw Error("InvalidOperation", "Bake the object before sculpting");
            std::vector<BrushDab> dabs;
            for (const auto& dab : params.at("dabs"))
                dabs.push_back({vector(dab.at("center")), dab.value("pressure", 1.0f),
                                dab.contains("motion") ? vector(dab.at("motion")) : glm::vec3{}});
            const auto brush = params.at("brush").get<std::string>();
            auto mesh = std::make_shared<Mesh>(brush == "mask" ? *object.mesh : *sculpt_source(object));
            if (!sculpt_stroke(*mesh, dabs, brush,
                              params.at("radius").get<float>(), params.at("strength").get<float>(),
                              params.value("symmetry", 0u)))
                throw Error("EmptyBrushStroke", "No editable vertices under the brush");
            if (brush == "mask") apply_sculpt_edit(object, std::move(mesh), false);
            else sculpt_target(object, std::move(mesh));
            object.source = "mesh";
            return describe(object);
         });
    edit("mesh.clear_mask", "Clear the active sculpt mask.", {{"id", id_schema}}, {"id"},
         [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            if (object.design) throw Error("InvalidOperation", "Bake the object before sculpting");
            if (std::ranges::none_of(object.mesh->vertices, [](const auto& vertex) { return vertex.mask > 0; })) return describe(object);
            auto mesh = std::make_shared<Mesh>(*object.mesh);
            for (auto& vertex : mesh->vertices) vertex.mask = 0;
            apply_sculpt_edit(object, std::move(mesh), false);
            return describe(object);
         });
    edit("mesh.filter_mask", "Invert, fill, smooth or sharpen the active sculpt mask.",
         {{"id", id_schema}, {"method", {{"enum", {"invert", "fill", "smooth", "sharpen"}}}}}, {"id", "method"},
         [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            if (object.design) throw Error("InvalidOperation", "Bake the object before sculpting");
            auto mesh = std::make_shared<Mesh>(*object.mesh);
            sculpt_mask_filter(*mesh, params.at("method").get<std::string>());
            apply_sculpt_edit(object, std::move(mesh), false);
            return describe(object);
         });
    edit("mesh.extract_mask", "Extract the masked region as a separate mesh with optional shell thickness.",
         {{"id", id_schema}, {"threshold", numeric(.001f, 1.f)}, {"thickness", numeric(0.f, 10.f)}}, {"id"},
         [this](Scene& next, const Json& params) {
            if (next.objects.size() >= max_objects) throw Error("SceneLimit", "Object limit reached");
            const auto& source = find_object(next, params);
            if (source.design) throw Error("InvalidOperation", "Bake the object before extracting a sculpt mask");
            auto mesh = extract_sculpt_mask(*source.mesh, params.value("threshold", .5f), params.value("thickness", 0.f));
            if (mesh.indices.empty()) throw Error("EmptyMask", "Paint a mask above the extraction threshold");
            Object region;
            region.id = next_id_++;
            region.name = "Mask extract";
            region.source = "mesh";
            region.mesh = std::make_shared<Mesh>(std::move(mesh));
            region.material.color = source.material.color;
            set_object_pose(region, object_pose(source));
            next.selected = region.id;
            next.objects.push_back(std::move(region));
            return describe(next.objects.back());
         });
    tools_.add({"mesh.blender_edit", "Apply Blender's core mesh functions to the selected geometry.",
        arguments({{"id", id_schema}, {"method", {{"enum", {"bevel", "decimate", "subdivision", "remesh",
            "uv", "union", "cut", "intersect", "extrude", "inset", "solidify", "mirror", "weld", "smooth",
            "subdivide_edges", "delete_faces", "delete_edges", "delete_vertices", "bisect", "recalculate_normals",
            "bridge_edges", "fill_holes", "loop_cut"}}}}, {"uv_margin",numeric(0,.25f)}, {"value", numeric(-1000, 1000)},
            {"operand", id_schema}, {"faces", index_list}, {"vertices", index_list},
            {"edges", edge_list},
            {"axis", {{"enum", {"x", "y", "z"}}}}, {"offset", numeric(-100000, 100000)},
            {"side", {{"enum", {"both", "positive", "negative"}}}}, {"cap", {{"type", "boolean"}}},
            {"weld_seams", {{"type", "boolean"}}}, {"depth", numeric(-1000, 1000)},
            {"twist", {{"type", "integer"}, {"minimum", -200}, {"maximum", 200}}},
            {"sides", {{"type", "integer"}, {"minimum", 0}, {"maximum", 500}}},
            {"segments", {{"type", "integer"}, {"minimum", 1}, {"maximum", 12}}}},
            {"id", "method"}), {{"type", "object"}}, false,
        [this](const Json& params, const cymcp::CallContext& context) {
            auto before = snapshot();
            const auto& object = find_object(before, params);
            if (object.design) throw Error("InvalidOperation", "Bake the design before running mesh operations");
            const auto method = params.at("method").get<std::string>();
            if (params.contains("value")) {
                const auto amount = params.at("value").get<float>();
                if (std::abs(amount) < .00001f || (amount < 0 && method != "extrude" && method != "inset" && method != "solidify"))
                    throw Error("MeshValue", "The operation needs a nonzero amount within its supported range");
            }
            if (method == "uv" || method == "remesh") {
                const auto painted = [](const Material& mat) { return mat.paint && !mat.paint->empty_pixels(); };
                if (painted(object.material) || std::ranges::any_of(object.extra_materials, painted))
                    throw Error("PaintUV", "Clear the paint layers before changing the UV layout");
            }
            const bool boolean = method == "union" || method == "cut" || method == "intersect";
            Json request = params;
            request["action"] = "edit";
            auto base = object;
            if (boolean && base.modifier_mesh) {
                base.modifier_mesh.reset();
                update_pose_mesh(base);
            }
            // The normals tell hard edges from smooth ones.
            request["mesh"] = mesh_json(*(boolean ? effective_mesh(base) : object.mesh), true);
            if ((method == "extrude" || method == "inset" || method == "delete_faces") && !params.contains("faces"))
                throw Error("MissingSelection", "Choose one or more faces");
            if ((method == "subdivide_edges" || method == "delete_edges" || method == "bridge_edges" ||
                 method == "loop_cut") && !params.contains("edges"))
                throw Error("MissingSelection", "Choose one or more edges");
            if (method == "delete_vertices" && !params.contains("vertices"))
                throw Error("MissingSelection", "Choose one or more vertices");
            if (boolean) {
                if (!params.contains("operand")) throw Error("MissingOperand", "Choose another mesh for the boolean");
                const auto& operand = find_object(before, {{"id", params.at("operand")}});
                if (operand.id == object.id) throw Error("InvalidOperation", "Choose a different boolean operand");
                request["operand"] = mesh_json(*effective_mesh(operand), true);
                request["operand"]["position"] = array(operand.position - object.position);
            }
            const auto blender = blender_executable();
            if (blender.empty()) throw Error("BlenderNotFound", "Blender is needed to run this mesh operation");
            const auto result = run_worker(resources_, "blender_tools.py", request, context, blender);
            auto mesh = read_mesh(result);
            if (boolean && object.pose_mesh) {
                auto local = std::make_shared<Mesh>(*mesh);
                const auto axes = object_orientation(object.rotation);
                for (auto& vertex : local->vertices) {
                    vertex.position = object_to_local(object, vertex.position);
                    // The transpose of the rotation and scale that placed the object.
                    const auto normal = (glm::conjugate(axes) * vertex.normal) * object.scale;
                    if (glm::dot(normal, normal) > 1e-16f) vertex.normal = glm::normalize(normal);
                }
                if (!local->custom_normals) update_normals(*local, *mesh);
                mesh = std::move(local);
            }
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (scene_.content_revision != before.content_revision)
                throw Error("SceneConflict", "Scene changed during Blender evaluation");
            Scene next = scene_;
            auto& edited = find_object(next, params);
            edited.source = "mesh";
            edited.mesh = std::move(mesh);
            edited.sculpt_levels.clear();
            validate_slots(edited);
            edited.sculpt_level = 0;
            auto response = describe(edited);
            commit(std::move(next));
            return response;
        }, {}});
}

#include "session_paint.inl"
#include "session_physics.inl"
#include "session_animation.inl"
#include "session_rig.inl"
#include "session_character.inl"
#include "session_photo_tools.inl"
#include "session_face.inl"
#include "session_face_bake.inl"
#include "session_unreal_update.inl"
#include "session_shape_tools.inl"
#include "session_modifiers.inl"
#include "session_retopology.inl"

} // namespace meshshade
