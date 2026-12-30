// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include "meshshade/workers.hpp"
#include "meshshade/textures.hpp"
#include "meshshade/paint.hpp"
#include "meshshade/physics.hpp"
#include "meshshade/animation.hpp"
#include "meshshade/character_fit.hpp"
#include "meshshade/deformation.hpp"
#include "meshshade/photo.hpp"
#include "meshshade/modifiers.hpp"
#include "meshshade/retopology.hpp"
#include <cymcp/core.hpp>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace cymcp { class PrivateFile; }
namespace meshshade {
cymcp::Json thickness_grid(const Mesh&,const cymcp::Json&,const cymcp::Cancellation&);
cymcp::Json patch_uv(Mesh&,const cymcp::Json&,const cymcp::Cancellation&);
cymcp::Json raster_quality(const Mesh&,int,const cymcp::Cancellation&);
Mesh simplify_level(const Mesh&, double ratio, double sharp, const cymcp::Cancellation&);
Mesh volume_surface(const Mesh&, const cymcp::Json&, cymcp::Json& report, const cymcp::Cancellation&, const Mesh* operand=nullptr);
std::vector<std::uint32_t> orientation_plan(const Mesh& mesh, const cymcp::Cancellation& cancellation);
// Texture transform of one material slot, rotation in radians as in KHR_texture_transform.
struct UvTransform { glm::dvec2 scale{1}; double rotation{}; };
// Per material share of the area whose texture is stretched beyond threshold. A null channel reads UV0.
cymcp::Json uv_stretch(const Mesh&, std::span<const UvTransform>, const std::vector<glm::vec2>* channel, double threshold,
                       std::size_t limit, const cymcp::Cancellation&);
// Give both halves of a grid cell one material where a border follows the triangulation in a saw pattern.
cymcp::Json clean_material_borders(Mesh&, double angle, std::size_t limit, const cymcp::Cancellation&);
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

// Where a part rests on another object. Anchor, normal and orientation live in the frame of the target.
struct Support {
    std::uint64_t target{};
    glm::vec3 anchor{}, normal{0, 0, 1}, seat{}, axis{0, 0, 1};
    float offset{};
    glm::quat turn{1, 0, 0, 0};
    bool align{true};
    bool operator==(const Support&) const = default;
};

struct ModuleSocket {
    std::string name, type, polarity;
    glm::vec3 position, normal, up;
    bool operator==(const ModuleSocket&) const = default;
};

// What an object paints on one sculpt level, kept while another level is active.
struct LevelPaint {
    std::shared_ptr<const std::vector<SkinWeights>> skin;
    std::vector<Zone> zones;
    std::shared_ptr<const PhotoSet> photos;
    bool operator==(const LevelPaint&) const = default;
};

struct Object {
    std::uint64_t id{};
    std::uint64_t instance_of{}, lod_of{};
    float lod_distance{};
    std::string name, source;
    std::string group;              // Slash separated path, empty at the root.
    unsigned segments{}, rings{};   // Primitive tessellation, zero keeps the default.
    bool seamless{};                // Sphere or knot layout of projects before version 11.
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
    std::optional<Support> support;

    std::size_t material_count() const { return 1 + extra_materials.size(); }
    const Material& material_at(std::size_t slot) const { return slot ? extra_materials.at(slot - 1) : material; }
    Material& material_at(std::size_t slot) { return slot ? extra_materials.at(slot - 1) : material; }

    std::map<std::string, std::string> layer_names; // Names of uv, uv1, uv2, uv3 and colors in the source file.
    std::shared_ptr<const Mesh> mesh;
    std::vector<MorphTarget> morphs;
    std::vector<Zone> zones;
    std::shared_ptr<const PhotoSet> photos;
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
    std::map<std::size_t, LevelPaint> level_paint;
    std::shared_ptr<const cymcp::Json> body;
    std::shared_ptr<const std::vector<TransformKey>> keys;
    std::shared_ptr<const Rig> rig;
    std::shared_ptr<const Rig> modifier_rig;
    std::shared_ptr<const std::vector<Modifier>> modifiers;
    bool show_skin_weights{};
    std::uint32_t mask_color{}; // RGB of a displayed zone. Zero keeps the colour of the sculpt mask.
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

struct Plan;
struct WalkLayout;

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
    std::shared_ptr<const Plan> plan;
    std::shared_ptr<const WalkLayout> layout;
    AnimationRange animation;
};

// A calibrated photo shown over the model it belongs to.
struct PhotoDisplay {
    std::uint64_t object{}; // Zero keeps the free camera.
    std::string view, mode = "overlay";
    float opacity = .5f, zoom = 1;
    glm::vec2 centre{.5f, .5f};
    bool operator==(const PhotoDisplay&) const = default;
};

inline constexpr float closest_view = .005f, farthest_view = 2500; // Camera distance to its target, in metres.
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
    PhotoDisplay photo;
    bool operator==(const ViewportState&) const = default;
};

