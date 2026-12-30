// SPDX-License-Identifier: GPL-3.0-or-later
#include "vulkan_viewport.hpp"
#include "walk.hpp"
#include "desktop_entry.hpp"
#include "cyinstaller_update.hpp"
#include "path_scene.hpp"
#include "weld.hpp"
#include "workspaces.hpp"
#include "meshshade/automation.hpp"
#include "meshshade/plan.hpp"
#include "meshshade/facility.hpp"
#include "meshshade/preview.hpp"
#include "meshshade/surface.hpp"
#include "meshshade/workers.hpp"
#include "meshshade/textures.hpp"

#include <GLFW/glfw3.h>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <wrl/client.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <cyui/Core.h>
#include <cymcp/mcp.hpp>
#include <glm/geometric.hpp>
#include <glm/exponential.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/color_space.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <future>
#include <fstream>
#include <functional>
#include <span>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <unordered_map>
#include <utility>

namespace {

using cymcp::Json;
using namespace meshshade;
using glm::vec3;

std::filesystem::path editor_profile_path(const CyInstallerUpdate& updates) {
    if (!updates.portable_profile().empty()) return updates.portable_profile();
#ifdef _WIN32
    if (const auto* base = _wgetenv(L"LOCALAPPDATA"); base && *base)
        return std::filesystem::path(base) / L"MeshShade" / L"editor.json";
#else
    if (const auto* base = std::getenv("XDG_CONFIG_HOME"); base && *base)
        return std::filesystem::path(base) / "MeshShade" / "editor.json";
    if (const auto* user_directory = std::getenv("HOME"); user_directory && *user_directory) {
#if defined(__APPLE__)
        return std::filesystem::path(user_directory) / "Library/Application Support/MeshShade/editor.json";
#else
        return std::filesystem::path(user_directory) / ".config/MeshShade/editor.json";
#endif
    }
#endif
    return {};
}

std::filesystem::path profile_project(const Json& value, const std::filesystem::path& portable_root) {
    const auto path = path_of(value);
    if (path.is_absolute() || path.empty()) return path;
    if (!portable_root.empty() && !path.has_root_path()) {
        const auto expanded = std::filesystem::weakly_canonical(portable_root / path);
        const auto relative = expanded.lexically_relative(portable_root);
        if (!relative.empty() && relative != "." && *relative.begin() != "..") return expanded;
    }
    return {};
}

#ifdef __linux__
volatile std::sig_atomic_t linux_close_requested = 0;
void request_linux_close(int) { linux_close_requested = 1; }
#endif

#ifdef CYMCP_HAS_HTTP
cymcp::LocalAccessSettings mcp_access_settings(const std::optional<std::string>& override_profile,
                                              const std::filesystem::path& profile_path) {
    using cymcp::LocalAccessProfile;
    using cymcp::local_access_settings;
    const auto parse_profile = [](std::string_view name) {
        if (name == "free") return LocalAccessProfile::free;
        if (name == "local_controlled") return LocalAccessProfile::local_controlled;
        if (name == "token_only") return LocalAccessProfile::token_only;
        if (name == "protected") return LocalAccessProfile::protected_access;
        throw std::invalid_argument("MCP profile must be free, local_controlled, token_only or protected");
    };
    if (override_profile) return local_access_settings(parse_profile(*override_profile));
    if (const auto* configured = std::getenv("MESHSHADE_MCP_PROFILE"); configured && *configured)
        return local_access_settings(parse_profile(configured));
    if (!profile_path.empty() && std::filesystem::exists(profile_path)) {
        const auto settings = read_json(profile_path, 64 * 1024);
        if (!settings.is_object()) throw std::invalid_argument("Invalid MeshShade editor profile");
        if (settings.contains("access_profile"))
            return local_access_settings(parse_profile(settings.at("access_profile").get<std::string>()));
        if (settings.contains("mcp_without_token") || settings.contains("allow_changes"))
            return {!settings.value("mcp_without_token", false), !settings.value("allow_changes", false)};
    }
    return local_access_settings(LocalAccessProfile::free);
}
#endif

class TabletPressure {
public:
#ifdef _WIN32
    explicit TabletPressure(GLFWwindow* window) : window_(glfwGetWin32Window(window)) {
        attached_ = SetWindowSubclass(window_, events, 1, reinterpret_cast<DWORD_PTR>(this));
    }
    ~TabletPressure() {
        if (attached_) RemoveWindowSubclass(window_, events, 1);
    }
    TabletPressure(const TabletPressure&) = delete;
    TabletPressure& operator=(const TabletPressure&) = delete;
#else
    explicit TabletPressure(GLFWwindow*) {}
#endif
    float value() const { return pressure_; }

private:
    float pressure_ = 1.f;
#ifdef _WIN32
    HWND window_;
    bool attached_{};
    std::optional<UINT32> active_;

    static LRESULT CALLBACK events(HWND window, UINT message, WPARAM param, LPARAM details,
                                   UINT_PTR, DWORD_PTR owner) {
        auto& tablet = *reinterpret_cast<TabletPressure*>(owner);
        const auto id = GET_POINTERID_WPARAM(param);
        if (message == WM_POINTERDOWN || message == WM_POINTERUPDATE) {
            POINTER_PEN_INFO pen{};
            if ((IS_POINTER_PRIMARY_WPARAM(param)) && GetPointerPenInfo(id, &pen) &&
                (pen.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) &&
                !(pen.pointerInfo.pointerFlags & POINTER_FLAG_CANCELED)) {
                tablet.active_ = id;
                tablet.pressure_ = (pen.penMask & PEN_MASK_PRESSURE)
                    ? std::clamp(static_cast<float>(pen.pressure) / 1024.f, 0.f, 1.f) : 1.f;
            }
        }
        if (message == WM_KILLFOCUS ||
            (tablet.active_ == id && (message == WM_POINTERUP || message == WM_POINTERCAPTURECHANGED ||
                                     (message == WM_POINTERUPDATE && !IS_POINTER_INCONTACT_WPARAM(param))))) {
            tablet.active_.reset();
            tablet.pressure_ = 1.f;
        }
        return DefSubclassProc(window, message, param, details);
    }
#endif
};

constexpr const char* sculpt_brushes[]{"inflate", "clay", "flatten", "smooth", "mask", "pinch", "crease",
                                     "grab", "clay_buildup", "scrape", "draw_sharp", "polish"};
constexpr const char* sculpt_names[]{"Inflate", "Clay", "Flatten", "Smooth", "Mask", "Pinch", "Crease",
                                    "Grab", "Clay buildup", "Scrape", "Draw sharp", "Polish"};
static_assert(std::size(sculpt_brushes) == std::size(sculpt_names));

enum class Mode { model, sculpt, cad, architecture, graph, paint, physics, animation, retopo };
constexpr std::array<std::string_view, 9> workspace_ids{"model", "sculpt", "cad", "architecture", "graph", "paint", "physics", "animation", "retopo"};
enum class FileAction { none, open, save, import_mesh, export_mesh, material, import_step,
                        export_step, import_ifc, export_ifc, export_plan, render_png, height_map, shaderixel_maps, bake_maps, bake_detail, paint_export, save_coating, unreal_instances,
                        link_sxl, link_unreal, place_projector, place_mesh, use_decal, replace_decal, export_decals };
enum class ProjectAction { fresh, open, demo, close };
struct ProjectRequest {
    ProjectAction action;
    std::filesystem::path path;
};
struct FileCommand { const char* title; const char* tool; const char* example; };

FileCommand file_command(FileAction action) {
    switch (action) {
        case FileAction::open: return {"Open project", "scene.open", "scene.meshshade"};
        case FileAction::save: return {"Save project", "scene.save", "scene.meshshade"};
        case FileAction::import_mesh: return {"Import geometry", "scene.import_file", "model.blend"};
        case FileAction::export_mesh: return {"Export geometry", "scene.export_file", "scene.glb"};
        case FileAction::save_coating: return {"Save Shaderixel coating preset", "material.shaderixel_export", "Coating.json"};
        case FileAction::place_projector: return {"Project decal - choose PNG or decal JSON", "decal.project", "Decal.png"};
        case FileAction::place_mesh: return {"Place mesh decal - choose PNG or decal JSON", "decal.mesh", "Decal.png"};
        case FileAction::use_decal: return {"Use selected UV mesh as decal", "decal.mesh", "Decal.png"};
        case FileAction::replace_decal: return {"Replace PNG or decal preset", "decal.set", "Decal.png"};
        case FileAction::export_decals: return {"Export decals - empty folder for Unreal and GLB", "scene.export_decals", ""};
        case FileAction::link_sxl: return {"Link Shaderixel on save", "material.shaderixel_import", "Coating.sxl"};
        case FileAction::link_unreal: return {"Link Unreal - choose Saved/MeshShade/Live.json", "scene.export_unreal_materials", "Live.json"};
        case FileAction::unreal_instances: return {"Export visible Unreal materials", "scene.export_unreal_materials", "Instances.json"};
        case FileAction::material: return {"Load Shaderixel material", "material.shaderixel_import", "material.json"};
        case FileAction::import_step: return {"Import STEP solid", "cad.import_step", "part.step"};
        case FileAction::export_step: return {"Export STEP solid", "cad.export_step", "part.step"};
        case FileAction::import_ifc: return {"Import IFC model", "architecture.import_ifc", "building.ifc"};
        case FileAction::export_ifc: return {"Export IFC model", "architecture.export_ifc", "building.ifc"};
        case FileAction::export_plan: return {"Export dimensioned plan", "architecture.export_plan", "plan.svg"};
        case FileAction::height_map: return {"Load height PNG", "material.parallax", "Height.png"};
        case FileAction::render_png: return {"Render image", "render.image", "render.png"};
        case FileAction::shaderixel_maps: return {"Load Shaderixel PBR maps", "material.shaderixel_textures", "Export directory"};
        case FileAction::bake_detail: return {"Bake high to low", "material.bake_high_to_low", "Empty folder"};
        case FileAction::bake_maps: return {"Bake Shaderixel mesh maps", "material.shaderixel_bake", "Surface_MeshMaps.png"};
        case FileAction::paint_export: return {"Export painted PBR maps", "paint.export", "Export directory"};
        default: return {"Project file", "scene.open", "scene.meshshade"};
    }
}

struct Camera : ViewportState {

    ViewCamera view(float aspect) const {
        const vec3 eye = target + distance * vec3{
            std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), std::sin(pitch)};
        // Reversed depth: one at the near plane, zero at the far plane.
        auto projection = glm::perspectiveRH_ZO(glm::radians(37.0f), aspect, std::max(1500.f, distance*2.5f), std::min(.02f, distance * .1f));
        projection[1][1] *= -1;
        return {eye, projection * glm::lookAtRH(eye, target, vec3(0, 0, 1))};
    }

    void frame(const Object* object) {
        if (!object) {
            const auto current_mode = path_preview, current_cyveyl = cyveyl_preview;
            *this = Camera{};
            path_preview = current_mode;
            cyveyl_preview = current_cyveyl;
            return;
        }
        const auto& mesh = *effective_mesh(*object);
        // A decal that touches no surface has an empty mesh. Its position still locates it.
        auto low = mesh.vertices.empty() ? vec3(0) : mesh.vertices.front().position;
        auto high = low;
        for (const auto& vertex : mesh.vertices) {
            low = glm::min(low, vertex.position);
            high = glm::max(high, vertex.position);
        }
        const auto last = object->array_step * static_cast<float>(object->array_count - 1);
        low += glm::min(last, vec3(0));
        high += glm::max(last, vec3(0));
        target = object->position + (low + high) * 0.5f;
        distance = std::clamp(glm::length(high - low) * 1.33f, closest_view, farthest_view);
    }
};

struct Hit { std::uint64_t id; vec3 local; std::uint32_t triangle; vec3 instance_origin; };

vec3 pointer_ray(const ViewRect& rect, const ViewCamera& camera, ImVec2 screen) {
    const auto inverse = glm::inverse(camera.clip);
    const auto point = inverse * glm::vec4{2 * (screen.x - rect.x) / rect.width - 1,
                                          2 * (screen.y - rect.y) / rect.height - 1, 0, 1};
    return glm::normalize(vec3(point) / point.w - camera.eye);
}

std::optional<ImVec2> view_point(const ViewRect& rect, const ViewCamera& view, vec3 point) {
    const auto clip = view.clip * glm::vec4(point, 1);
    if (clip.w <= 0) return {};
    const auto screen = vec3(clip) / clip.w;
    if (screen.z < 0 || screen.z > 1) return {};
    return ImVec2(rect.x + (screen.x + 1) * .5f * rect.width, rect.y + (screen.y + 1) * .5f * rect.height);
}

#include "desktop_pick.inl"

enum class GizmoTool { move, rotate, scale, none };

struct MoveDrag {
    std::uint64_t object, revision;
    int axis{};
    GizmoTool tool{GizmoTool::move};
    vec3 pivot, direction, radial;
    ObjectPose initial, current;
    ViewRect rect;
    ViewCamera camera;
    float anchor{}, length{};
    std::vector<std::uint32_t> vertices;
};

struct MovePreview {
    std::uint64_t object{};
    ObjectPose pose;
    std::shared_ptr<const Mesh> mesh;
};

std::optional<float> point_on_axis(const ViewRect& rect, const ViewCamera& view, ImVec2 pixel,
                                  vec3 pivot, vec3 axis) {
    const auto ray = pointer_ray(rect, view, pixel);
    const float direction = glm::dot(ray, axis);
    const float denominator = 1 - direction * direction;
    if (denominator < .003f) return {};
    const auto delta = view.eye - pivot;
    return (glm::dot(delta, axis) - direction * glm::dot(ray, delta)) / denominator;
}

std::optional<vec3> radial_point(const ViewRect& rect, const ViewCamera& view, ImVec2 pixel,
                                vec3 pivot, vec3 normal) {
    const auto ray = pointer_ray(rect, view, pixel);
    const float approach = glm::dot(ray, normal);
    if (std::abs(approach) < .02f) return {};
    const auto radial = view.eye - pivot + ray * (glm::dot(pivot - view.eye, normal) / approach);
    if (glm::dot(radial, radial) <= 1e-10f) return {};
    return glm::normalize(radial);
}

#ifdef _WIN32
#include "desktop_files_win.inl"
#endif

Json coordinates(vec3 value) { return Json::array({value.x, value.y, value.z}); }

void style() {
    cyui::Config config;
    config.themeKey = "violet";
    config.density = cyui::Density::compact;
    cyui::apply(config);
    auto p = cyui::palette();
    p.text = cyui::rgb(0xedf0f8);
    p.textDim = cyui::rgb(0xb5b9c8);
    p.textFaint = cyui::rgb(0x858b9c);
    p.selection = cyui::rgb(0x7c5cff, .25f);
    cyui::setPalette(p);
    cyui::FontConfig fonts;
    fonts.size = 17;
    cyui::loadFonts(fonts);
    auto& ui = ImGui::GetStyle();
    ui.FontSizeBase = 17;
    ui.WindowRounding = 0;
    ui.ChildRounding = 6;
    ui.WindowBorderSize = 0;
    ui.PopupBorderSize = 1;
    ui.FrameRounding = 5;
    ui.PopupRounding = 8;
    ui.WindowPadding = {13, 10};
    ui.FramePadding = {8, 5};
    ui.ItemSpacing = {7, 6};
    ui.ItemInnerSpacing = {6, 5};
    ui.GrabMinSize = 9;
    ui.ScrollbarSize = 7;
    ui.Colors[ImGuiCol_Header] = cyui::vec(p.bg3);
    ui.Colors[ImGuiCol_HeaderHovered] = cyui::vec(p.bg4);
    ui.Colors[ImGuiCol_TabSelected] = cyui::vec(p.bg3);
    ui.Colors[ImGuiCol_TabHovered] = cyui::vec(p.bg4);
}

constexpr std::size_t stroke_limit = 4096;
constexpr float header_height = 54, workspace_height = 37, status_height = 25, tool_rail_width = 53;
constexpr float shading_tools_width = 208;
constexpr float default_scene_fraction = .31f;
constexpr float compact_chrome_at = 1280;
constexpr auto panel_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

