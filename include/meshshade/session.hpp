// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include "meshshade/workers.hpp"
#include "meshshade/textures.hpp"
#include "meshshade/paint.hpp"
#include "meshshade/physics.hpp"
#include "meshshade/animation.hpp"
#include "meshshade/character_fit.hpp"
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

namespace cymcp { class PrivateFile; }
namespace meshshade {
cymcp::Json thickness_grid(const Mesh&,const cymcp::Json&,const cymcp::Cancellation&);
cymcp::Json check_deformation(const Mesh&,Mesh&,bool,const cymcp::Cancellation&);
cymcp::Json patch_uv(Mesh&,const cymcp::Json&,const cymcp::Cancellation&);
cymcp::Json raster_quality(const Mesh&,int,const cymcp::Cancellation&);
Mesh simplify_level(const Mesh&, double ratio, double sharp, const cymcp::Cancellation&);
Mesh volume_surface(const Mesh&, const cymcp::Json&, cymcp::Json& report, const cymcp::Cancellation&, const Mesh* operand=nullptr);
std::vector<std::uint32_t> orientation_plan(const Mesh& mesh, const cymcp::Cancellation& cancellation);
cymcp::Json analyze_topology(const Mesh& mesh, const cymcp::Json& options, const cymcp::Cancellation& cancellation);

// Shared Shaderixel mask inputs, independently editable per material slot.
// Paint, Roughness and Metallic use the normal Material controls.
struct Coating {
    std::string parent = "/Game/Materials/M_Coating";
    float vertex_wear{};
    glm::vec3 alloy{.31f, .28f, .234f}, oxide{.115f, .05f, .024f};
    struct Scalar { const char* name; float initial, maximum; };
    static constexpr Scalar controls[] = {
        {"Tile", 1, 256}, {"MacroScale", .48f, 256}, {"Wear", .29f, 1}, {"Scuffs", .72f, 1},
        {"Dust", .62f, 1}, {"Runoff", .38f, 1}, {"DetailTile", 1.8f, 256}, {"NormalStrength", .71f, 3},
        {"ExposedMetal", .92f, 1}, {"Polish", .32f, 1}, {"DustRoughness", .87f, 1},
        {"RoughnessVariation", .28f, 1}, {"Glow", 0, 12}
    };
    std::array<float, std::size(controls)> values{};
    Coating() {
        for (std::size_t i = 0; i < values.size(); ++i) values[i] = controls[i].initial;
    }
};

struct ShaderixelLink {
    using Stamp = std::pair<std::filesystem::file_time_type, std::uintmax_t>;
    using Files = std::array<Stamp, 4>;
    std::filesystem::path source;
    Files loaded{}, pending{};
};

struct Parallax {
    float depth = 0.f;
    int min_steps = 8, max_steps = 32;
    bool operator==(const Parallax&) const = default;
};

struct Material {
    glm::vec3 color{0.16f, 0.68f, 0.64f};
    float roughness = 0.30f;
    float metallic = 0.25f;
    std::shared_ptr<const cymcp::Json> shaderixel;
    std::shared_ptr<const TextureSet> textures;
    std::shared_ptr<const cymcp::Json> texture_files;
    std::shared_ptr<const cymcp::Json> gltf;
    std::shared_ptr<const PaintStack> paint;
    std::shared_ptr<const TextureSet> unpainted_textures;

    std::string name;
    Parallax parallax;
    std::shared_ptr<const Coating> coating;
    // Explicit, session-only watches. Opening a document cannot start live I/O.
    std::shared_ptr<ShaderixelLink> link;
    bool operator==(const Material&) const = default;

