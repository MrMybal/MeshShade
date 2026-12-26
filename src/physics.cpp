// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/physics.hpp"
#include "meshshade/session.hpp"
#include "schema.hpp"

#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace meshshade {
namespace {
using cymcp::Json;
using cymcp::Error;
using glm::vec3;

Json xyz(vec3 v) { return {v.x, v.y, v.z}; }

float component(const Json& value, float limit) {
    if (!value.is_number()) throw Error("PhysicsCache", "Expected a numeric simulation sample");
    const auto result = value.get<float>();
    if (!std::isfinite(result) || std::abs(result) > limit)
        throw Error("PhysicsCache", "A simulation sample exceeded its numeric range");
    return result;
}

vec3 point(const Json& value) {
    if (!value.is_array() || value.size() != 3) throw Error("PhysicsCache", "Expected a simulation vector");
    return {component(value[0], 400000), component(value[1], 400000), component(value[2], 400000)};
}

int integer(const Json& value, int minimum, int maximum) {
    if (!value.is_number_integer()) throw Error("PhysicsCache", "Expected an integer simulation setting");
    const double result = value.get<double>();
    if (result < minimum || result > maximum) throw Error("PhysicsCache", "Invalid frame count or frame rate");
    return static_cast<int>(result);
}

Mesh particle_mesh(std::span<const vec3> positions, float size) {
    constexpr vec3 corners[]{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    constexpr std::uint32_t faces[]{4, 0, 2, 4, 2, 1, 4, 1, 3, 4, 3, 0, 5, 2, 0, 5, 1, 2, 5, 3, 1, 5, 0, 3};
    Mesh mesh;
    mesh.vertices.reserve(positions.size() * std::size(corners));
    mesh.indices.reserve(positions.size() * std::size(faces));
    for (const auto center : positions) {
        const auto start = static_cast<std::uint32_t>(mesh.vertices.size());
        for (const auto normal : corners) mesh.vertices.push_back({center + normal * size, normal});
        for (const auto index : faces) mesh.indices.push_back(start + index);
    }
    return mesh;
}
} // namespace

Json physics_body_schema() {
    const auto range = number_schema;
    const auto limit = [](int low, int high) {
        return Json{{"type", "integer"}, {"minimum", low}, {"maximum", high}};
    };
    return {{"type", "object"}, {"required", {"kind"}}, {"additionalProperties", false},
        {"properties", {
            {"kind", {{"enum", {"none", "rigid", "collider", "cloth", "soft", "particles", "fluid_domain", "fluid_source"}}}},
            {"shape", {{"enum", {"convex", "box", "sphere", "mesh"}}}},
            {"pin", {{"enum", {"none", "top_y", "top_z", "corners"}}}},
            {"mass", range(.001f, 10000)}, {"friction", range(0, 1)}, {"bounce", range(0, 1)},
            {"damping", range(0, 1)}, {"stiffness", range(0, 1)}, {"pressure", range(0, 100)},
            {"margin", range(.001f, .5f)}, {"self_collision", {{"type", "boolean"}}},
            {"joint", {{"enum", {"fixed", "hinge", "point", "spring"}}}},
            {"joint_target", {{"type", "integer"}, {"minimum", 1}, {"maximum", 9007199254740991ULL}}},
            {"particle_count", limit(1, 1024)}, {"particle_radius", range(.003f, 2)},
            {"particle_speed", range(0, 50)}, {"particle_spread", range(0, 1)},
            {"fluid_type", {{"enum", {"liquid", "smoke", "fire"}}}},
            {"fluid_resolution", limit(16, 48)}, {"fluid_threshold", range(.01f, 1)},
            {"fluid_density", range(0, 1)}, {"fluid_temperature", range(-1, 5)}, {"fluid_inflow", {{"type", "boolean"}}}}}};
}

bool same_physics_inputs(const Scene& a, const Scene& b) {
    if (a.objects.size() != b.objects.size()) return false;
    return std::ranges::equal(a.objects, b.objects, [](const Object& lhs, const Object& rhs) {
        if (lhs.body != rhs.body) return false;
        if (!lhs.body) return true;
        return lhs.id == rhs.id && object_pose(lhs) == object_pose(rhs) && modified_mesh(lhs) == modified_mesh(rhs) &&
               lhs.array_count == rhs.array_count && lhs.array_step == rhs.array_step;
    });
}

std::shared_ptr<const PhysicsCache> read_physics_cache(const Scene& scene, const Json& data) {
    auto cache = std::make_shared<PhysicsCache>();
    cache->fps = integer(data.at("fps"), 12, 60);
    cache->frames = integer(data.at("frames"), 2, physics_max_frames);
    if (!data.at("settings").is_object()) throw Error("PhysicsCache", "Invalid simulation settings");
    cache->settings = data.at("settings");
    integer(cache->settings.at("substeps"), 1, 25);
    integer(cache->settings.at("iterations"), 1, 100);
    for (const auto* key : {"gravity", "wind"}) {
        const auto& values = cache->settings.at(key);
        if (!values.is_array() || values.size() != 3) throw Error("PhysicsCache", "Invalid simulation force");
        for (const auto& value : values) component(value, std::string_view(key) == "wind" ? 100.f : 50.f);
    }
    const auto& entries = data.at("tracks");
    if (!entries.is_array() || entries.empty() || entries.size() > 64)
        throw Error("PhysicsCache", "Invalid number of simulation tracks");
    std::unordered_set<std::uint64_t> ids;
    std::size_t total{};
    for (const auto& entry : entries) {
        PhysicsTrack track;
        const auto& id = entry.at("id");
        if (!id.is_number_integer()) throw Error("PhysicsCache", "Invalid simulation object ID");
        track.id = id.get<std::uint64_t>();
        const auto object = std::ranges::find(scene.objects, track.id, &Object::id);
        if (object == scene.objects.end() || !object->body || !ids.insert(track.id).second)
            throw Error("PhysicsCache", "The simulation actor is missing or repeated");
        track.kind = entry.at("kind").get<std::string>();
        if (track.kind != object->body->at("kind").get_ref<const std::string&>() ||
            (track.kind != "rigid" && track.kind != "cloth" && track.kind != "soft" &&
             track.kind != "particles" && track.kind != "fluid_domain"))
            throw Error("PhysicsCache", "The simulation track does not match its actor");
        const auto& samples = entry.at("samples");
        if (!samples.is_array() || samples.size() != static_cast<std::size_t>(cache->frames))
            throw Error("PhysicsCache", "The simulation track has incomplete frames");
        track.samples.reserve(samples.size());
        for (const auto& pose : samples) {
            PhysicsSample sample;
            if (track.kind == "rigid") {
                sample.position = point(pose.at("position"));
                const auto& q = pose.at("rotation");
                if (!q.is_array() || q.size() != 4) throw Error("PhysicsCache", "Invalid rigid-body orientation");
                const glm::quat orientation{component(q[0], 1.01f), component(q[1], 1.01f),
                                            component(q[2], 1.01f), component(q[3], 1.01f)};
                if (std::abs(glm::length(orientation) - 1) > .01f)
                    throw Error("PhysicsCache", "Non-unit rigid-body orientation");
                sample.rotation = glm::normalize(orientation);
            } else {
                const auto& positions = pose.at("positions");
                const bool particles = track.kind == "particles";
                const bool fluid = track.kind == "fluid_domain";
                if (!positions.is_array() || (!fluid && positions.empty()) ||
                    (fluid ? positions.size() > 65'536 :
                     particles ? positions.size() > 1024 : positions.size() != effective_mesh(*object)->vertices.size()))
                    throw Error("PhysicsCache", "The simulation mesh changed topology");
                total += positions.size();
                if (total > physics_max_samples) throw Error("PhysicsCache", "Too many cached vertex samples");
                sample.vertices.reserve(positions.size());
                for (const auto& vertex : positions) sample.vertices.push_back(point(vertex));
                if (fluid) {
                    const auto& faces = pose.at("triangles");
                    if (!faces.is_array() || faces.size() % 3 || faces.size() > 12 * positions.size() ||
                        (positions.empty() != faces.empty()))
                        throw Error("PhysicsCache", "Invalid fluid mesh topology");
                    sample.triangles.reserve(faces.size());
                    for (const auto& index : faces)
                        sample.triangles.push_back(static_cast<std::uint32_t>(integer(index, 0, static_cast<int>(positions.size()) - 1)));
                }
            }
            track.samples.push_back(std::move(sample));
        }
        cache->tracks.push_back(std::move(track));
    }
    return cache;
}

Json describe_physics_cache(const PhysicsCache& cache, bool include_samples) {
    auto tracks = Json::array();
    for (const auto& track : cache.tracks) {
        Json out{{"id", track.id}, {"kind", track.kind}};
        if (include_samples) {
            auto samples = Json::array();
            for (const auto& pose : track.samples) {
                if (track.kind == "rigid")
                    samples.push_back({{"position", xyz(pose.position)}, {"rotation",
                        {pose.rotation.w, pose.rotation.x, pose.rotation.y, pose.rotation.z}}});
                else {
                    auto positions = Json::array();
                    positions.get_ref<Json::array_t&>().reserve(pose.vertices.size());
                    for (const auto& vertex : pose.vertices) positions.push_back(xyz(vertex));
                    samples.push_back({{"positions", std::move(positions)}});
                    if (track.kind == "fluid_domain") samples.back()["triangles"] = pose.triangles;
                }
            }
            out["samples"] = std::move(samples);
        }
        tracks.push_back(std::move(out));
    }
    return {{"fps", cache.fps}, {"frames", cache.frames}, {"settings", cache.settings}, {"tracks", std::move(tracks)}};
}

bool apply_physics_sample(Object& object, const PhysicsTrack& track, int frame) {
    if (frame <= 0 || static_cast<std::size_t>(frame) > track.samples.size()) return false;
    const auto& pose = track.samples[static_cast<std::size_t>(frame - 1)];
    const auto neutral = object.mesh;
    if (track.kind == "particles") {
        object.mesh = std::make_shared<Mesh>(particle_mesh(pose.vertices, object.body->value("particle_radius", .04f)));
    } else if (track.kind == "fluid_domain") {
        auto mesh = std::make_shared<Mesh>();
        mesh->vertices.reserve(pose.vertices.size());
        for (const auto position : pose.vertices) mesh->vertices.push_back({position});
        mesh->indices = pose.triangles;
        if (!mesh->vertices.empty()) calculate_normals(*mesh);
        object.mesh = std::move(mesh);
    } else {
        auto mesh = std::make_shared<Mesh>(*effective_mesh(object));
        if (track.kind == "rigid") {
            object.position = pose.position;
            for (auto& vertex : mesh->vertices) {
                vertex.position = pose.rotation * vertex.position;
                vertex.normal = pose.rotation * vertex.normal;
            }
        } else {
            for (std::size_t i = 0; i < mesh->vertices.size(); ++i) mesh->vertices[i].position = pose.vertices[i];
            update_normals(*mesh, *effective_mesh(object));
        }
        object.mesh = std::move(mesh);
    }
    // The sample already holds the morphs that were active during the bake.
    if (!object.morphs.empty() && !same_topology(*neutral, *object.mesh)) object.morphs.clear();
    for (auto& morph : object.morphs) morph.weight = 0;
    object.morph_mesh.reset();
    object.source = "mesh";
    object.rotation = {};
    object.scale = glm::vec3(1);
    object.pose_mesh.reset();
    if (object.modifier_rig) object.rig = object.modifier_rig;
    object.modifiers.reset();
    object.modifier_mesh.reset();
    object.modifier_rig.reset();
    object.design.reset();
    object.sculpt_levels.clear();
    object.sculpt_level = 0;
    return true;
}

Scene sample_physics(Scene scene, int frame) {
    if (!scene.physics || frame < 1 || frame > scene.physics->frames) return scene;
    for (const auto& track : scene.physics->tracks) {
        const auto object = std::ranges::find(scene.objects, track.id, &Object::id);
        if (object != scene.objects.end()) apply_physics_sample(*object, track, frame);
    }
    std::erase_if(scene.objects, [](const Object& object) {
        return object.mesh->vertices.empty() || (object.body && object.body->at("kind") == "fluid_source");
    });
    if (std::ranges::find(scene.objects, scene.selected, &Object::id) == scene.objects.end()) scene.selected = 0;
    scene.revision = (scene.revision << 8) ^ (1ULL << 63) ^ static_cast<std::uint64_t>(frame);
    scene.content_revision = (scene.content_revision << 8) ^ (1ULL << 63) ^ static_cast<std::uint64_t>(frame);
    return scene;
}

} // namespace meshshade