void panel(const char* id, ImVec2 position, ImVec2 size, ImGuiWindowFlags flags = 0) {
    ImGui::SetNextWindowPos(position);
    ImGui::SetNextWindowSize(size);
    ImGui::Begin(id, nullptr, panel_flags | flags);
}

void label(const char* text) {
    ImGui::TextColored(cyui::vec(cyui::palette().textDim), "%s", text);
}

void section_title(const char* text) {
    ImGui::PushFont(cyui::boldFont(), 17);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

bool tab_button(const char* text, bool active, ImVec2 size) {
    const auto& p = cyui::palette();
    ImGui::PushStyleColor(ImGuiCol_Text, cyui::vec(active ? p.accentHover : p.textDim));
    ImGui::PushStyleColor(ImGuiCol_Button, cyui::vec(active ? p.selection : cyui::alpha(p.bg2, 0)));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, cyui::vec(p.bg4));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, cyui::vec(p.accentDim));
    const bool pressed = ImGui::Button(text, size);
    ImGui::PopStyleColor(4);
    return pressed;
}

bool underline_tab(const char* text, bool active, ImVec2 size) {
    const auto& p = cyui::palette();
    ImGui::PushStyleColor(ImGuiCol_Text, cyui::vec(active ? p.text : p.textDim));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, cyui::vec(p.bg3));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, cyui::vec(p.bg4));
    const bool pressed = ImGui::Button(text, size);
    ImGui::PopStyleColor(4);
    if (active) {
        const auto low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRectFilled({low.x + 5, high.y - 3}, {high.x - 5, high.y - 1}, p.accent, 1);
    }
    return pressed;
}

#include "desktop_icons.inl"

const char* source_label(std::string_view source) {
    if (source == "box") return "Box";
    if (source == "sphere") return "Sphere";
    if (source == "cylinder") return "Cylinder";
    if (source == "cone") return "Cone";
    if (source == "torus") return "Torus";
    if (source == "knot") return "Trefoil";
    if (source == "plane") return "Grid plane";
    if (source == "cad") return "OCCT solid";
    if (source == "bim") return "IFC element";
    if (source == "graph") return "Procedural graph";
    return "Polygon mesh";
}

struct Inspector {
    std::uint64_t id = 0;
    glm::vec3 position{}, rotation{}, scale{1}, dimensions{}, step{};
    int count = 1;
    float color[3]{}, rough{}, metal{};
    Coating coating;
    Parallax parallax;
    Decal decal;
    std::array<char, 256> parent{};
    std::array<char, 513> material_name{};
    bool editing = false;
    bool preview_surface = false;

    vec3 linear_color() const { return glm::convertSRGBToLinear(glm::make_vec3(color)); }

    void track_surface() {
        preview_surface |= ImGui::IsItemActive();
        editing |= preview_surface;
    }

    void preview(Scene& scene, int frame) const {
        const auto object = std::ranges::find(scene.objects, id, &Object::id);
        if (object == scene.objects.end() || slot >= object->material_count()) return;
        auto& mat = object->material_at(slot);
        mat.parallax = parallax;
        mat.color = linear_color();
        mat.metallic = metal;
        mat.roughness = rough;
        if (mat.coating) {
            auto c = std::make_shared<Coating>(coating);
            c->alloy = glm::convertSRGBToLinear(c->alloy);
            c->oxide = glm::convertSRGBToLinear(c->oxide);
            mat.coating = std::move(c);
        }
        scene.display_revision = (1ULL << 61) | static_cast<std::uint64_t>(frame);
    }

    std::size_t slot{};

    const Material& active(const Object& object) const {
        return object.material_at(id == object.id && slot < object.material_count() ? slot : 0);
    }

    void refresh(const Object& object) {
        if (id != object.id || slot >= object.material_count()) slot = 0;
        else if (editing) return;
        id = object.id;
        if (object.decal) decal = *object.decal;
        position = object.position;
        rotation = object.rotation;
        scale = object.scale;
        dimensions = object.dimensions;
        step = object.array_step;
        count = static_cast<int>(object.array_count);
        const auto& name = object.material_at(slot).name;
        material_name.fill(0);
        std::copy_n(name.begin(), std::min(name.size(), material_name.size() - 1), material_name.begin());
        const auto swatch = glm::convertLinearToSRGB(object.material_at(slot).color);
        std::copy_n(glm::value_ptr(swatch), 3, color);
        parallax = object.material_at(slot).parallax;
        rough = object.material_at(slot).roughness;
        metal = object.material_at(slot).metallic;
        if (const auto& source = object.material_at(slot).coating) {
            coating = *source;
            coating.alloy = glm::convertLinearToSRGB(coating.alloy);
            coating.oxide = glm::convertLinearToSRGB(coating.oxide);
            parent.fill(0);
            std::copy_n(coating.parent.begin(), std::min(coating.parent.size(), parent.size() - 1), parent.begin());
        }
    }
};

// The ImGui preview is independent of the editable paint canvas and source PNGs.
constexpr int uv_preview_side = 512;
struct PaintCanvasTexture {
    ImTextureData texture;
    bool attached{};

    void attach(int side = uv_preview_side) { attach(side, side); }

    void attach(int width, int height) {
        if (attached) return;
        texture.Create(ImTextureFormat_RGBA32, width, height);
        ImGui::RegisterUserTexture(&texture);
        attached = true;
    }

    ~PaintCanvasTexture() {
        if (attached) ImGui::UnregisterUserTexture(&texture);
    }
};

#include "desktop_cyveyl.inl"
#include "desktop_recovery.inl"

// A finished paint stroke waiting for the previous one to reach the texture.
struct QueuedPaint {
    std::string tool, title;
    Json args;
    std::uint64_t target{};
    std::shared_ptr<const Mesh> mesh;
    ObjectPose pose;
};

struct Editor {
    Session& session;
    GLFWwindow* window;
    PaintCanvasTexture& uv_canvas;
    PaintCanvasTexture& comparison_canvas;
    std::array<std::shared_ptr<const TextureImage>, 4> comparison_shown;
    Camera orbit;
    Mode mode = Mode::model;
    Inspector inspector;
    int inspector_tab{};
    bool show_scene = true, show_inspector = true;
    float scene_fraction = default_scene_fraction;
    float dock_width{};
    GizmoTool gizmo_tool{GizmoTool::move};
    std::optional<MoveDrag> moving;
    std::optional<MovePreview> move_preview;
    bool box_selecting{};
    std::optional<ImVec2> box_start;
    std::shared_ptr<const Mesh> handle_mesh;
    vec3 handle_pivot{};
    bool search_open{};
    bool focus_search{};
    bool open_command_palette{};
    std::array<char, 256> command_search{};
    int command_selection{};
    bool open_sketch{};
    std::string project_name{"Untitled scene"};
    std::filesystem::path project_path, job_project, profile_file, examples_dir, documentation_file;
    std::unique_ptr<Walk> visit, paused_visit;
    void leave_visit() {
        if (visit && visit->layers) {
            visit->exit=false;
            visit->furnishing=false;
            visit->building_panel=false;
            visit->outline={};
            visit->following=visit->resume=false;
            paused_visit=std::move(visit);
        } else visit.reset();
        activity.exposed=true;
    }
    std::filesystem::path visit_path() const {
        return project_path.empty() ? project_path : std::filesystem::path(project_path).replace_extension(".walk");
    }
    void enter_visit() {
        try {
            visit = paused_visit ? std::move(paused_visit) : std::make_unique<Walk>(visit_path());
            animation_playing = simulation_playing = freight.playing = false;
        } catch (const std::exception& e) { error = to_utf8(e.what()); }
    }
    std::vector<std::filesystem::path> recent_projects;
    std::optional<ProjectRequest> deferred_project;
    std::uint64_t document_generation = std::numeric_limits<std::uint64_t>::max(), document_id{};
    std::optional<std::uint64_t> discard_stamp;
    std::uint64_t confirmed_stamp{};
    std::string restoring, restored_name, restored_project, suggested_project;
    bool recovery_shown{};
    Recovery recovery;
    SurfacePicker picker;
    bool queued_save{};
    std::string job_error;
    bool welcome{}, confirm_project{}, save_then_continue{}, close_requested{}, title_dirty{};
    std::string last_window_title;
    std::array<char, 128> object_filter{};
    float brush_radius = 0.26f;
    float brush_strength = 0.075f;
    int brush = 0;
    unsigned symmetry = 0;
    std::uint64_t stroke_object = 0;
    std::uint64_t stroke_revision = 0;
    float stroke_strength = 0;
    int stroke_brush{};
    vec3 grab_anchor{}, grab_plane{};
    float sculpt_voxel = .035f;
    float sculpt_extract_thickness = .02f, sculpt_mask_threshold = .5f;
    std::vector<BrushDab> stroke;
    BrushDab stroke_end;
    std::vector<ImVec2> stroke_overlay;
    PaintStroke paint_brush;
    bool paint_shelf_open = true, paint_layers_open = true, paint_uv_wire = false, paint_material_brush = false;
    std::uint64_t selected_paint_layer{}, selected_paint_object{}, paint_stroke_layer{};
    std::uint64_t paint_rename_layer{}, paint_rename_object{};
    std::array<char, 385> paint_layer_name{};
    std::string loaded_paint_name;
    float paint_layer_opacity{};
    int paint_capture_source{}, paint_preset = -1, uv_channel = 0;
    float paint_roughness = .35f, paint_metallic = .2f;
    float uv_zoom = 1;
    ImVec2 uv_pan{};
    std::optional<glm::vec2> paint_hover_uv;
    std::optional<PaintUvHit> paint_hover_surface;
    std::shared_ptr<const Mesh> uv_mesh;
    std::size_t uv_slot{};
    std::vector<int> uv_lookup;
    std::string uv_issue;
    std::shared_ptr<const TextureSet> uv_material_atlas;
    std::shared_ptr<const PaintPixels> uv_mask;
    glm::vec3 uv_fallback{};
    int uv_uploaded_channel = -1;
    int paint_tool{}, paint_steps = 24;
    float paint_flow = .65f, paint_drying = .08f, paint_strength = .7f, paint_reach = .15f;
    float paint_angle = 0;
    float paint_runoff = 0;
    unsigned paint_symmetry{};
    glm::vec3 paint_color{.85f, .43f, .23f};
    std::uint64_t paint_target{}, paint_emitter{};
    bool paint_contact{};
    std::vector<PaintDab> paint_dabs;
    std::optional<PaintDab> paint_end;
    std::shared_ptr<const Mesh> paint_mesh;
    ObjectPose paint_pose;
    std::deque<QueuedPaint> paint_queue;
    std::vector<ImVec2> paint_preview;
    int simulation_frames = 96, simulation_fps = 24, simulation_substeps = 6, simulation_iterations = 24;
    vec3 simulation_gravity{0, 0, -9.81f}, simulation_wind{0};
    bool simulation_playing{};
    double simulation_tick{};
    std::optional<Scene> simulation_preview;
    std::optional<Scene> animation_preview;
    std::optional<Scene> modeling_preview;
    std::uint64_t modeling_revision{};
    Mode modeling_view = Mode::model;
    std::uint64_t modeling_target{};
    std::string modeling_zone;
    std::uint64_t modifier_object{};
    std::uint32_t selected_modifier{}, modifier_draft_id{};
    std::weak_ptr<const std::vector<Modifier>> modifier_draft_source;
    Json modifier_draft;
    enum class RetopoTool { quads, grid, move };
    RetopoTool retopo_tool{RetopoTool::quads};
    std::uint64_t retopo_target{}, retopo_source{}, retopo_move_stamp{};
    std::size_t retopo_point_count{};
    std::vector<std::uint32_t> retopo_corners;
    std::optional<std::uint32_t> retopo_point, retopo_face, retopo_drag;
    std::weak_ptr<const Retopology> retopo_settings;
    std::array<char, 129> retopo_name{};
    float retopo_offset = .002f, retopo_relax_factor = .5f;
    int retopo_columns = 4, retopo_rows = 4, retopo_iterations = 2, retopo_auto_faces = 900;
    bool retopo_hide_target{true}, retopo_keep_boundary{true}, retopo_symmetry{true}, retopo_keep_sharp{}, retopo_weld{true};
    std::uint64_t animation_revision{};
    int animation_preview_frame{}, animation_edit_frame{}, animation_move_frame{}, animation_curve = 1;
    std::uint64_t animation_object{}, animation_edit_revision{};
    ObjectPose animation_pose;
    glm::vec4 animation_ease{default_easing}, rig_ease{default_easing};
    int easing_handle = -1, curve_channel = -1;
    bool animation_curves{};
    struct CurveDrag {
        std::uint64_t object, stamp;
        BoneId bone;
        int frame, channel;
        float start_y, units_per_pixel, value;
        ObjectPose pose;
    };
    struct KeyDrag {
        std::uint64_t object, stamp;
        BoneId bone;
        int frame;
    };
    std::optional<CurveDrag> curve_drag;
    std::optional<KeyDrag> key_drag;
    std::uint64_t outlined_selection{};
    AnimationRange animation_range, animation_saved_range;
    bool animation_playing{}, animation_auto_key{};
    double animation_tick{};
    enum class RigMode { pose, edit, weights };
    RigMode rig_mode{RigMode::pose};
    BoneId rig_bone{}, rig_preview_bone{}, rig_draft_bone{}, rig_parent{};
    std::uint64_t rig_object{}, rig_preview_object{}, rig_draft_revision{}, rig_stroke_stamp{};
    int rig_draft_frame{}, rig_curve = 1, rig_move_frame{};
    vec3 rig_head{}, rig_tail{};
    vec3 rig_ik_target{};
    int rig_ik_links = 2;
    ObjectPose rig_draft_pose;
    std::array<char, 64> rig_name{};
    bool rig_eight_influences{};
    float rig_roll{}, rig_falloff = 3.f, rig_radius = .30f, rig_strength = .25f;
    bool rig_auto_key{true}, rig_show_bones{true}, rig_erase{}, rig_stroking{}, rig_ik_pick{}, rig_ik_open{};
    std::vector<BrushDab> rig_dabs;
    std::optional<vec3> rig_last_dab;
    struct BoneDrag {
        std::uint64_t object, stamp;
        BoneId bone;
        int frame;
        vec3 pivot, normal, radial, axis;
        ObjectPose initial;
        ViewRect rect;
        ViewCamera camera;
    };
    std::optional<BoneDrag> bone_drag;
    std::weak_ptr<const PhysicsCache> simulation_setup_cache;
    std::uint64_t simulation_revision{};
    int simulation_preview_frame{};
    std::shared_ptr<const Json> actor_settings;
    std::uint64_t actor_id{}, joint_target{};
    int body_kind{}, body_shape{}, body_pin{}, body_joint{}, particle_count = 160;
    float body_mass = 1, body_friction = .5f, body_bounce = .25f, body_damping = .075f, body_stiffness = .6f;
    float body_pressure{}, body_margin = .015f, particle_radius = .04f, particle_speed = 3.f, particle_spread = .4f;
    bool body_self_collision{};
    int fluid_type{}, fluid_resolution = 24;
    float fluid_threshold = .18f, fluid_density = .85f, fluid_temperature = 1.f;
    bool fluid_inflow{};
    Workspaces workspaces;
    bool orbiting = false, panning = false;
    std::string message, error;
    CyInstallerUpdate& updates;
    bool open_updates{};
    FileAction active_file = FileAction::none, next_file = FileAction::none;
    std::array<char, 2048> file_path{};
    std::array<char, 128> texture_prefix{};
    bool directx_maps{};
    int render_width = 1280, render_height = 720, render_samples = 16;
    int render_mode{};
    bool render_path_available = true;
    bool render_denoise = false;
    int cyveyl_view_frames{};
    bool cyveyl_available = false, cyveyl_svgf = true;
    int cyveyl_frames = 4, cyveyl_samples = 16, cyveyl_rt_depth = 2, cyveyl_pt_depth = 4;
    int bake_resolution = 512, bake_rays = 24;
    std::uint64_t bake_source{};
    float bake_front = .05f, bake_back = .05f;
    bool bake_attach = true, bake_directx = true, bake_material = false;
    float lod_angle=50.f, lod_start=10.f, volume_strength=1.f;
    std::uint64_t detail_source=0;
    int volume_mode=0, volume_resolution=96, volume_smooth=3;
    bool audit_intersections = false, audit_uv = false;
    std::string decal_path;
    bool place_projector = false;
    vec3 decal_size{1, .5f, .15f};
    vec3 tube_end{2, 0, 1};
    vec3 frame_size{2.f, .18f, 1.5f};
    float frame_wall = .12f, frame_chamfer = .15f;
    float cable_length = 2.f, cable_sag = .35f, cable_radius = .025f;
    int cable_segments = 32, cable_sides = 12;
    std::array<char, 128> plan_storey{'L', 'e', 'v', 'e', 'l', ' ', '0'};
    float plan_height = 1.2f;
    std::uint64_t material_target = 0;
    cymcp::Cancellation cancellation;
    std::future<Json> file_job;
    std::future<Json> link_job;
    double next_sync{};
    std::string link_error;
    std::string job_title;
    std::string job_tool;
    Json job_result, available_plugins;
    std::string plugin_tool;
    std::array<char, 8192> plugin_arguments{'{', '}'};
    bool open_plugins{};
#include "desktop_reconstruction.inl"
    bool open_lighting{};
    int light_slot{}, light_kind{};
    Light edit_light;
    float sky_brightness = 1;
#ifdef MESHSHADE_HAS_AI
    enum class AssistantRequest { catalogue, proposal };
    std::array<char, 3001> prompt{};
    std::array<char, 161> modelhub_query{};
    std::string assistant_error, assistant_error_code, modelhub_id, modelhub_name;
    Json proposal, modelhub_catalogue;
    int assistant_source{};
    AssistantRequest assistant_request{AssistantRequest::proposal};
    cymcp::Cancellation assistant_cancel;
    std::future<Json> assistant_job;
#endif