struct PhotoFrame {
    const PhotoView* photo{};       // Owned by the object of the scene.
    std::array<double, 4> window{}; // Pixels of the photo across the picture.
    glm::vec3 eye{};
    glm::mat4 clip{1};
};
// Camera of the displayed photo, for a picture of this width over height. Empty with the free camera.
std::optional<PhotoFrame> photo_frame(const Scene& scene, const ViewportState& view, float aspect);

// The file behind the document and the content it holds, whichever client opened or saved it.
struct DocumentFile {
    std::filesystem::path path;
    std::uint64_t saved_stamp{};
    // Any change of file or saved state, and replacement by a different document.
    std::uint64_t generation{}, document{};
};

// Every tool failure reaches the caller as an Error with a readable UTF-8 message.
class ToolRegistry : public cymcp::Registry {
public:
    using Registry::Registry;
    void add(cymcp::Operation operation);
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
    std::uint64_t revision() const;
    DocumentFile document_file() const;
    // Without a stamp the document counts as unsaved, for example recovered work.
    void set_document_file(std::filesystem::path path, std::optional<std::uint64_t> saved_stamp);
    // Hosted by an editor: replacing unsaved work requires discard_changes.
    void protect_unsaved_changes(bool enabled);
    // Write a self-contained copy without changing the document's own file.
    std::uint64_t save_copy(const std::filesystem::path& path) const;
    const cymcp::Registry& tools() const { return tools_; }
    void register_extension(cymcp::Operation operation);
    std::shared_ptr<const MeshSurface> surface_for(const Object& object) const;
    std::shared_ptr<const DeformationIndex> deformation_index(const std::shared_ptr<const Mesh>& mesh) const;

private:
    // commit() and finish() need mutex_. prepare() only reads its arguments and may run without it.
    void commit(Scene next);
    static void prepare(const Scene& base, Scene& next);
    void finish(Scene next);
    // Install an edit made from a snapshot. False when the document changed in the meantime.
    bool publish(const Scene& base, Scene next);
    // Run apply(scene, params[, context]) on a snapshot, without blocking readers.
    template<class Apply>
    cymcp::Json transact(const cymcp::Json& params, const cymcp::CallContext& context, const Apply& apply);
    std::uint64_t write_document(const Scene& scene, const ViewportState& view,
                                 const std::filesystem::path& path, bool bundle_textures,
                                 std::optional<bool> binary = {}) const;
    void check_replacement(const cymcp::Json& params) const;
    void register_tools();
    void register_shapes();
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
    void register_photo();
    void register_face();
    void register_face_bake();
    void register_unreal_update();
    void register_plugins();

    std::filesystem::path resources_;
    std::shared_ptr<cymcp::PrivateFile> exchange_assets_;
    // Serializes editors and is always taken before mutex_.
    std::recursive_mutex edit_mutex_;
    mutable std::mutex mutex_;
    mutable std::mutex surface_mutex_;
    std::mutex sync_mutex_;
    std::filesystem::path unreal_live_;
    std::uint64_t unreal_stamp_{};
    mutable std::shared_ptr<const MeshSurface> surface_;
    mutable std::shared_ptr<const DeformationIndex> deformation_;
    CyveylRender cyveyl_;
    Scene scene_;
    ViewportState viewport_;
    std::vector<Scene> undo_, redo_;
    std::atomic<std::uint64_t> next_id_ = 1;
    // Isolated document used by scene.batch, created on first use.
    std::unique_ptr<Session> batch_;
    std::mutex batch_mutex_;
    std::uint64_t next_document_stamp_ = 1;
    DocumentFile document_file_;
    bool protect_unsaved_{};
    ToolRegistry tools_;
};

} // namespace meshshade