    glm::vec3 render_color() const { return paint && paint->has(PaintChannel::color) ? glm::vec3(1) : color; }
    float render_roughness() const { return paint && paint->has(PaintChannel::roughness) ? 1 : roughness; }
    float render_metallic() const { return paint && paint->has(PaintChannel::metallic) ? 1 : metallic; }
};

// A zero receiver denotes an independent UV mesh. Otherwise +Z points out
// of the receiving surface and dimensions specify the full projector volume.
struct Decal {
    std::uint64_t target{};
    float opacity{1}, offset{.001f}, angle{80};
    int order{};
    bool operator==(const Decal&) const = default;
};

struct ModuleSocket {
    std::string name, type, polarity;
    glm::vec3 position, normal, up;
    bool operator==(const ModuleSocket&) const = default;
};

struct Object {
    std::uint64_t id{};
    std::uint64_t instance_of{}, lod_of{};
    float lod_distance{};
    std::string name, source;
    glm::vec3 dimensions{1.0f};
    glm::vec3 position{};
    glm::vec3 rotation{};
    glm::vec3 scale{1};
    glm::vec3 array_step{1.5f, 0, 0};
    std::uint32_t array_count = 1;
    Material material;
    std::optional<Decal> decal;
    std::vector<Material> extra_materials;
    std::vector<ModuleSocket> sockets;

    std::size_t material_count() const { return 1 + extra_materials.size(); }
    const Material& material_at(std::size_t slot) const { return slot ? extra_materials.at(slot - 1) : material; }
    Material& material_at(std::size_t slot) { return slot ? extra_materials.at(slot - 1) : material; }

    std::shared_ptr<const Mesh> mesh;
    std::vector<MorphTarget> morphs;
    std::string morph_edit;
    std::shared_ptr<const Mesh> morph_mesh;
    std::shared_ptr<const Mesh> modifier_mesh;
    std::shared_ptr<const Mesh> pose_mesh;
    std::shared_ptr<const Mesh> deformed_mesh;
    std::weak_ptr<const Mesh> wear_source;
    std::shared_ptr<const Mesh> wear_mesh;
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

inline const std::shared_ptr<const Mesh>& morphed_mesh(const Object& object) {
    return object.morph_mesh ? object.morph_mesh : object.mesh;
}
inline const std::shared_ptr<const Mesh>& modified_mesh(const Object& object) {
    return object.modifier_mesh ? object.modifier_mesh : morphed_mesh(object);
}
inline const std::shared_ptr<const Mesh>& local_mesh(const Object& object) {
    return object.deformed_mesh ? object.deformed_mesh : modified_mesh(object);
}
inline const std::shared_ptr<const Mesh>& effective_mesh(const Object& object) {
    return object.pose_mesh ? object.pose_mesh : local_mesh(object);
}

inline const std::shared_ptr<const Mesh>& render_mesh(const Object& object) {
    const auto& mesh = effective_mesh(object);
    return object.wear_mesh && object.wear_source.lock() == mesh ? object.wear_mesh : mesh;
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
    std::vector<cymcp::Json> connections;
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
    bool path_preview = false, cyveyl_preview = false;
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
    std::shared_ptr<TextureImage> cyveyl_frame(Scene document,const ViewportState& view,
        int width,int height,int frames,const cymcp::Cancellation& cancellation) const;
    bool has_links() const;
    std::filesystem::path unreal_link() const;
    cymcp::Json sync_links(bool debounce);
    std::uint64_t document_stamp() const;
    const cymcp::Registry& tools() const { return tools_; }
    void register_extension(cymcp::Operation operation);
    std::shared_ptr<const MeshSurface> surface_for(const Object& object) const;

private:
    void commit(Scene next);
    void register_tools();
    void register_ai();
    void register_engineering();
    void register_modeling();
    void register_modifiers();
    void register_retopology();
    void register_paint();
    void register_physics();
    void register_animation();
    void register_rig();
    void register_character();
    void register_plugins();

    std::filesystem::path resources_;
    std::shared_ptr<cymcp::PrivateFile> exchange_assets_;
    mutable std::mutex mutex_;
    mutable std::mutex surface_mutex_;
    std::mutex sync_mutex_;
    std::filesystem::path unreal_live_;
    std::uint64_t unreal_stamp_{};
    mutable std::shared_ptr<const MeshSurface> surface_;
    CyveylRender cyveyl_;
    Scene scene_;
    ViewportState viewport_;
    std::vector<Scene> undo_, redo_;
    std::uint64_t next_id_ = 1;
    std::uint64_t next_document_stamp_ = 1;
    cymcp::Registry tools_;
};

} // namespace meshshade
