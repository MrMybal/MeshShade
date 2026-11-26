// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include "meshshade/textures.hpp"
#include "meshshade/paint.hpp"
#include "meshshade/physics.hpp"
#include "meshshade/animation.hpp"
#include "meshshade/rig.hpp"
#include "meshshade/modifiers.hpp"
#include "meshshade/retopology.hpp"
#include <cymcp/core.hpp>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace meshshade {

struct Material {
    glm::vec3 color{0.16f, 0.68f, 0.64f};
    float roughness = 0.30f;
    float metallic = 0.25f;
    std::shared_ptr<const cymcp::Json> shaderixel;
    std::shared_ptr<const TextureSet> textures;
    std::shared_ptr<const cymcp::Json> texture_files;
    std::shared_ptr<const PaintStack> paint;
    std::shared_ptr<const TextureSet> unpainted_textures;

    glm::vec3 render_color() const { return paint && paint->has(PaintChannel::color) ? glm::vec3(1) : color; }
    float render_roughness() const { return paint && paint->has(PaintChannel::roughness) ? 1 : roughness; }
    float render_metallic() const { return paint && paint->has(PaintChannel::metallic) ? 1 : metallic; }
};

struct Object {
    std::uint64_t id{};
    std::string name, source;
    glm::vec3 dimensions{1.0f};
    glm::vec3 position{};
    glm::vec3 rotation{};
    glm::vec3 scale{1};
    glm::vec3 array_step{1.5f, 0, 0};
    std::uint32_t array_count = 1;
    Material material;
    std::shared_ptr<const Mesh> mesh;
    std::shared_ptr<const Mesh> modifier_mesh;
    std::shared_ptr<const Mesh> pose_mesh;
    std::shared_ptr<const Mesh> deformed_mesh;
    std::shared_ptr<const cymcp::Json> design;
    std::vector<std::shared_ptr<const Mesh>> sculpt_levels;
    std::size_t sculpt_level{};
    std::shared_ptr<const cymcp::Json> body;
    std::shared_ptr<const std::vector<TransformKey>> keys;
    std::shared_ptr<const Rig> rig;
    std::shared_ptr<const Rig> modifier_rig;
    std::shared_ptr<const std::vector<Modifier>> modifiers;
    bool show_skin_weights{};
    bool visible{true};
};

inline const std::shared_ptr<const Mesh>& modified_mesh(const Object& object) {
    return object.modifier_mesh ? object.modifier_mesh : object.mesh;
}
inline const std::shared_ptr<const Mesh>& local_mesh(const Object& object) {
    return object.deformed_mesh ? object.deformed_mesh : modified_mesh(object);
}
inline const std::shared_ptr<const Mesh>& effective_mesh(const Object& object) {
    return object.pose_mesh ? object.pose_mesh : local_mesh(object);
}

struct Light {
    std::string kind = "off";
    glm::vec3 vector{};
    glm::vec3 color{1};
    float intensity{};
    float radius = 0.2f;
    bool operator==(const Light&) const = default;
};

struct Scene {
    std::vector<Object> objects;
    std::uint64_t selected{};
    std::uint64_t revision{};
    std::uint64_t content_revision{};
    std::uint64_t display_revision{};
    std::uint64_t document_stamp{};
    std::array<Light, 8> lights{{Light{"sun", {-0.6f, -0.8f, 1.5f}, {1, 1, 1}, 1.2f}}};
    float sky = 1;
    std::shared_ptr<const PhysicsCache> physics;
    std::shared_ptr<const Retopology> retopology;
    AnimationRange animation;
};

struct ViewportState {
    glm::vec3 target{0, 0, 1.0f};
    float yaw = -1.20f, pitch = 0.42f, distance = 6.7f;
    bool path_preview = false;
    std::string workspace = "model";
    std::string paint_layout = "model";
    int physics_frame = 0;
    int animation_frame = 1;
    std::string animation_panel = "keys";
    std::string model_panel = "tools";
};

// One Session owns a document and the typed tools for every client of that document.
class Session {
public:
    static constexpr const char* controlled_mcp_principal = "meshshade:controlled-mcp";
    explicit Session(std::filesystem::path resources = {}, bool control_mcp_operations = false);
    Scene snapshot() const;
    ViewportState viewport() const;
    std::uint64_t document_stamp() const;
    const cymcp::Registry& tools() const { return tools_; }
    void register_extension(cymcp::Operation operation);
    std::shared_ptr<const MeshSurface> surface_for(const Object& object) const;

private:
    void commit(Scene next);
    void register_tools();
    void register_engineering();
    void register_modeling();
    void register_modifiers();
    void register_retopology();
    void register_paint();
    void register_physics();
    void register_animation();
    void register_rig();
    void register_plugins();

    std::filesystem::path resources_;
    mutable std::mutex mutex_;
    mutable std::mutex surface_mutex_;
    mutable std::shared_ptr<const MeshSurface> surface_;
    Scene scene_;
    ViewportState viewport_;
    std::vector<Scene> undo_, redo_;
    std::uint64_t next_id_ = 1;
    std::uint64_t next_document_stamp_ = 1;
    cymcp::Registry tools_;
};

} // namespace meshshade