    Editor(Session& session, GLFWwindow* window, PaintCanvasTexture& uv_canvas, PaintCanvasTexture& comparison_canvas,
           CyInstallerUpdate& updates)
        : session(session), window(window), uv_canvas(uv_canvas), comparison_canvas(comparison_canvas), recovery(session), updates(updates) {}
    ~Editor() {
        reconstruction_cancel.cancel();
        cancellation.cancel();
#ifdef MESHSHADE_HAS_AI
        assistant_cancel.cancel();
#endif
    }

    void include_material_slot(std::string_view command, Json& args) const {
        if ((command.starts_with("paint.") || command.starts_with("material.")) &&
            command != "material.add" && args.contains("id") && args.at("id") == inspector.id && !args.contains("slot"))
            args["slot"] = inspector.slot;
    }

    Hit pick(const Scene& scene, const ViewRect& rect, const ViewCamera& camera, ImVec2 screen, bool receiver = false) {
        return picker.pick(scene, rect, camera, screen, receiver);
    }

    bool invoke(const char* command, Json args = Json::object(), const char* status = nullptr) {
        try {
            include_material_slot(command, args);
            session.tools().invoke(command, args.is_null() ? Json::object() : args);
            if (std::string_view(command) == "mesh.transform_vertices" || std::string_view(command) == "material.assign" ||
                std::string_view(command) == "material.remove") {
                const auto scene = session.snapshot();
                const auto found = std::ranges::find(scene.objects, args.at("id").get<std::uint64_t>(), &Object::id);
                if (found != scene.objects.end()) workspaces.transform_applied(*found);
            }
            error.clear();
            if (status) message = status;
            return true;
        } catch (const std::exception& exception) {
            error = to_utf8(exception.what());
            return false;
        }
    }

#ifdef MESHSHADE_HAS_AI
    void start_assistant_request(AssistantRequest request, Json args) {
        assistant_error.clear();
        assistant_error_code.clear();
        assistant_cancel = {};
        assistant_request = request;
        const auto token = assistant_cancel;
        const auto* tools = &session.tools();
        const auto* operation = request == AssistantRequest::catalogue ? "ai.modelhub.list" : "ai.suggest_design";
        assistant_job = std::async(std::launch::async, [tools, operation, args = std::move(args), token] {
            cymcp::CallContext context;
            context.cancellation = token;
            return tools->invoke(operation, args, context);
        });
    }

    void assistant_modal() {
        if (assistant_job.valid() &&
            assistant_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                auto result = assistant_job.get();
                if (assistant_request == AssistantRequest::catalogue) modelhub_catalogue = std::move(result);
                else proposal = std::move(result);
            } catch (const cymcp::Error& exception) {
                assistant_error = to_utf8(exception.what());
                assistant_error_code = exception.code;
            } catch (const std::exception& exception) {
                assistant_error = to_utf8(exception.what());
            }
        }
        ImGui::SetNextWindowSize({540, 0}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("Design assistant", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        ImGui::BeginDisabled(assistant_job.valid());
        if (ImGui::Combo("Model source", &assistant_source, "Ollama\0CyModelHub\0")) {
            assistant_error.clear();
            assistant_error_code.clear();
            proposal = nullptr;
            if (assistant_source == 1 && modelhub_catalogue.is_null())
                start_assistant_request(AssistantRequest::catalogue, Json::object());
        }
        ImGui::EndDisabled();
        if (assistant_source == 1) {
            ImGui::BeginDisabled(assistant_job.valid());
            ImGui::SetNextItemWidth(280);
            const bool search = ImGui::InputTextWithHint("##modelhub-query", "Search text GGUF models",
                modelhub_query.data(), modelhub_query.size(), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if (cyui::ghostButton("Search CyModelHub") || search)
                start_assistant_request(AssistantRequest::catalogue, {{"query", modelhub_query.data()}});
            if (!modelhub_catalogue.is_null()) {
                const auto& models = modelhub_catalogue.at("models");
                if (models.empty()) label("No matching text GGUF model");
                else if (ImGui::BeginCombo("Shared model", modelhub_id.empty() ? "Select a model" : modelhub_name.c_str())) {
                    for (const auto& model : models) {
                        const auto& id = model.at("id").get_ref<const std::string&>();
                        const auto& name = model.at("name").get_ref<const std::string&>();
                        const auto state = name + " · " + model.value("state", std::string("present"));
                        ImGui::PushID(id.c_str());
                        if (ImGui::Selectable(state.c_str(), id == modelhub_id)) {
                            modelhub_id = id;
                            modelhub_name = name;
                            proposal = nullptr;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                if (modelhub_catalogue.at("total").get<std::size_t>() > 100)
                    label("Showing the first 100 matches. Search to narrow the list.");
            }
            ImGui::EndDisabled();
        }
        label("Describe an arrangement of boxes, spheres or trefoils.");
        ImGui::InputTextMultiline("##prompt", prompt.data(), prompt.size(), {-1, 105});
        ImGui::BeginDisabled(assistant_job.valid() || !prompt[0] || (assistant_source == 1 && modelhub_id.empty()));
        if (cyui::primaryButton("Generate proposal")) {
            proposal = nullptr;
            Json args{{"prompt", prompt.data()}};
            if (assistant_source == 1) args["modelhub_id"] = modelhub_id;
            start_assistant_request(AssistantRequest::proposal, std::move(args));
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (cyui::ghostButton(assistant_job.valid() ? "Cancel request" : "Close")) {
            if (assistant_job.valid()) assistant_cancel.cancel();
            else ImGui::CloseCurrentPopup();
        }
        if (assistant_job.valid()) label(assistant_request == AssistantRequest::catalogue
            ? "Contacting CyModelHub…" : "Generating proposal…");
        if (!assistant_error.empty()) {
            const bool hub_unavailable = assistant_error_code == "ServiceUnavailable";
            const auto display = hub_unavailable ? assistant_error.substr(0, assistant_error.find('\n')) : assistant_error;
            ImGui::PushStyleColor(ImGuiCol_Text, cyui::vec(cyui::palette().error));
            ImGui::TextWrapped("%s", display.c_str());
            ImGui::PopStyleColor();
            if (hub_unavailable)
                ImGui::TextLinkOpenURL("CyModelHub setup", "https://github.com/MrMybal/CyModelHub/releases/latest");
        }
        if (!proposal.is_null()) {
            ImGui::Separator();
            ImGui::BeginChild("proposal", {0, 180}, ImGuiChildFlags_Borders);
            for (const auto& object : proposal.at("objects")) {
                const auto type = object.at("type").get<std::string>();
                ImGui::TextWrapped("%s", object.value("name", type).c_str());
                if (object.contains("dimensions")) label(("Size " + object.at("dimensions").dump() + " m").c_str());
                if (object.contains("position")) label(("Position " + object.at("position").dump() + " m").c_str());
                ImGui::Separator();
            }
            ImGui::EndChild();
            if (cyui::primaryButton("Add to scene")) {
                if (invoke("scene.add_primitives", proposal, "Design added to the scene")) {
                    proposal = nullptr;
                    ImGui::CloseCurrentPopup();
                } else {
                    assistant_error = error;
                }
            }
        }
        ImGui::EndPopup();
    }
#endif

    void tick_links() {
        if (link_job.valid()) {
            if (link_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            try {
                const auto result = link_job.get();
                link_error = result.at("errors").empty() ? std::string{} : result.at("errors")[0].get<std::string>();
                if (result.at("updated") != 0) message = "Shaderixel updated";
                if (result.at("unreal").get<bool>()) message = "Unreal manifest updated";
            } catch (const std::exception& e) { link_error = to_utf8(e.what()); }
        }
        const auto now = glfwGetTime();
        if (now < next_sync || file_job.valid() || inspector.editing || close_requested) return;
        next_sync = now + .3;
        if (session.has_links())
            link_job = std::async(std::launch::async, [doc = &session] { return doc->sync_links(true); });
        else if (session.unreal_link().empty()) link_error.clear();
    }

    void check_job() {
        if (!file_job.valid() || file_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        try {
            job_result = file_job.get();
            if (job_tool == "cad.sketch_solve") workspaces.sketch_solved(job_result);
            error = std::exchange(job_error, {});
            message = job_title + " complete";
            if (job_tool == "material.bake_high_to_low")
                message += " - missed " + job_result.at("misses").dump() + " / " + job_result.at("texels").dump() + " texels";
            if (job_tool == "scene.open" || job_tool == "scene.save") finish_project_io();
        } catch (const std::exception& exception) {
            job_error.clear();
            error = to_utf8(exception.what());
            const auto* failure = dynamic_cast<const cymcp::Error*>(&exception);
            if (failure && failure->code == "UnsavedChanges" && job_tool == "scene.open" && !deferred_project) {
                // Another client edited the scene after the changes shown to the user were discarded.
                deferred_project = ProjectRequest{ProjectAction::open, job_project};
                confirm_project = true;
                error.clear();
            }
            restoring.clear();
            if (save_then_continue) {
                save_then_continue = false;
                confirm_project = deferred_project.has_value();
            }
        }
        active_file = FileAction::none;
        if (std::exchange(queued_save, false)) {
            const auto failure = error;
            save_project(false);
            if (file_job.valid()) job_error = failure;
        } else dispatch_paint(true);
    }

#include "desktop_project.inl"

    void start_task(std::string tool, Json parameters, const char* title) {
        if (file_job.valid()) return;
        cancellation = {};
        const auto token = cancellation;
        const auto* tools = &session.tools();
        error.clear();
        job_result = nullptr;
        job_title = title;
        include_material_slot(tool, parameters);
        job_tool = tool;
        message = job_title + " in progress";
        file_job = std::async(std::launch::async, [tools, tool = std::move(tool), parameters = std::move(parameters), token] {
            cymcp::CallContext context;
            context.cancellation = token;
            return tools->invoke(tool, parameters, context);
        });
    }

    void plugins_modal() {
        ImGui::SetNextWindowSize({560, 0}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("Python extensions", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##plugin-tool", plugin_tool.empty() ? "Choose a tool" : plugin_tool.c_str())) {
            for (const auto& plugin : available_plugins.value("plugins", Json::array())) {
                for (const auto& item : plugin.at("tools")) {
                    const auto name = item.get<std::string>();
                    if (ImGui::Selectable(name.c_str(), plugin_tool == name)) plugin_tool = name;
                }
            }
            ImGui::EndCombo();
        }
        if (!plugin_tool.empty()) {
            const auto spec = session.tools().describe(plugin_tool);
            ImGui::TextWrapped("%s", spec.value("description", "").c_str());
            if (ImGui::CollapsingHeader("Tool input schema")) {
                const auto schema = spec.at("inputSchema").dump(2);
                ImGui::BeginChild("plugin-schema", {-1, 130}, ImGuiChildFlags_Borders);
                ImGui::TextUnformatted(schema.c_str());
                ImGui::EndChild();
            }
            ImGui::InputTextMultiline("##plugin-args", plugin_arguments.data(), plugin_arguments.size(), {-1, 85});
            ImGui::BeginDisabled(file_job.valid());
            if (cyui::primaryButton("Run extension")) {
                try {
                    start_task(plugin_tool, cymcp::parse_json(plugin_arguments.data()), "Extension");
                } catch (const std::exception& failure) { error = to_utf8(failure.what()); }
            }
            ImGui::EndDisabled();
            if (job_title == "Extension" && job_result.is_object()) {
                const auto result = job_result.dump(2);
                ImGui::BeginChild("plugin-result", {-1, 110}, ImGuiChildFlags_Borders);
                ImGui::TextUnformatted(result.c_str(), result.c_str() + std::min<std::size_t>(result.size(), 6000));
                ImGui::EndChild();
                if (job_result.contains("objects") && cyui::ghostButton("Apply as a design"))
                    invoke("scene.add_primitives", job_result, "Plugin design applied");
            }
        }
        for (const auto& entry : available_plugins.value("errors", Json::array()))
            ImGui::TextWrapped("%s", entry.at("message").get_ref<const std::string&>().c_str());
        if (!error.empty()) ImGui::TextWrapped("%s", error.c_str());
        if (cyui::ghostButton("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    void lighting_modal() {
        static constexpr const char* names[]{"Off", "Sun", "Point", "Area"};
        static constexpr const char* kinds[]{"off", "sun", "point", "area"};
        const auto refresh = [&] {
            const auto scene = session.snapshot();
            edit_light = scene.lights[static_cast<std::size_t>(light_slot)];
            sky_brightness = scene.sky;
            for (int i = 0; i < IM_ARRAYSIZE(kinds); ++i)
                if (edit_light.kind == kinds[i]) light_kind = i;
        };
        if (open_lighting) {
            refresh();
            ImGui::OpenPopup("Scene lighting");
            open_lighting = false;
        }
        ImGui::SetNextWindowSize({460, 0}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("Scene lighting", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        ImGui::SetNextItemWidth(275);
        if (ImGui::SliderInt("Slot", &light_slot, 0, 7)) refresh();
        ImGui::SetNextItemWidth(275);
        ImGui::Combo("Type", &light_kind, names, IM_ARRAYSIZE(names));
        if (light_kind != 0) {
            ImGui::SetNextItemWidth(275);
            ImGui::DragFloat3(light_kind == 1 ? "Direction" : "Position / m", glm::value_ptr(edit_light.vector), 0.025f);
            ImGui::SetNextItemWidth(275);
            ImGui::ColorEdit3("Color", glm::value_ptr(edit_light.color));
            ImGui::SetNextItemWidth(275);
            ImGui::DragFloat("Intensity", &edit_light.intensity, 0.05f, 0, 10000, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            if (light_kind == 3) {
                ImGui::SetNextItemWidth(275);
                ImGui::DragFloat("Radius / m", &edit_light.radius, 0.02f, 0.001f, 1000, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            }
        }
        if (cyui::primaryButton("Apply light"))
            invoke("light.set", {{"slot", light_slot}, {"kind", kinds[light_kind]}, {"color", coordinates(edit_light.color)},
                   {"vector", coordinates(edit_light.vector)}, {"intensity", edit_light.intensity}, {"radius", edit_light.radius}});
        ImGui::Separator();
        ImGui::SetNextItemWidth(275);
        ImGui::DragFloat("Sky", &sky_brightness, 0.025f, 0, 100, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) invoke("light.environment", {{"sky", sky_brightness}});
        if (cyui::ghostButton("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    void add_primitive(const char* type) {
        invoke("mesh.add", {{"type", type}, {"name", source_label(type)},
                            {"position", {orbit.target.x, orbit.target.y, 0.5f}}}, "Object added");
    }

    void file_modal(const Object* selected) {
        if (next_file != FileAction::none && !file_job.valid()) {
#ifdef _WIN32
            if (next_file == FileAction::open || next_file == FileAction::save) {
                const auto action = next_file;
                next_file = FileAction::none;
                try {
                    const auto current = suggested_file("Untitled.meshshade");
                    const auto path = choose_file(glfwGetWin32Window(window), action, current.c_str());
                    if (path) begin_project_io(action, path_of(*path));
                    else if (save_then_continue) {
                        save_then_continue = false;
                        deferred_project.reset();
                    }
                    return;
                } catch (const std::exception& failure) {
                    error = to_utf8(failure.what());
                    next_file = action;
                }
            }
#endif
            active_file = next_file;
            file_path.fill(0);
            if (next_file == FileAction::save || next_file == FileAction::export_mesh ||
                next_file == FileAction::export_step || next_file == FileAction::export_ifc ||
                next_file == FileAction::render_png || next_file == FileAction::export_plan ||
                next_file == FileAction::export_decals || next_file == FileAction::link_unreal || next_file == FileAction::unreal_instances || next_file == FileAction::save_coating ||
                next_file == FileAction::bake_maps) {
                const auto example = next_file == FileAction::save ? suggested_file(file_command(next_file).example) :
                                                                     std::string(file_command(next_file).example);
                std::copy_n(example.begin(), std::min(example.size(), file_path.size() - 1), file_path.begin());
            }
            if (next_file == FileAction::export_plan && selected && selected->source == "bim" && selected->design) {
                const auto storey = selected->design->value("storey", Json{{"name", "Level 0"}});
                const auto name = storey.value("name", std::string("Level 0"));
                plan_storey.fill(0);
                std::copy_n(name.begin(), std::min(name.size(), plan_storey.size() - 1), plan_storey.begin());
            }
            ImGui::OpenPopup("##file");
            next_file = FileAction::none;
        }
        ImGui::SetNextWindowSize({525, 0}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("##file", nullptr, ImGuiWindowFlags_NoTitleBar |
                                                     ImGuiWindowFlags_AlwaysAutoResize)) return;
        const auto command = file_command(active_file);
        ImGui::TextUnformatted(command.title);
        if (active_file == FileAction::import_mesh) label("BLEND, GLB, glTF, OBJ, STL, PLY, FBX");
        if (active_file == FileAction::export_mesh) label("BLEND, GLB, glTF, FBX, OBJ, STL, PLY");
        ImGui::SetNextItemWidth(
#ifdef _WIN32
            -102.f
#else
            -1.f
#endif
        );
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputTextWithHint("##path", command.example, file_path.data(),
                                                   file_path.size(), ImGuiInputTextFlags_EnterReturnsTrue);
#ifdef _WIN32
        ImGui::SameLine(0, 8);
        if (cyui::ghostButton("Browse...", {94, ImGui::GetFrameHeight()})) {
            try {
                const auto selected_path = choose_file(glfwGetWin32Window(window), active_file, file_path.data());
                if (selected_path) {
                    if (selected_path->size() >= file_path.size())
                        throw std::runtime_error("The selected path is too long");
                    file_path.fill(0);
                    std::copy(selected_path->begin(), selected_path->end(), file_path.begin());
                }
            } catch (const std::exception& failure) { error = to_utf8(failure.what()); }
        }
#endif
        if (active_file == FileAction::render_png) {
            if (!render_path_available && render_mode == 0) render_mode = 1;
            static constexpr const char* render_modes[]{"Path tracing", "Solid", "Cyveyl ReSTIR", "Cyveyl offline"};
            ImGui::SetNextItemWidth(180);
            if (ImGui::BeginCombo("Renderer", render_modes[render_mode])) {
                for (int i = 0; i < (cyveyl_available ? 4 : 2); ++i) {
                    ImGui::BeginDisabled(i == 0 && !render_path_available);
                    if (ImGui::Selectable(render_modes[i], render_mode == i)) render_mode = i;
                    ImGui::EndDisabled();
                }
                ImGui::EndCombo();
            }
            ImGui::SetNextItemWidth(180);
            ImGui::DragInt("Width", &render_width, 1, 64, 4096, "%d px", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetNextItemWidth(180);
            ImGui::DragInt("Height", &render_height, 1, 64, 4096, "%d px", ImGuiSliderFlags_AlwaysClamp);
            if (render_mode >= 2) {
                const bool rt = render_mode == 2;
                ImGui::SetNextItemWidth(180);
                ImGui::SliderInt(rt ? "Frames" : "Samples", rt ? &cyveyl_frames : &cyveyl_samples,
                                 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SetNextItemWidth(180);
                ImGui::SliderInt("Bounces", rt ? &cyveyl_rt_depth : &cyveyl_pt_depth,
                                 1, 8, "%d", ImGuiSliderFlags_AlwaysClamp);
                if (rt) ImGui::Checkbox("SVGF denoising", &cyveyl_svgf);
            } else if (render_mode == 0) {
                ImGui::SetNextItemWidth(180);
                ImGui::SliderInt("Samples", &render_samples, 1, 64);
                ImGui::Checkbox("Vulkan denoising", &render_denoise);
            }
        }
        if (active_file == FileAction::shaderixel_maps || active_file == FileAction::paint_export) {
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##prefix", "Shaderixel export prefix", texture_prefix.data(), texture_prefix.size());
            if (active_file == FileAction::shaderixel_maps) ImGui::Checkbox("DirectX normals / Unreal ORM", &directx_maps);
        }
        if (active_file == FileAction::bake_detail) {
            const auto scene = session.snapshot();
            const auto source = std::ranges::find(scene.objects, bake_source, &Object::id);
            if (source == scene.objects.end()) bake_source = 0;
            label("Choose a new or empty output folder");
            if (ImGui::BeginCombo("High poly", bake_source ? source->name.c_str() : "Select source")) {
                for (const auto& candidate : scene.objects) {
                    if (candidate.id == material_target || candidate.decal) continue;
                    auto name = candidate.name + " #" + std::to_string(candidate.id);
                    if (ImGui::Selectable(name.c_str(), candidate.id == bake_source)) bake_source = candidate.id;
                }
                ImGui::EndCombo();
            }
            ImGui::DragFloat("Front / m", &bake_front, .001f, .000001f, 100000.f, "%.6f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::DragFloat("Back / m", &bake_back, .001f, .000001f, 100000.f, "%.6f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::Checkbox("DirectX normal / Unreal", &bake_directx);
            ImGui::Checkbox("Transfer base color, ORM and source masks", &bake_material);
            ImGui::Checkbox("Apply baked material maps to low poly", &bake_attach);
        }
        if (active_file == FileAction::bake_maps || active_file == FileAction::bake_detail) {
            ImGui::DragInt("Resolution", &bake_resolution, 8, 64, 8192, "%d px", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderInt("AO rays", &bake_rays, 4, 96);
        }
        if (active_file == FileAction::export_plan) {
            ImGui::InputText("Storey", plan_storey.data(), plan_storey.size());
            ImGui::DragFloat("Cut height / m", &plan_height, 0.01f, 0, 10000,
                             "%.3f", ImGuiSliderFlags_AlwaysClamp);
        }
        const bool needs_prefix = active_file == FileAction::shaderixel_maps || active_file == FileAction::paint_export;
        const bool valid = file_path[0] && (!needs_prefix || texture_prefix[0]) &&
            (active_file != FileAction::bake_detail || bake_source != 0);
        ImGui::BeginDisabled(!valid);
        if (cyui::primaryButton("Continue") || (enter && valid)) {
            Json params{{"path", std::string(file_path.data())}};
            if (active_file == FileAction::link_sxl || active_file == FileAction::link_unreal)
                params["live"] = true;
            if (active_file == FileAction::link_sxl || active_file == FileAction::material ||
                active_file == FileAction::save_coating || active_file == FileAction::export_step)
                params["id"] = material_target;
            if (active_file == FileAction::render_png) {
                params["width"] = render_width;
                params["height"] = render_height;
                static constexpr const char* modes[]{"path", "raster", "cyveyl_rt", "cyveyl_pt"};
                params["mode"] = modes[render_mode];
                if (render_mode >= 2) {
                    const bool rt = render_mode == 2;
                    params["samples"] = rt ? cyveyl_frames : cyveyl_samples;
                    params["denoise"] = rt && cyveyl_svgf;
                    params["bounces"] = rt ? cyveyl_rt_depth : cyveyl_pt_depth;
                } else {
                    params["samples"] = render_samples;
                    params["denoise"] = render_mode == 0 && render_denoise;
                }
            }
            if (active_file == FileAction::export_plan) {
                params["storey"] = plan_storey.data();
                params["cut_height"] = plan_height;
            }
            if (active_file == FileAction::shaderixel_maps) {
                params = {{"id", material_target}, {"directory", std::string(file_path.data())},
                          {"prefix", std::string(texture_prefix.data())}, {"directx", directx_maps}};
            }
            if (active_file == FileAction::paint_export)
                params = {{"id", material_target}, {"directory", std::string(file_path.data())},
                          {"prefix", std::string(texture_prefix.data())}};
            if (active_file == FileAction::height_map)
                params = {{"id", material_target}, {"slot", inspector.slot}, {"height", std::string(file_path.data())},
                          {"depth", inspector.parallax.depth > 0 ? inspector.parallax.depth : .025f}};
            if (active_file == FileAction::bake_detail) {
                params = {{"low", material_target}, {"high", bake_source}, {"slot", inspector.slot},
                          {"directory", std::string(file_path.data())}, {"resolution", bake_resolution},
                          {"rays", bake_rays}, {"front", bake_front}, {"back", bake_back},
                          {"attach", bake_attach}, {"directx_normal", bake_directx}, {"transfer_material", bake_material}};
            }
            if (active_file == FileAction::bake_maps) {
                params["id"] = material_target;
                params["resolution"] = bake_resolution;
                params["rays"] = bake_rays;
            }
            if (active_file == FileAction::export_decals) params["package"] = true;
            if (active_file == FileAction::use_decal || active_file == FileAction::replace_decal)
                params["id"] = material_target;
            if (active_file == FileAction::place_projector || active_file == FileAction::place_mesh) {
                decal_path = file_path.data();
                place_projector = active_file == FileAction::place_projector;
                message = "Click a surface to place the decal. Esc to cancel.";
            } else if (active_file == FileAction::open || active_file == FileAction::save) {
                try {
                    begin_project_io(active_file, path_of(params.at("path")));
                } catch (const std::exception& failure) { error = to_utf8(failure.what()); }
            } else start_task(command.tool, std::move(params), command.title);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (cyui::ghostButton("Cancel")) {
            ImGui::CloseCurrentPopup();
            active_file = FileAction::none;
            if (save_then_continue) {
                save_then_continue = false;
                deferred_project.reset();
            }
        }
        ImGui::EndPopup();
    }

#include "desktop_shell.inl"
#include "desktop_commands.inl"

    void save_camera(const ViewportState& before, bool force = false) {
        if (force || orbit.target != before.target || orbit.yaw != before.yaw ||
            orbit.pitch != before.pitch || orbit.distance != before.distance)
            invoke("view.set", {{"target", coordinates(orbit.target)}, {"yaw", orbit.yaw},
                                {"pitch", orbit.pitch}, {"distance", orbit.distance}});
    }

    void outliner(ImVec2 pos, ImVec2 size, const Scene& scene) {
        panel("##outliner", pos, size, ImGuiWindowFlags_NoScrollbar);
        const auto& colors = cyui::palette();
        ImGui::SetCursorPos({15, 12});
        if (mode == Mode::paint) {
            if (tab_button("Layers", false, {66, 24})) paint_layers_open = true;
            ImGui::SameLine(0, 4);
            tab_button("Scene", true, {62, 24});
        } else section_title("Scene");
        ImGui::SameLine();
        ImGui::PushFont(cyui::uiFont(), 14);
        label(std::to_string(scene.objects.size()).c_str());
        ImGui::PopFont();
        ImGui::SetCursorPos({size.x - 44, 7});
        if (icon_button("##find-object", Icon::search, "Filter objects", search_open, {31, 30})) {
            search_open = !search_open;
            focus_search = search_open;
            if (!search_open) object_filter.fill(0);
        }
        ImGui::SetCursorPos({15, 43});
        if (search_open) {
            ImGui::SetNextItemWidth(-1);
            if (focus_search) ImGui::SetKeyboardFocusHere();
            ImGui::InputTextWithHint("##object-filter", "Filter objects", object_filter.data(), object_filter.size());
            focus_search = false;
        }
        const std::string_view filter(object_filter.data());
        const auto equal = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
        std::size_t listed = 0;
        ImGui::BeginChild("objects", {0, 0}, ImGuiChildFlags_None);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 1});
        ImGui::PushStyleColor(ImGuiCol_Header, cyui::vec(colors.selection));
        for (const auto& object : scene.objects) {
            if (!filter.empty() &&
                std::search(object.name.begin(), object.name.end(), filter.begin(), filter.end(), equal) == object.name.end())
                continue;
            ++listed;
            ImGui::PushID(std::to_string(object.id).c_str());
            const auto row_start = ImGui::GetCursorScreenPos();
            const bool active = object.id == scene.selected;
            constexpr float row_height = 26;
            if (ImGui::Selectable("##object", active, ImGuiSelectableFlags_AllowDoubleClick, {0, row_height})) {
                invoke("object.select", {{"id", object.id}});
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    orbit.frame(&object);
                    save_camera(ViewportState{}, true);
                }
            }
            if (active && outlined_selection != scene.selected && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(.5f);
            const auto end = ImGui::GetItemRectMax();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                ImGui::SetTooltip("%s\n%s", object.name.c_str(), source_label(object.source));
            auto* draw = ImGui::GetWindowDrawList();
            const auto ink = active ? colors.accent : colors.textFaint;
            const auto icon = object.source == "sphere" ? Icon::sphere : object.source == "graph" ? Icon::graph :
                object.source == "cad" ? Icon::sketch : object.source == "bim" ? Icon::building :
                object.source == "mesh" || object.source == "knot" ? Icon::face : Icon::cube;
            if (active) draw->AddRectFilled({row_start.x, row_start.y + 5}, {row_start.x + 2, end.y - 5}, ink, 1);
            draw_icon(*draw, icon, {row_start.x + 14, row_start.y + row_height * .5f}, ink, 15);
            draw->PushClipRect(row_start, {end.x - 9, end.y}, true);
            draw->AddText({row_start.x + 28, row_start.y + (row_height - ImGui::GetFontSize()) * .5f},
                          !object.visible ? colors.textFaint : active ? colors.text : colors.textDim, object.name.c_str());
            draw->PopClipRect();
            if (ImGui::BeginPopupContextItem("object-actions")) {
                if (ImGui::MenuItem("Frame object")) {
                    orbit.frame(&object);
                    save_camera(ViewportState{}, true);
                }
                if (ImGui::MenuItem("Select")) invoke("object.select", {{"id", object.id}});
                if (ImGui::MenuItem(object.visible ? "Hide object" : "Show object"))
                    invoke("object.visibility", {{"id", object.id}, {"visible", !object.visible}},
                           object.visible ? "Object hidden" : "Object visible");
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        outlined_selection = scene.selected;
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        if (!listed) label(scene.objects.empty() ? "The scene is empty." : "No matching objects.");
        ImGui::EndChild();
        ImGui::End();
    }

#include "desktop_modules.inl"
#include "desktop_face.inl"
#include "desktop_photo.inl"
#include "desktop_plan.inl"
#include "desktop_freight.inl"
#ifdef MESHSHADE_RADIAL_LAYOUT
#include "../extensions/radial/desktop.inl"
#endif
#include "desktop_inspector.inl"
#include "desktop_gizmo.inl"
#include "desktop_layers.inl"
#include "desktop_paint.inl"
#include "desktop_uv.inl"
#include "desktop_physics.inl"
#include "desktop_animation.inl"
#include "desktop_rig.inl"
#include "desktop_modeling.inl"
#include "desktop_retopology.inl"

    void split_control(const char* id, ImVec2 position, ImVec2 size, bool horizontal, float body,
                       float width, float current_fraction = 0) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1, 1});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        panel(id, position, size, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImGui::PopStyleVar(2);
        ImGui::SetCursorPos({0, 0});
        ImGui::InvisibleButton("##split", size);
        if (horizontal && ImGui::IsItemActivated()) scene_fraction = current_fraction;
        const bool active = ImGui::IsItemActive();
        const bool hovered = ImGui::IsItemHovered();
        if (active || hovered) ImGui::SetMouseCursor(horizontal ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
        if (active) {
            const auto delta = ImGui::GetIO().MouseDelta;
            if (horizontal) scene_fraction = std::clamp(scene_fraction + delta.y / body, .12f, .66f);
            else dock_width = std::clamp(dock_width - delta.x, 246.f, width - tool_rail_width - 350);
        }
        const auto& p = cyui::palette();
        const auto ink = active || hovered ? p.accent : p.line;
        const ImVec2 a = horizontal ? ImVec2{position.x, position.y + size.y * .5f} :
                                      ImVec2{position.x + size.x * .5f, position.y};
        const ImVec2 b = horizontal ? ImVec2{position.x + size.x, a.y} : ImVec2{a.x, position.y + size.y};
        ImGui::GetWindowDrawList()->AddLine(a, b, ink, active ? 2.f : 1.f);
        ImGui::End();
    }

    ViewCamera viewport(const ViewRect& rect, const Scene& scene, const Object* selection, float pressure) {
        ViewportState before = orbit;
        move_preview.reset();
        const float aspect = rect.width / std::max(1.0f, rect.height);
        auto photo = photo_frame(scene, orbit, aspect);
        const auto camera = [&] { return photo ? ViewCamera{photo->eye, photo->clip, false} : orbit.view(aspect); };
        panel("##viewport", {rect.x, rect.y}, {rect.width, rect.height},
              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        // The transparent interaction surface must stay behind the two floating
        // toolbars, including when the viewport gets keyboard focus.
        ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
        const bool over = ImGui::IsWindowHovered() &&
            !ImGui::IsMouseHoveringRect({rect.x + 13, rect.y + 12}, {rect.x + 149, rect.y + 47}) &&
            !ImGui::IsMouseHoveringRect({rect.x + rect.width - shading_tools_width - 12, rect.y + 12},
                                       {rect.x + rect.width - 12, rect.y + 49});
        const auto& io = ImGui::GetIO();
        const bool fixed_cut = mode == Mode::architecture && scene.plan && ((door_tools && door_section) ||
            (scene.plan->facility && freight.cut));
        if (over && !moving && !door_drag && !fixed_cut && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) orbiting = true;
        if (over && !moving && !door_drag && !fixed_cut && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) panning = true;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) orbiting = false;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) panning = false;
        if (photo) {
            const bool framed = !moving && !io.KeyCtrl && !io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
                ImGui::IsKeyPressed(ImGuiKey_F);
            if (framed || (orbiting && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0))) {
                leave_photo(rect, *photo);
                photo.reset();
            } else {
                move_photo(rect, *photo, over && !moving);
                before = orbit;
                photo = photo_frame(scene, orbit, aspect);
            }
        }
        photo_shown = photo.has_value();
        if (orbiting) {
            orbit.yaw = std::remainder(orbit.yaw - io.MouseDelta.x * 0.008f, 6.2831853f);
            orbit.pitch = std::clamp(orbit.pitch + io.MouseDelta.y * 0.008f, -1.53f, 1.53f);
        }
        if (panning && !photo) {
            const auto forward = glm::normalize(orbit.target - camera().eye);
            const auto side = glm::normalize(glm::cross(forward, vec3{0, 0, 1}));
            const auto up = glm::cross(side, forward);
            orbit.target += (up * io.MouseDelta.y - side * io.MouseDelta.x) * (orbit.distance * 0.0018f);
        }
        if (over && !moving && !photo && !door_drag && !fixed_cut)
            orbit.distance = std::clamp(orbit.distance * std::exp(-io.MouseWheel * 0.14f), closest_view, farthest_view);
        if (!moving && !io.KeyCtrl && !io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
            ImGui::IsKeyPressed(ImGuiKey_F)) orbit.frame(selection);
        save_camera(before);
        auto view = camera();
        if (scene.plan) view.grid=false; // The station spans both sides of Z=0.
        if (photo) draw_photo(rect, *photo, scene);
        if (mode != Mode::model || !selection || selection->design || !workspaces.selection_mode() ||
            io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            box_selecting = false;
            box_start.reset();
        }
        const bool box_input = box_selecting;
        if (box_input) {
            if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) box_start = io.MousePos;
            if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            if (box_start) {
                const ImVec2 end{std::clamp(io.MousePos.x, rect.x, rect.x + rect.width),
                                 std::clamp(io.MousePos.y, rect.y, rect.y + rect.height)};
                const ImVec2 low{std::min(end.x, box_start->x), std::min(end.y, box_start->y)};
                const ImVec2 high{std::max(end.x, box_start->x), std::max(end.y, box_start->y)};
                auto& draw = *ImGui::GetWindowDrawList();
                draw.AddRectFilled(low, high, cyui::alpha(cyui::palette().accent, .16f));
                draw.AddRect(low, high, cyui::palette().accentHover);
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    workspaces.box_select(*selection, low, high, io.KeyShift,
                        [&](vec3 point) { return view_point(rect, view, point); });
                    box_selecting = false;
                    box_start.reset();
                }
            }
        }
        const bool placing = !decal_path.empty();
        if (placing && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            decal_path.clear();
            message = "Decal placement cancelled";
        } else if (placing && over && !orbiting && !panning) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::SetTooltip("Click a surface to place the decal. Esc to cancel.");
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const auto hit = pick(scene, rect, view, io.MousePos, true);
                const auto found = std::ranges::find(scene.objects, hit.id, &Object::id);
                if (found != scene.objects.end()) {
                    const auto& mesh = *effective_mesh(*found);
                    const auto point = [&](unsigned i) {return mesh.vertices[mesh.indices[3*hit.triangle+i]].position;};
                    const auto n = glm::normalize(glm::cross(point(1)-point(0),point(2)-point(0)));
                    const float xy = std::hypot(n.x,n.y);
                    const vec3 rotation{glm::degrees(std::atan2(xy,n.z)),0,
                        xy > .00001f ? glm::degrees(std::atan2(n.x,-n.y)) : 0.f};
                    auto pos = hit.instance_origin + local_to_object(*found,hit.local);
                    if (!place_projector) pos += n*.001f;
                    Json args{{"path",decal_path},{"position",coordinates(pos)},{"rotation",coordinates(rotation)},
                              {"dimensions",coordinates(decal_size)}};
                    if (place_projector) args["target"]=hit.id;
                    if (invoke(place_projector ? "decal.project" : "decal.mesh",args,"Decal placed")) {
                        decal_path.clear();
                        inspector_tab=2;
                    }
                }
            }
        }
        const bool rig_used = placing || rig_pointer(rect, view, scene, selection, over && !orbiting && !panning, pressure);
        const bool retopo_used = placing || retopo_pointer(rect, view, scene, over && !orbiting && !panning);
        const bool move_used = box_input || rig_used || retopo_used ||
            door_overlay(rect, view, scene, over && !orbiting && !panning) ||
            move_gizmo(rect, view, scene, selection, over && !orbiting && !panning);
        if (!placing) paint_input(rect, view, scene, over, pressure);
        if (stroke_object && (mode != Mode::sculpt || io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape))) {
            stroke.clear();
            stroke_overlay.clear();
            stroke_object = 0;
        }
        if (mode != Mode::paint && !move_used && over && !orbiting && !panning &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const auto hit = pick(scene, rect, view, io.MousePos);
            invoke("object.select", {{"id", hit.id}});
            if (mode == Mode::model && hit.id) {
                const auto found = std::ranges::find(scene.objects, hit.id, &Object::id);
                if (found != scene.objects.end() && (!found->modifier_mesh || !workspaces.selection_mode())) {
                    workspaces.select_geometry(*found, hit.triangle, hit.local, io.KeyShift, io.KeyCtrl && !io.KeyAlt);
                    if (io.KeyAlt) workspaces.extend_edge_selection(*found, io.KeyCtrl);
                }
            }
            if (mode == Mode::sculpt && hit.id) {
                const auto found = std::ranges::find(scene.objects, hit.id, &Object::id);
                if (found != scene.objects.end() && !found->design) {
                    stroke_object = hit.id;
                    stroke_revision = scene.content_revision;
                    stroke_brush = io.KeyShift && brush != 4 ? 3 : brush;
                    stroke_strength = (io.KeyAlt || (io.KeyShift && brush == 4)) ? -brush_strength : brush_strength;
                    stroke_end = BrushDab{hit.local, pressure};
                    stroke.assign(1, stroke_end);
                    stroke_overlay.assign(1, io.MousePos);
                    grab_anchor = hit.instance_origin + local_to_object(*found, hit.local);
                    grab_plane = glm::normalize(view.eye - grab_anchor);
                }
            }
        } else if (mode == Mode::sculpt && stroke_object && stroke_brush == 7) {
            const auto found = std::ranges::find(scene.objects, stroke_object, &Object::id);
            const auto ray = pointer_ray(rect, view, io.MousePos);
            const float divisor = glm::dot(ray, grab_plane);
            if (found != scene.objects.end() && std::abs(divisor) > 1e-4f && scene.content_revision == stroke_revision) {
                const auto world = view.eye + ray * (glm::dot(grab_anchor - view.eye, grab_plane) / divisor);
                stroke.front().motion = object_to_local(*found, world - grab_anchor);
                if (glm::length(stroke.front().motion) > 1e-4f) {
                    auto mesh = std::make_shared<Mesh>(*morphed_mesh(*found));
                    sculpt_stroke(*mesh, stroke, "grab", brush_radius, stroke_strength, symmetry);
                    move_preview = MovePreview{found->id, object_pose(*found), std::move(mesh)};
                    stroke_overlay.resize(2, io.MousePos);
                    stroke_overlay.back() = io.MousePos;
                }
            }
        } else if (mode == Mode::sculpt && stroke_object && over &&
                   ImGui::IsMouseDown(ImGuiMouseButton_Left) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
            const auto hit = pick(scene, rect, view, io.MousePos);
            if (hit.id == stroke_object && glm::length(hit.local - stroke_end.center) >= brush_radius * 0.12f) {
                const auto previous = stroke_end;
                const float spacing = brush_radius * 0.22f;
                const auto distance = glm::length(hit.local - previous.center);
                if (distance <= brush_radius * 2.5f) {
                    const int count = std::max(1, static_cast<int>(std::ceil(distance / spacing)));
                    for (int i = 1; i <= count; ++i) {
                        const float t = static_cast<float>(i) / static_cast<float>(count);
                        stroke.push_back({glm::mix(previous.center, hit.local, t), glm::mix(previous.pressure, pressure, t)});
                    }
                } else stroke.push_back({hit.local, pressure});
                stroke_end = stroke.back();
                stroke_overlay.push_back(io.MousePos);
            }
        }
        const bool released = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
        const bool interrupted = stroke_object && scene.content_revision != stroke_revision;
        if (interrupted) error = "Scene changed during sculpt stroke";
        else if (stroke_object && (stroke_brush != 7 || (released && glm::length(stroke.front().motion) > 1e-4f))) {
            // One command holds a limited number of dabs. A longer stroke continues in the next command.
            while (stroke.size() >= stroke_limit || (released && !stroke.empty())) {
                const auto count = std::min(stroke_limit, stroke.size());
                auto dabs = Json::array();
                for (const auto& dab : std::span(stroke).first(count))
                    dabs.push_back({{"center", coordinates(dab.center)}, {"pressure", dab.pressure},
                                    {"motion", coordinates(dab.motion)}});
                invoke("mesh.stroke", {{"id", stroke_object}, {"brush", sculpt_brushes[stroke_brush]}, {"radius", brush_radius},
                       {"expected_content_revision", stroke_revision},
                       {"strength", stroke_strength}, {"symmetry", symmetry}, {"dabs", std::move(dabs)}},
                       "Sculpt stroke applied");
                stroke.erase(stroke.begin(), stroke.begin() + static_cast<std::ptrdiff_t>(count));
                // An edit from another client in between shows up as a different revision.
                stroke_revision = std::min(stroke_revision + 1, session.snapshot().content_revision);
            }
        }
        if (stroke_object && (released || interrupted)) {
            stroke.clear();
            stroke_overlay.clear();
            stroke_object = 0;
        }
        auto* draw = ImGui::GetWindowDrawList();
        if (mode == Mode::model && selection) {
            workspaces.draw_selection(*selection, *draw, [&](vec3 point) -> std::optional<ImVec2> {
                const auto pixel = view_point(rect, view, point);
                if (!pixel || pixel->x < rect.x || pixel->x > rect.x + rect.width ||
                    pixel->y < rect.y || pixel->y > rect.y + rect.height) return std::nullopt;
                return pixel;
            }, move_preview && move_preview->object == selection->id ? move_preview->mesh.get() : nullptr);
        }
        if (mode == Mode::sculpt && over && !orbiting && !panning) {
            const float pixels = photo ? static_cast<float>(100 * photo->photo->camera.scale / (photo->window[2] - photo->window[0])) * rect.width :
                rect.height * 1.49f / orbit.distance;
            const float radius = std::clamp(brush_radius * pixels, 5.0f, 240.0f);
            draw->AddCircle(io.MousePos, radius, cyui::palette().accent, 48, 1.3f);
        }
        if (stroke_overlay.size() > 1)
            draw->AddPolyline(stroke_overlay.data(), static_cast<int>(stroke_overlay.size()),
                              cyui::palette().accent, 0, 1.7f);
        const ImVec2 center{rect.x + rect.width - 47, rect.y + rect.height - 44};
        auto basis = glm::lookAtRH(view.eye, orbit.target, vec3(0, 0, 1));
        if (photo) {
            const auto ray = [&](float x, float y) { return pointer_ray(rect, view, {rect.x + rect.width * x, rect.y + rect.height * y}); };
            const auto right = glm::normalize(ray(.55f, .5f) - ray(.45f, .5f)), up = glm::normalize(ray(.5f, .45f) - ray(.5f, .55f));
            for (int i = 0; i < 3; ++i) basis[i] = glm::vec4(right[i], up[i], 0, 0);
        }
        const std::array colors{cyui::rgb(0xe6767d), cyui::rgb(0x70d9ad), cyui::rgb(0x82b7fa)};
        const auto& p = cyui::palette();
        draw->AddCircleFilled(center, 28, cyui::alpha(p.bg0, .79f), 40);
        draw->AddCircle(center, 28, p.lineStrong, 40);
        constexpr const char* axes[]{"X", "Y", "Z"};
        for (int i = 0; i < 3; ++i) {
            const ImVec2 end{center.x + basis[i].x * 19, center.y - basis[i].y * 19};
            draw->AddLine(center, end, colors[i], 1.3f);
            draw->AddCircleFilled(end, 5.5f, colors[i]);
            draw->AddText(cyui::boldFont(), 9, {end.x - 3, end.y - 4}, p.bg0, axes[i]);
        }
        ImGui::End();
        return view;
    }

    // What the last drawn frame showed. Anything else that changes on screen must be listed in needs_frame.
    struct Activity {
        bool drawing = true, exposed = true;
        double last_change{}, last_frame{};
        std::uint64_t revision{}, generation{};
        ViewportState view;
        std::string status;
        int width{}, height{};
    } activity;

    bool needs_frame(bool converging, bool cyveyl_busy) {
        const auto now = glfwGetTime();
        const auto& io = ImGui::GetIO();
        const auto revision = session.revision();
        const auto generation = session.document_file().generation;
        const auto view = session.viewport();
        const auto status = message + '\n' + error + '\n' + link_error + '\n' + updates.message() + '\n' + updates.error() +
                            (updates.available() ? "+" : "-") + (updates.busy() ? "+" : "-");
        int width{}, height{};
        glfwGetFramebufferSize(window, &width, &height);
        if (std::exchange(activity.exposed, false) || revision != activity.revision || generation != activity.generation ||
            view != activity.view || status != activity.status || width != activity.width || height != activity.height ||
            !ImGui::GetCurrentContext()->InputEventsQueue.empty() || ImGui::IsAnyMouseDown() ||
            simulation_playing || animation_playing || freight.playing || stroke_object || moving || confirm_project || next_file != FileAction::none)
            activity.last_change = now;
        activity.revision = revision;
        activity.generation = generation;
        activity.view = view;
        activity.status = status;
        activity.width = width;
        activity.height = height;
        // Hover delays, tooltips and transitions settle within a second.
        bool due = now - activity.last_change < 1 || converging;
        bool working = file_job.valid() || reconstruction_job.valid() || cyveyl_busy || updates.busy() || io.WantTextInput ||
            photo_pictures.busy() || (photo_shown && view.photo.mode == "blink");
#ifdef MESHSHADE_HAS_AI
        working |= assistant_job.valid();
#endif
        // Progress and text cursors need a few frames per second. The slow refresh covers everything else.
        due |= now - activity.last_frame > (working ? .1 : .5);
        if (due) activity.last_frame = now;
        return due;
    }

    void footer(ImVec2 pos, float width, std::size_t triangles, const std::string& gpu,
                int port, bool path_preview, bool hardware, int preview_samples) {
        panel("##footer", pos, {width, status_height}, ImGuiWindowFlags_NoScrollbar);
        ImGui::PushFont(cyui::uiFont(), 14);
        const auto& p = cyui::palette();
        auto* draw = ImGui::GetWindowDrawList();
        const auto left = std::to_string(triangles) + " triangles";
        const float x = welcome ? 14 : 14 + ImGui::CalcTextSize(left.c_str()).x + 23;
        draw->AddLine({0, pos.y}, {width, pos.y}, p.line);
        if (!welcome) {
            draw->AddText({14, pos.y + 5}, p.textDim, left.c_str());
            draw->AddLine({x - 12, pos.y + 6}, {x - 12, pos.y + 19}, p.line);
        }
        auto status = std::string("Vulkan");
        if (orbit.cyveyl_preview && cyveyl_available)
            status = cyveyl_view_frames ? "Cyveyl ReSTIR / " + std::to_string(cyveyl_view_frames) + " frames"
                                         : "Cyveyl / raster preview";
        if (path_preview) status += hardware ? " · Ray query" : " · Path tracing";
        if (path_preview && preview_samples > 0)
            status += " · " + std::to_string(preview_samples) + " spp";
        if (port) status += " · MCP " + std::to_string(port);
        const auto right = width - ImGui::CalcTextSize(status.c_str()).x - 14;
        draw->PushClipRect({x, pos.y}, {std::max(x, right - 18), pos.y + status_height}, true);
        const auto* hint = !error.empty() ? error.c_str() : !updates.error().empty() ? updates.error().c_str() :
            updates.available() ? "Update available · File → Check for updates" : !message.empty() ? message.c_str() :
            welcome ? "" : "Right drag to orbit  ·  Middle drag to pan  ·  Scroll to zoom";
        draw->AddText({x, pos.y + 5}, error.empty() ? p.textFaint : p.error, hint);
        draw->PopClipRect();
        if (!error.empty() && ImGui::IsMouseHoveringRect({x, pos.y}, {right - 18, pos.y + status_height}))
            ImGui::SetTooltip("%s", error.c_str());
        draw->AddCircleFilled({right - 10, pos.y + 13}, 2.6f, p.success, 12);
        ImGui::SetCursorPos({right, 4});
        ImGui::TextColored(cyui::vec(p.textDim), "%s", status.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", gpu.c_str());
        ImGui::PopFont();
        ImGui::End();
    }
};

int execute_render(const std::filesystem::path& resources, const std::filesystem::path& input,
                   const std::filesystem::path& output) {
    Json response;
    try {
        const auto options = read_json(input, max_scene_bytes).at("render");
        Session session(resources);
        session.tools().invoke("scene.open", {{"path", cymcp::path_utf8(input)}});
        RenderRequest request;
        request.width = options.value("width", 1280);
        request.height = options.value("height", 720);
        request.samples = options.value("samples", 16);
        request.path_trace = options.value("mode", "") != "raster";
        request.software = options.value("ray_backend", "") == "software";
        request.denoise = options.value("denoise", false);
        request.grid = options.value("grid", true);
        if (request.width <= 0 || request.height <= 0) throw std::invalid_argument("Invalid render size");
        const auto scene = session.snapshot();
        const auto render = [&](const Json& target) {
            session.tools().invoke("view.set", target.at("view"));
            Camera camera;
            static_cast<ViewportState&>(camera) = session.viewport();
            request.path = path_of(target.at("path"));
            const auto aspect = static_cast<float>(request.width) / static_cast<float>(request.height);
            const auto photo = photo_frame(scene, camera, aspect);
            return VulkanViewport::render_file(resources, scene, photo ? ViewCamera{photo->eye, photo->clip, false} : camera.view(aspect), request);
        };
        if (options.contains("views")) {
            auto results = Json::array();
            for (const auto& target : options.at("views")) results.push_back(render(target));
            response["result"] = {{"views", std::move(results)}};
        } else response["result"] = render(options);
    } catch (const std::exception& error) {
        response["error"] = to_utf8(error.what());
    }
    write_json(output, response, 1024 * 1024);
    return 0;
}

} // namespace

int meshshade::run_desktop(const std::vector<std::string>& args, const std::filesystem::path& resources,
                           bool application) {
    if (args.size() == 3 && args[0] == "--render-job")
        return execute_render(resources, path_of(args[1]), path_of(args[2]));
    if (args.size() == 3 && (args[0] == "--check-visit" || args[0] == "--check-hull" || args[0]=="--check-seal")) {
        Walk walk(path_of(args[1]));
        if (walk.layers) {
            Session test(resources);
            auto project=path_of(args[1]);
            project.replace_extension(".meshshade");
            test.tools().invoke("scene.open",{{"path",cymcp::path_utf8(project)}});
            walk.synchronize(test.snapshot());
        }
        if (args[0]=="--check-seal") write_json(path_of(args[2]),walk.check_seal(),16*1024*1024);
        else if (args[0]=="--check-hull") write_json(path_of(args[2]),walk.check_hull(),16*1024*1024);
        else write_json(path_of(args[2]), walk.verify(), 1024*1024);
        return 0;
    }
    int smoke = 0, port = 0, smoke_idle = 0;
    bool measure = false, start_visit = false;
    std::filesystem::path smoke_export;
    std::optional<std::string> mcp_profile;
    const auto* configured_tools = std::getenv("MESHSHADE_MCP_TOOLS");
    std::string mcp_tools = configured_tools && *configured_tools ? configured_tools : "full";
    std::string updated_from;
    std::filesystem::path initial_project, capture, replay_path, report_path, initial_live;
    int initial_width = 1440, initial_height = 880;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--visit") { start_visit = true; continue; }
        if (args[i] == "--help") {
            std::cout << "MeshShade --open PROJECT --visit | --check-visit FILE.walk REPORT.json | --check-hull FILE.walk REPORT.json | --check-seal FILE.walk REPORT.json\n";
            std::cout << "MeshShade [--open PROJECT] [--link-unreal FILE] [--mcp-port PORT] [--mcp-profile PROFILE] [--mcp-tools TOOLS] [--smoke FRAME_COUNT [--smoke-report FILE] [--smoke-metrics] [--smoke-export FILE.glb]]\n";
            return 0;
        }
        if (args[i] == "--version") {
            std::cout << MESHSHADE_RELEASE_VERSION << '\n';
            return 0;
        }
        if (args[i] == "--open" && i + 1 < args.size()) {
            initial_project = path_of(args[++i]);
            continue;
        }
        if (args[i] == "--link-unreal" && i + 1 < args.size()) {
            initial_live = path_of(args[++i]);
            continue;
        }
        if (args[i] == "--mcp-tools" && i + 1 < args.size()) {
            mcp_tools = args[++i];
            continue;
        }
        if (args[i] == "--mcp-profile" && i + 1 < args.size()) {
            mcp_profile = args[++i];
            continue;
        }
        if (args[i] == "--cy-updated-from" && i + 1 < args.size()) {
            updated_from = args[++i];
            continue;
        }
        if (i == 0 && args.size() == 1 && path_of(args[i]).extension() == ".meshshade") {
            initial_project = path_of(args[i]);
            continue;
        }
        if (args[i] == "--capture" && i + 1 < args.size()) {
            capture = path_of(args[++i]);
            continue;
        }
        if (args[i] == "--smoke-input" && i + 1 < args.size()) {
            replay_path = path_of(args[++i]);
            continue;
        }
        if (args[i] == "--smoke-report" && i + 1 < args.size()) {
            report_path = path_of(args[++i]);
            continue;
        }
        if (args[i] == "--smoke-metrics") {
            measure = true;
            continue;
        }
        if (args[i] == "--smoke-export" && i + 1 < args.size()) {
            smoke_export = path_of(args[++i]);
            continue;
        }
        if (args[i] == "--size" && i + 1 < args.size()) {
            const auto& size = args[++i];
            const auto split = size.find('x');
            if (split == std::string::npos) throw std::invalid_argument("Expected widthxheight");
            initial_width = std::stoi(size.substr(0, split));
            initial_height = std::stoi(size.substr(split + 1));
            if (initial_width < 820 || initial_width > 3840 || initial_height < 500 || initial_height > 2160)
                throw std::invalid_argument("Window size outside the supported range");
            continue;
        }
        if ((args[i] != "--smoke" && args[i] != "--mcp-port" && args[i] != "--smoke-idle") || i + 1 == args.size())
            throw std::invalid_argument("Run meshshade --help");
        const std::string flag = args[i++];
        std::size_t consumed = 0;
        const int value = std::stoi(args[i], &consumed);
        if (consumed != args[i].size() || value <= 0 || value > 65535)
            throw std::invalid_argument("Expected an integer between 1 and 65535");
        (flag == "--smoke" ? smoke : flag == "--smoke-idle" ? smoke_idle : port) = value;
    }
    if (!capture.empty() && (!smoke || capture.extension() != ".png"))
        throw std::invalid_argument("--capture requires --smoke and an output .png");
    if (measure && report_path.empty())
        throw std::invalid_argument("--smoke-metrics requires --smoke-report");
    if (!smoke_export.empty() && smoke_export.extension() != ".glb")
        throw std::invalid_argument("--smoke-export requires an output .glb");
    if (!smoke && (!replay_path.empty() || !report_path.empty() || !smoke_export.empty() || smoke_idle))
        throw std::invalid_argument("Editor replay requires a hidden --smoke run");
    const auto replay = replay_path.empty() ? Json::array() : read_json(replay_path, 64 * 1024);
    if (!replay.is_array()) throw std::invalid_argument("Expected an array of editor input events");

    if (mcp_profile && !port) throw std::invalid_argument("--mcp-profile requires --mcp-port");
    CyInstallerUpdate updates(application ? resources.parent_path().parent_path() : std::filesystem::path{});
    if (!smoke && updates.startup()) return 0;
    const auto profile = editor_profile_path(updates);
    if (initial_project.empty() && !updated_from.empty() && !profile.empty()) {
        try {
            const auto previous = profile_project(read_json(profile, 64 * 1024).value("last_project", ""),
                                                  updates.portable_root());
            if (std::filesystem::is_regular_file(previous)) initial_project = previous;
        } catch (const std::exception&) {
            // A missing or malformed preference must not prevent the updated editor from starting.
        }
    }
#ifdef CYMCP_HAS_HTTP
    const auto access = port ? mcp_access_settings(mcp_profile, profile) : cymcp::LocalAccessSettings{};
    Session session(resources, port && access.control_operations);
#else
    if (port) throw std::runtime_error("This build has loopback automation disabled");
    Session session(resources);
#endif
    if (initial_project.empty() && !application) session.tools().invoke("scene.demo", Json::object());
    else if (!initial_project.empty()) {
        try {
            session.tools().invoke("scene.open", {{"path", cymcp::path_utf8(initial_project)}});
        } catch (const std::exception&) {
            if (updated_from.empty()) throw;
            initial_project.clear();
        }
    }
    // Clients can connect before the window exists, so the starting document must already be protected.
    if (initial_project.empty()) session.set_document_file({}, session.document_stamp());
    session.protect_unsaved_changes(true);
#ifdef CYMCP_HAS_HTTP
    const auto selected_tools = mcp_tools == "full" ? nullptr : make_tool_profile(session.tools(), mcp_tools);
    cymcp::McpServer mcp(selected_tools ? *selected_tools : session.tools(), "MeshShade");
    std::unique_ptr<cymcp::LocalHttpServer> endpoint;
    if (port) {
        const auto* configured_token = std::getenv("MESHSHADE_TOKEN");
        const std::string token = configured_token ? configured_token : "";
        if (access.require_token && token.empty())
            throw std::runtime_error("Set MESHSHADE_TOKEN for the selected MCP profile");
        cymcp::LocalMcpEndpoint local_mcp{
            "MeshShade", cymcp::version,
            [access] { return access.require_token; },
            [&mcp, access](const Json& request, const cymcp::CallContext& context) {
                if (!access.control_operations) return present_images(mcp.handle(request, context));
                auto controlled_context = context;
                controlled_context.principal = Session::controlled_mcp_principal;
                return present_images(mcp.handle(request, controlled_context));
            },
            {}
        };
        cymcp::JsonEndpoint app = [&](const Json& request, const cymcp::CallContext& context) {
            if (request.contains("jsonrpc")) return present_images(mcp.handle(request, context));
            return cymcp::dispatch_app(session.tools(), request, context);
        };
        if (token.empty()) {
            // /v1 still authenticates even when the local MCP profile does not require a token.
            cymcp::TokenAuthenticator deny = [](std::string_view) { return std::string{}; };
            endpoint = std::make_unique<cymcp::LocalHttpServer>(std::move(deny), std::move(app), 4,
                cymcp::provider_message_limit, std::move(local_mcp));
        } else {
            endpoint = std::make_unique<cymcp::LocalHttpServer>(token, std::move(app), 4,
                cymcp::provider_message_limit, std::move(local_mcp));
        }
        port = endpoint->start(port);
        std::cout << "MeshShade automation at 127.0.0.1:" << port << std::endl;
    }
#endif

    if (!glfwInit()) throw std::runtime_error("GLFW initialization failed");
    struct ShutdownGlfw { ~ShutdownGlfw() { glfwTerminate(); } } shutdown_glfw;
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    if (smoke) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(initial_width, initial_height, "MeshShade", nullptr, nullptr), glfwDestroyWindow);
    if (!window) throw std::runtime_error("Could not create the editor window");
    glfwSetWindowSizeLimits(window.get(), 820, 500, GLFW_DONT_CARE, GLFW_DONT_CARE);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    struct ShutdownImgui { ~ShutdownImgui() { ImGui::DestroyContext(); } } shutdown_imgui;
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    style();
    PaintCanvasTexture uv_canvas;
    CyveylPreview cyveyl_preview;
    PaintCanvasTexture comparison_canvas;
    VulkanViewport renderer(window.get(), resources, !capture.empty());
    TabletPressure tablet(window.get());
    Editor editor(session, window.get(), uv_canvas, comparison_canvas, updates);
    editor.cyveyl_available = renderer.hardware_ray_query() && !cyveyl_worker(resources).empty();
    editor.initialize_project(initial_project, resources, application, smoke != 0);
    if (start_visit) {
        if (initial_project.empty()) throw std::invalid_argument("--visit requires --open PROJECT");
        editor.visit=std::make_unique<Walk>(editor.visit_path());
    }
    if (!initial_project.empty()) {
        const auto opened=session.snapshot();
        const auto active=std::ranges::find(opened.objects,opened.selected,&Object::id);
        if (active!=opened.objects.end() && active->decal) editor.inspector_tab=2;
    }
    if (!initial_live.empty()) {
        if (initial_project.empty()) throw std::invalid_argument("--link-unreal requires --open PROJECT");
        editor.invoke("scene.export_unreal_materials", {{"path", cymcp::path_utf8(initial_live)}, {"live", true}},
                      "Unreal Live connected");
        editor.inspector_tab = 2;
    }
    if (!updated_from.empty())
        editor.message = "Updated from " + updated_from + " to " MESHSHADE_RELEASE_VERSION;
    glfwSetWindowUserPointer(window.get(), &editor);
    glfwSetWindowCloseCallback(window.get(), [](GLFWwindow* handle) {
        auto& editor = *static_cast<Editor*>(glfwGetWindowUserPointer(handle));
        glfwSetWindowShouldClose(handle, GLFW_FALSE);
        editor.close_requested = true;
    });
#ifdef __linux__
    std::signal(SIGTERM, request_linux_close);
#endif
    glfwSetDropCallback(window.get(), [](GLFWwindow* handle, int count, const char** paths) {
        auto& editor = *static_cast<Editor*>(glfwGetWindowUserPointer(handle));
        try {
            if (count > 0) editor.file_drop(paths[0]);
        } catch (const std::exception& failure) { editor.error = to_utf8(failure.what()); }
    });
    glfwSetWindowRefreshCallback(window.get(), [](GLFWwindow* handle) {
        static_cast<Editor*>(glfwGetWindowUserPointer(handle))->activity.exposed = true;
    });
    int rendered = 0;
    Json walk_checks=Json::array();
    Json metrics = Json::object();
    if (measure) {
        metrics["frame_ms"]=Json::array();
        metrics["gestures"]=Json::array();
        metrics["device"]=renderer.device_name();
    }
    int path_frames = 0;
    std::size_t input_index = 0;
    std::shared_ptr<const Scene> document;
    std::uint64_t attempted_view = 0, failed_view = 0;
    bool path_shown = false;
    int failures = 0, frame_errors = 0, idle_frames = 0;
    double idle_until = 0, retry_at = 0;
    while (!glfwWindowShouldClose(window.get())) {
        const double frame_start = measure ? glfwGetTime() : 0.;
        // Hidden runs draw every frame. The editor sleeps while nothing on screen can change.
        if ((smoke && rendered < smoke) || editor.activity.drawing) glfwPollEvents();
        else glfwWaitEventsTimeout(.05);
        attempted_view = 0;
        try {
#ifdef __linux__
            if (linux_close_requested) {
                linux_close_requested = 0;
                editor.close_requested = true;
            }
#endif
            editor.check_job();
            if (!editor.file_job.valid()) editor.follow_document();
            editor.recovery.tick(glfwGetTime(), session.document_stamp(), editor.modified(), editor.project_name, editor.project_path);
            editor.tick_links();
            updates.poll();
            if (editor.close_requested && !editor.file_job.valid()) {
                editor.visit.reset();
                editor.close_requested = false;
                editor.request_project(ProjectAction::close);
            } else if (editor.close_requested) editor.message = "MeshShade will close when " + editor.job_title + " completes";
            if (glfwGetWindowAttrib(window.get(), GLFW_ICONIFIED)) {
                editor.activity.drawing = false;
                continue;
            }
            editor.refresh_document_title();
            const bool settled = smoke && rendered >= smoke;
            if (settled && glfwGetTime() >= idle_until) break;
            const int samples = renderer.preview_samples();
            editor.activity.drawing = editor.needs_frame(
                path_shown && samples > 0 && samples < VulkanViewport::preview_sample_limit, cyveyl_preview.pending.valid());
            if (editor.visit && (editor.visit->following || editor.visit->ride.lift>=0 || ImGui::IsAnyItemActive()))
                editor.activity.drawing=true;
            if (editor.visit) {
                ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
                for (auto k : {ImGuiKey_W,ImGuiKey_A,ImGuiKey_Z,ImGuiKey_Q,ImGuiKey_S,ImGuiKey_D,
                               ImGuiKey_LeftArrow,ImGuiKey_RightArrow,ImGuiKey_UpArrow,ImGuiKey_DownArrow})
                    if (ImGui::IsKeyDown(k)) editor.activity.drawing=true;
            } else ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            if ((!smoke || settled) && !editor.activity.drawing) continue;
            ImGui_ImplVulkan_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            const auto prior_preview=editor.door_serial;
            const auto prior_yaw=editor.orbit.yaw;
            double pointer_start=0.;
            const Json* walk_probe=nullptr;
            while (input_index < replay.size() && replay[input_index].at("frame") == rendered) {
                const auto& event = replay[input_index++];
                // Hidden regression runs only. Limit replay to in-memory geometry/history edits.
                if (event.contains("visit_edit")) {
                    const auto& edit=event.at("visit_edit");
                    const auto tool=edit.at("tool").get<std::string>();
                    if (tool!="mesh.add" && tool!="object.transform" && tool!="object.visibility" &&
                        tool!="mesh.array" && tool!="object.remove" && tool!="plan.apply" && tool!="walk.apply" && tool!="walk.build" && tool!="walk.wall" &&
                        tool!="history.undo" && tool!="history.redo")
                        throw std::invalid_argument("Unsupported walk replay edit");
                    auto params=edit.value("args",Json::object());
                    if (tool=="plan.apply" || tool=="walk.apply" || tool=="walk.build" || tool=="walk.wall") params["expected_revision"]=session.revision();
                    session.tools().invoke(tool,params);
                }
                if (event.contains("visit_probe")) walk_probe=&event.at("visit_probe");
                auto& input = ImGui::GetIO();
                if (measure && event.contains("mouse")) pointer_start=glfwGetTime();
                if (event.contains("mouse")) input.AddMousePosEvent(event["mouse"][0].get<float>(), event["mouse"][1].get<float>());
                if (event.contains("right")) input.AddMouseButtonEvent(ImGuiMouseButton_Right, event["right"].get<bool>());
                if (event.contains("wheel")) input.AddMouseWheelEvent(0, event["wheel"].get<float>());
                if (event.contains("left")) input.AddMouseButtonEvent(ImGuiMouseButton_Left, event["left"].get<bool>());
                if (event.contains("ctrl")) input.AddKeyEvent(ImGuiMod_Ctrl, event["ctrl"].get<bool>());
                if (event.contains("shift")) input.AddKeyEvent(ImGuiMod_Shift, event["shift"].get<bool>());
                if (event.contains("text")) input.AddInputCharactersUTF8(event["text"].get_ref<const std::string&>().c_str());
                if (event.contains("key")) {
                    constexpr std::array accepted{std::pair{"escape", ImGuiKey_Escape}, std::pair{"new", ImGuiKey_N},
                        std::pair{"save", ImGuiKey_S}, std::pair{"undo", ImGuiKey_Z}, std::pair{"play", ImGuiKey_Space},
                        std::pair{"search", ImGuiKey_F}, std::pair{"enter", ImGuiKey_Enter},
                        std::pair{"insert_key", ImGuiKey_I}, std::pair{"rotate", ImGuiKey_R}, std::pair{"face", ImGuiKey_3},
                        std::pair{"select_box", ImGuiKey_B}, std::pair{"visit", ImGuiKey_F9},
                        std::pair{"doors",ImGuiKey_F4},
                        std::pair{"layout",ImGuiKey_F5},
                        std::pair{"levels",ImGuiKey_F6},
                        std::pair{"contours",ImGuiKey_F7},
                        std::pair{"walls",ImGuiKey_F8},
                        std::pair{"destinations", ImGuiKey_M}, std::pair{"hud", ImGuiKey_H},
                        std::pair{"home", ImGuiKey_Home}, std::pair{"forward", ImGuiKey_W},
                        std::pair{"left", ImGuiKey_Q}, std::pair{"right", ImGuiKey_D},
                        std::pair{"turn", ImGuiKey_RightArrow},std::pair{"up", ImGuiKey_UpArrow}};
                    const auto name = event.at("key").get<std::string>();
                    const auto key = std::ranges::find_if(accepted, [&](const auto& item) { return item.first == name; });
                    if (key != accepted.end()) input.AddKeyEvent(key->second, event.value("down", true));
                }
            }
            ImGui::NewFrame();
            if (editor.visit && editor.visit->layers && !editor.file_job.valid()) {
                auto& walk=*editor.visit;
                const auto& keys=ImGui::GetIO();
                if (keys.KeyCtrl && !walk.picker && !keys.WantTextInput) {
                    if (ImGui::IsKeyPressed(ImGuiKey_Z,false)) walk.history=keys.KeyShift ? 1 : -1;
                    if (ImGui::IsKeyPressed(ImGuiKey_S,false)) editor.save_project(false);
                }
                if (walk.history || !walk.edit.is_null()) {
                    const bool applied=walk.history ?
                        editor.invoke(walk.history<0 ? "history.undo" : "history.redo") :
                        editor.invoke(walk.wall_edit?"walk.wall":walk.edit.is_array()?"walk.build":walk.layout_edit?"walk.apply":"plan.apply",
                            {{"expected_revision",walk.synced_revision},{"changes",walk.edit.is_array()?walk.edit:Json::array({walk.edit})}});
                    walk.edit_error=applied ? "" : editor.error;
                    walk.edit=nullptr; walk.history=0; walk.layout_edit=walk.wall_edit=false;
                }
            }
            if (!editor.visit && (ImGui::IsKeyPressed(ImGuiKey_F5,false) || ImGui::IsKeyPressed(ImGuiKey_F6,false) ||
                ImGui::IsKeyPressed(ImGuiKey_F7,false) || ImGui::IsKeyPressed(ImGuiKey_F8,false)) &&
                !editor.file_job.valid() && !editor.welcome &&
                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && session.snapshot().layout)
                editor.enter_visit();
            if (ImGui::IsKeyPressed(ImGuiKey_F9,false) && !editor.file_job.valid() && !editor.welcome &&
                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                if (editor.visit) editor.leave_visit();
                else editor.enter_visit();
                editor.activity.exposed=true;
            }
            if (auto* linked=editor.visit ? editor.visit.get() : editor.paused_visit.get();
                linked && linked->layers && linked->synced_revision!=session.revision()) {
                if (!document || document->revision!=session.revision())
                    document=std::make_shared<const Scene>(session.snapshot());
                linked->synchronize(*document);
            }
            if (walk_probe) {
                auto* linked=editor.visit ? editor.visit.get() : editor.paused_visit.get();
                if (!linked || !linked->layers) throw std::invalid_argument("Expected a synchronized walk");
                auto result=linked->report();
                result["frame"]=rendered;
                result["active"]=bool(editor.visit);
                result["samples"]=Json::array();
                for (auto& sample:walk_probe->at("points")) {
                    const auto i=linked->map.cell({sample.at(0).get<double>(),sample.at(1).get<double>()});
                    result["samples"].push_back(linked->map.open(i,sample.at(2).get<double>()));
                }
                if (walk_probe->contains("walls")) {
                    result["walls"]=Json::array();
                    for (auto& sample:walk_probe->at("walls")) result["walls"].push_back(
                        linked->wall_at({sample.at(0).get<double>(),sample.at(1).get<double>()},sample.at(2).get<double>()));
                }
                if (walk_probe->contains("slabs")) {
                    result["slabs"]=Json::array();
                    for (auto& sample:walk_probe->at("slabs")) result["slabs"].push_back(
                        linked->slab_at({sample.at(0).get<double>(),sample.at(1).get<double>()},sample.at(2).get<double>()));
                }
                if (walk_probe->contains("platforms")) {
                    result["platforms"]=Json::array();
                    for (auto& sample:walk_probe->at("platforms")) result["platforms"].push_back(
                        linked->slab_at({sample.at(0).get<double>(),sample.at(1).get<double>()},sample.at(2).get<double>(),true));
                }
                if (walk_probe->value("compare",false)) {
                    Walk fresh(editor.visit_path());
                    fresh.synchronize(*document);
                    result["identical_masks"]=fresh.map.levels==linked->map.levels;
                    result["same_structure"]=fresh.structure_report()==linked->structure_report();
                    if (linked->target>=0) {
                        fresh.here=linked->here;
                        fresh.guide(linked->target,false);
                        result["same_access"]=fresh.blocked==linked->blocked;
                        result["same_transfer"]=fresh.leg.lift==linked->leg.lift && fresh.leg.stop==linked->leg.stop;
                        result["same_length"]=std::abs(fresh.meters-linked->meters)<.001;
                    }
                }
                walk_checks.push_back(std::move(result));
            }
            if (editor.visit) {
                auto& visit=*editor.visit;
                const auto size=ImGui::GetIO().DisplaySize;
                const auto camera=visit.display(smoke ? 1./30 : std::min<double>(.09,ImGui::GetIO().DeltaTime));
                ImGui::Render();
                path_shown=false;
                const bool shown=renderer.render(ImGui::GetDrawData(),visit.scene,{0,0,size.x,size.y},camera,false,
                    smoke && rendered+1==smoke ? capture : std::filesystem::path{});
                if (shown) {
                    if (measure && !settled) metrics["frame_ms"].push_back((glfwGetTime()-frame_start)*1000.);
                    if (!rendered && !smoke) updates.after_startup();
                    failures=0;
                    if (settled) ++idle_frames;
                    ++rendered;
                    if (smoke && rendered==smoke) idle_until=glfwGetTime()+smoke_idle;
                }
                if (visit.exit) editor.leave_visit();
                continue;
            }
#ifdef _WIN32
            if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) editor.open_documentation();
#endif
            const auto& io = ImGui::GetIO();
            if (io.KeyCtrl && !io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                if (ImGui::IsKeyPressed(ImGuiKey_Z))
                    editor.invoke(io.KeyShift ? "history.redo" : "history.undo", {},
                                  io.KeyShift ? "Redo" : "Undo");
                if (ImGui::IsKeyPressed(ImGuiKey_S)) editor.save_project(io.KeyShift);
                if (ImGui::IsKeyPressed(ImGuiKey_O)) editor.request_project(ProjectAction::open);
                if (ImGui::IsKeyPressed(ImGuiKey_N)) editor.request_project(ProjectAction::fresh);
                if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F)) editor.open_command_palette = true;
            }
            // Copying the scene costs a little for every object, so keep it until an edit.
            if (!document || document->revision != session.revision())
                document = std::make_shared<const Scene>(session.snapshot());
            const auto held = document;
            const auto& scene = *held;
            static_cast<ViewportState&>(editor.orbit) = session.viewport();
            const auto workspace = std::ranges::find(workspace_ids, editor.orbit.workspace);
            if (workspace != workspace_ids.end()) editor.mode = static_cast<Mode>(workspace - workspace_ids.begin());
            if (editor.mode != Mode::architecture || !scene.plan ||
                (editor.door_drag && editor.door_drag->revision != scene.revision)) editor.reset_door_drag();
            editor.tick_simulation(scene);
            editor.tick_animation(scene);
            const bool facility = editor.mode==Mode::architecture && scene.plan && scene.plan->facility;
            if (!facility) editor.freight.playing=false;
            const auto& displayed = facility ? editor.show_facility(scene) : editor.mode == Mode::animation ? editor.displayed_animation(scene) :
                editor.mode == Mode::physics ? editor.displayed_simulation(scene) : editor.displayed_modeling(scene);
            const auto triangles = count_triangles(displayed);
            const bool path_available = triangles <= renderer.path_capacity();
            editor.render_path_available = path_available;
            const auto selected = std::ranges::find(scene.objects, scene.selected, &Object::id);
            const auto* object = selected == scene.objects.end() ? nullptr : &*selected;
            const bool editor_keys = !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt &&
                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
            if (editor_keys && (editor.mode == Mode::model || editor.mode == Mode::animation)) {
                if (ImGui::IsKeyPressed(ImGuiKey_G)) editor.gizmo_tool = GizmoTool::move;
                if (ImGui::IsKeyPressed(ImGuiKey_R)) editor.gizmo_tool = GizmoTool::rotate;
                if (ImGui::IsKeyPressed(ImGuiKey_S)) editor.gizmo_tool = GizmoTool::scale;
            }
            if (editor_keys && editor.mode == Mode::model) {
                if (ImGui::IsKeyPressed(ImGuiKey_Tab))
                    editor.workspaces.set_selection_mode(editor.workspaces.selection_mode() ? 0 : 1);
                if (ImGui::IsKeyPressed(ImGuiKey_1)) editor.workspaces.set_selection_mode(1);
                if (ImGui::IsKeyPressed(ImGuiKey_2)) editor.workspaces.set_selection_mode(2);
                if (ImGui::IsKeyPressed(ImGuiKey_3)) editor.workspaces.set_selection_mode(3);
                if (object && !object->design && !editor.moving && ImGui::IsKeyPressed(ImGuiKey_B)) {
                    if (!editor.workspaces.selection_mode()) editor.workspaces.set_selection_mode(1);
                    editor.box_selecting = true;
                }
                if (object && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_D))
                    editor.invoke("object.duplicate", {{"id", object->id}}, "Object duplicated");
            }
            if (object && editor_keys && !editor.file_job.valid() &&
                !(editor.mode == Mode::graph && editor.workspaces.graph_has_focus()) && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                if (editor.mode == Mode::model && editor.workspaces.selection_mode())
                    editor.workspaces.delete_selection(*object, [&](const char* command, Json args, const char* title) {
                        editor.start_task(command, std::move(args), title);
                        return true;
                    });
                else if (editor.mode != Mode::animation && editor.mode != Mode::retopo)
                    editor.invoke("object.remove", {{"id", object->id}}, "Object removed");
            }
            const float width = io.DisplaySize.x, height = io.DisplaySize.y;
            editor.header(width, object);
            editor.reconstruction_panel(object);
            const bool compact = !editor.welcome && width < compact_chrome_at;
            if (compact) editor.navigation(width);
            const float top = header_height + (compact ? workspace_height : 0);
            const float body = std::max(1.f, height - top - status_height);
            if (!scene.objects.empty()) editor.welcome = false;
            const bool welcome = editor.welcome;
            if (!welcome) editor.tool_rail(top, body, object);
            const bool has_dock = !welcome && (editor.show_scene || editor.show_inspector);
            if (!editor.dock_width) editor.dock_width = std::clamp(width * .232f, 268.f, 342.f);
            const float right = has_dock ? std::clamp(editor.dock_width, 246.f, width - tool_rail_width - 350) : 0.f;
            const float dock_x = width - right;
            const bool split_dock = has_dock && editor.show_scene && editor.show_inspector;
            const bool painting = !welcome && editor.mode == Mode::paint;
            const bool layer_panel = painting && editor.paint_layers_open;
            float scene_target = body * editor.scene_fraction;
            if (editor.scene_fraction == default_scene_fraction && layer_panel)
                scene_target = std::min(265.f, std::max(136.f, body * .33f));
            if (editor.scene_fraction == default_scene_fraction &&
                (editor.mode == Mode::physics || (editor.mode == Mode::architecture && scene.plan)))
                scene_target = std::min(scene_target, 48.f + 28.f * static_cast<float>(scene.objects.size()));
            if (editor.scene_fraction == default_scene_fraction &&
                (editor.mode == Mode::model || editor.mode == Mode::sculpt || editor.mode == Mode::animation || editor.mode == Mode::retopo))
                scene_target = std::min({scene_target, 196.f, 48.f + 28.f * static_cast<float>(scene.objects.size())});
            const float scene_height = has_dock && editor.show_scene ?
                (split_dock ? std::clamp(scene_target, 110.f, body - 175.f) : body) : 0;
            const float rail = welcome ? 0 : tool_rail_width;
            const float center_width = dock_x - rail;
            const float node_height = !welcome && editor.mode == Mode::graph ? std::clamp(body * .36f, 145.f, 330.f) : 0;
            const float timeline_height = welcome ? 0 : editor.mode == Mode::physics ? 78.f :
                editor.mode == Mode::animation ? std::clamp(body * .29f, 144.f, 234.f) : 0;
            const float paint_strip = painting ? 38.f : 0;
            const float shelf_height = painting && editor.paint_shelf_open ? (compact ? 80.f : 106.f) : 0;
            const ViewRect canvas{rail, top + paint_strip, center_width,
                                  std::max(1.f, body - node_height - timeline_height - paint_strip - shelf_height)};
            if (painting) editor.paint_workbench({rail, top, center_width, paint_strip}, object);
            const bool uv_only = painting && editor.orbit.paint_layout == "uv";
            const bool split_uv = painting && editor.orbit.paint_layout == "split" && center_width >= 645;
            const float model_width = split_uv ? std::round(center_width * .56f) : center_width;
            const ViewRect rect{canvas.x, canvas.y, uv_only ? 0.f : model_width, canvas.height};
            if (!painting || io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape)) editor.reset_paint_stroke();
            if (!painting || uv_only) editor.paint_hover_uv.reset();
            editor.paint_hover_surface.reset();
            if (has_dock && editor.show_scene) {
                if (layer_panel) editor.paint_layer_stack({dock_x, top}, {right, scene_height}, object);
                else editor.outliner({dock_x, top}, {right, scene_height}, scene);
            }
            editor.inspector.preview_surface = false;
            if (has_dock && editor.show_inspector)
                editor.properties({dock_x, top + scene_height}, {right, body - scene_height}, object, scene);
            if (split_uv || uv_only) editor.uv_panel({canvas.x + (uv_only ? 0 : model_width), canvas.y,
                uv_only ? center_width : center_width - model_width, canvas.height}, object, scene, tablet.value());
            editor.wait_pictures = smoke && rendered + 1 == smoke;
            const auto display_selection = std::ranges::find(displayed.objects, scene.selected, &Object::id);
            const auto camera = welcome || uv_only ? editor.orbit.view(center_width / body) :
                editor.viewport(rect, displayed, display_selection == displayed.objects.end() ? nullptr : &*display_selection,
                                tablet.value());
            if (welcome) editor.welcome_screen(rect);
            else if (!uv_only) {
                editor.photo_strip(rect, displayed);
                editor.viewport_toolbar(rect, path_available);
            }
            if (shelf_height > 0) editor.paint_material_shelf({canvas.x, canvas.y + canvas.height, canvas.width, shelf_height});
            if (timeline_height > 0 && editor.mode == Mode::physics) editor.physics_timeline(rect, timeline_height, scene);
            if (timeline_height > 0 && editor.mode == Mode::animation)
                editor.animation_timeline(rect, timeline_height, scene, object);
            if (node_height > 0) {
                panel("##nodes", {rect.x, rect.y + rect.height}, {rect.width, node_height},
                      ImGuiWindowFlags_NoScrollbar);
                const auto start = ImGui::GetWindowPos();
                ImGui::GetWindowDrawList()->AddLine(start, {start.x + rect.width, start.y}, cyui::palette().lineStrong);
                editor.workspaces.graph(object, scene.revision, [&](const char* command, Json params, const char* status) {
                    return editor.invoke(command, std::move(params), status);
                });
                ImGui::End();
            }
            if (has_dock) editor.split_control("##dock-resize", {dock_x - 3, top}, {6, body}, false, body, width);
            if (split_dock)
                editor.split_control("##scene-resize", {dock_x + 3, top + scene_height - 3}, {right - 3, 6}, true, body,
                                     width, scene_height / body);
            const bool show_cyveyl = cyveyl_preview.draw(session,displayed,editor.orbit,rect,
                editor.cyveyl_available && !facility && editor.orbit.cyveyl_preview && !editor.door_preview && !uv_only && !welcome && !editor.photo_shown &&
                !editor.inspector.preview_surface && !editor.move_preview && !editor.simulation_playing &&
                !editor.animation_playing && !(editor.mode == Mode::animation && editor.rig_preview_bone) &&
                triangles>0,smoke && rendered+1==smoke,editor.error);
            editor.cyveyl_view_frames=show_cyveyl?cyveyl_preview.ready:0;
            const bool path_preview = !facility && !show_cyveyl && !uv_only && path_available && !editor.inspector.preview_surface && !editor.move_preview && !editor.door_preview && !editor.simulation_playing &&
                !editor.animation_playing && !(editor.mode == Mode::animation && editor.rig_preview_bone) &&
                !measure && (smoke && capture.empty() && !settled ? rendered % 2 == 1 : editor.orbit.path_preview);
            editor.footer({0, height - status_height}, width, triangles, renderer.device_name(), port, path_preview,
                          renderer.hardware_ray_query(), renderer.preview_samples());
            ImGui::Render();
            std::optional<Scene> preview;
            if (editor.move_preview) {
                preview = displayed;
                const auto& change = *editor.move_preview;
                const auto moved = std::ranges::find(preview->objects, change.object, &Object::id);
                if (moved != preview->objects.end()) {
                    const bool changed = moved->rotation != change.pose.rotation || moved->scale != change.pose.scale || bool(change.mesh);
                    set_object_pose(*moved, change.pose);
                    if (change.mesh) moved->deformed_mesh = change.mesh;
                    if (changed) update_pose_mesh(*moved);
                }
            }
            // Preview the drag in raster without rebuilding the path scene or recording
            // undo entries for intermediate slider positions. Commit once on release.
            if (editor.inspector.preview_surface) {
                if (!preview) preview = displayed;
                editor.inspector.preview(*preview, rendered);
            }
            auto draw_rect=rect;
            if (show_cyveyl) draw_rect.width=0;
            // A scene the GPU refused stays hidden until an edit or a retry two seconds later. The interface
            // remains usable to undo or save.
            const auto& requested = preview ? *preview : editor.door_preview ? *editor.door_preview : displayed;
            const auto view_key = (held->revision << 1 | std::uint64_t{path_preview}) + 1;
            static const Scene blank;
            attempted_view = view_key;
            path_shown = path_preview;
            const bool presented = renderer.render(ImGui::GetDrawData(), failed_view == view_key && glfwGetTime() < retry_at ? blank : requested, draw_rect,
                                                   camera, path_preview,
                                                   smoke && rendered + 1 == smoke ? capture : std::filesystem::path{});
            if (presented) {
                if (measure && !settled) {
                    // Time through the return of present, not display scan-out. Keep file I/O
                    // out of the measured interval by benchmarking without --capture.
                    const double end=glfwGetTime();
                    metrics["frame_ms"].push_back((end-frame_start)*1000.);
                    const bool door=editor.door_preview && prior_preview!=editor.door_serial;
                    if (pointer_start && (door || (editor.orbiting && prior_yaw!=editor.orbit.yaw))) {
                        Json event{{"frame",rendered},{"ms",(end-pointer_start)*1000.},{"kind",door?"door":"orbit"}};
                        if (door) event["width"]=active_bay(*editor.door_preview,editor.freight.destination).width;
                        metrics["gestures"].push_back(std::move(event));
                    }
                    if (rendered+1==smoke) {
                        metrics["size"]={width,height};
                        metrics["display_objects"]=requested.objects.size();
                        metrics["exploded"]=facility && editor.freight.shown_exploded;
                        metrics["guides"]=facility && editor.freight.panel!=2 ? editor.freight.guides : editor.door_guides;
                        metrics["panel"]=facility ? editor.freight.panel : -1;
                        metrics["cut"]=editor.door_section || (facility && editor.freight.cut);
                        std::size_t shifted=0;
                        for (std::size_t i=0;i<std::min(requested.objects.size(),scene.objects.size());++i)
                            if (requested.objects[i].id==scene.objects[i].id &&
                                requested.objects[i].position!=scene.objects[i].position) ++shifted;
                        metrics["shifted_objects"]=shifted;
                    }
                }
                failures = 0;
                if (settled) ++idle_frames;
                if (rendered == 0 && !smoke) updates.after_startup();
                ++rendered;
                path_frames += path_preview ? 1 : 0;
            }
            if (smoke && rendered == smoke) {
                if (show_cyveyl)
                    std::cout << "Presented Cyveyl viewport on " << renderer.device_name()
                              << " / " << editor.cyveyl_view_frames << " accumulated frames\n";
                else std::cout << "Presented " << rendered << " Vulkan frames (" << path_frames
                          << " path-traced) on " << renderer.device_name()
                          << " · " << renderer.preview_samples() << " accumulated samples per pixel\n";
                idle_until = glfwGetTime() + smoke_idle;
            }
        } catch (const std::exception& failure) {
            ++frame_errors;
            editor.visit.reset();
            editor.paused_visit.reset();
            std::cerr << "Frame error: " << failure.what() << std::endl;
            const auto* gpu = dynamic_cast<const VulkanError*>(&failure);
            auto& context = *ImGui::GetCurrentContext();
            const bool interface_failed = context.WithinFrameScope;
            if (interface_failed) {
                // Close whatever windows and styles the interrupted interface left open.
                const auto recover = std::exchange(context.IO.ConfigErrorRecoveryEnableAssert, false);
                const auto tooltip = std::exchange(context.IO.ConfigErrorRecoveryEnableTooltip, false);
                ImGui::EndFrame();
                context.IO.ConfigErrorRecoveryEnableAssert = recover;
                context.IO.ConfigErrorRecoveryEnableTooltip = tooltip;
                // The selected object is the usual cause of a panel that keeps failing.
                if (failures == 3) editor.invoke("object.select", {{"id", 0}});
            } else if (attempted_view) {
                failed_view = attempted_view;
                retry_at = glfwGetTime() + 2;
            }
            editor.error = to_utf8(failure.what());
            if (++failures >= 20 || (gpu && gpu->device_lost())) {
                std::string kept;
                try {
                    if (editor.modified() && editor.recovery.save_now(editor.project_name, editor.project_path))
                        kept = "\n\nYour unsaved work was kept. MeshShade will offer to restore it at the next start.";
                } catch (const std::exception&) {}
                throw std::runtime_error(failure.what() + kept);
            }
        }
    }
    if (smoke && !smoke_export.empty() && !frame_errors && rendered>=smoke)
        session.tools().invoke("mesh.export", {{"path",cymcp::path_utf8(smoke_export)},{"up","y"}});
    if (smoke && !report_path.empty()) {
        auto offers = Json::array();
        for (const auto& offer : editor.recovery.offers) offers.push_back(offer.name);
        write_json(report_path, {{"scene", session.tools().invoke("scene.inspect", Json::object())},
            {"visit",editor.visit ? editor.visit->report() : Json(nullptr)},
            {"visit_checks",std::move(walk_checks)},
            {"view", session.tools().invoke("view.inspect", Json::object())}, {"modified", editor.modified()},
            {"cyveyl_frames", editor.cyveyl_view_frames}, {"project", cymcp::path_utf8(editor.project_path)},
            {"title", editor.last_window_title}, {"message", editor.message}, {"error", editor.error},
            {"frame_errors", frame_errors}, {"idle_frames", idle_frames}, {"recovery_offers", offers},
            {"metrics",std::move(metrics)}, {"pending_project", editor.deferred_project.has_value()},
            {"welcome", editor.welcome}}, (measure ? 16 : 4) * 1024 * 1024);
    }
    editor.recovery.finish();
    glfwSetWindowRefreshCallback(window.get(), nullptr);
    glfwSetWindowCloseCallback(window.get(), nullptr);
    glfwSetDropCallback(window.get(), nullptr);
    glfwSetWindowUserPointer(window.get(), nullptr);
    editor.store_profile();
    return smoke && frame_errors ? 1 : 0;
}
