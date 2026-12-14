// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/session.hpp"
#include "sketch_editor.hpp"
#include <cyui/modules/Nodes.h>
#include <glm/vec4.hpp>
#include <array>
#include <functional>

namespace meshshade {
struct Workspaces {
    void cad(const Object* object, bool busy, const UiCommand& start, bool open_editor = false);
    void bim(const Object* object, const UiCommand& invoke);
    void mesh_tools(const Object& object, const Scene& scene, bool busy,
                    const UiCommand& invoke, const UiCommand& start);
    void graph(const Object* object, std::uint64_t revision, const UiCommand& invoke);
    void graph_properties(const Object& object, const UiCommand& invoke);
    bool graph_has_focus() const { return node_state.focused; }
    void select_geometry(const Object& object, std::uint32_t face, glm::vec3 point, bool extend, bool triangle_only);
    void box_select(const Object& object, ImVec2 low, ImVec2 high, bool extend,
                    const std::function<std::optional<ImVec2>(glm::vec3)>& project);
    void set_selection_mode(int mode);
    int selection_mode() const { return selection_kind; }
    void extend_edge_selection(const Object& object, bool ring);
    std::span<const std::uint32_t> selected_vertices(const Object& object) const;
    std::span<const std::uint32_t> selected_triangles(const Object& object) const {
        if (selection_kind != 3 || edit_object != object.id || edit_source != object.mesh) return {};
        return faces;
    }
    void transform_applied(const Object& object);
    bool delete_selection(const Object& object, const UiCommand& start) const;
    void draw_selection(const Object& object, ImDrawList& draw,
                        const std::function<std::optional<ImVec2>(glm::vec3)>& project, const Mesh* preview = nullptr) const;
    void sketch_solved(const cymcp::Json& result) { sketch_editor.solved(result); }

private:
    int cad_template{}, element_kind{}, mesh_method{}, node_kind{};
    glm::vec4 plate{1.6f, 1.0f, 0.19f, 0.35f};
    int selection_kind{}, transform_kind{};
    std::array<char, 65536> recipe_text{};
    std::string error;
    std::shared_ptr<const cymcp::Json> cad_source;
    SketchEditor sketch_editor;
    std::shared_ptr<const cymcp::Json> bim_source;
    glm::vec3 bim_size{4, 0.2f, 2.7f}, bim_position{0, 0, 1.35f};
    glm::vec3 bim_saved_position{};
    std::array<char, 128> storey_name{'L', 'e', 'v', 'e', 'l', ' ', '0'};
    float storey_elevation{};
    bool wall_along_y{};
    unsigned opening_id{};
    std::array<char, 128> opening_name{'O', 'p', 'e', 'n', 'i', 'n', 'g'};
    glm::vec4 opening{0.8f, 0.9f, 0.95f, 1.2f};
    std::uint64_t bim_active{}, operand{}, current_node{}, current_graph{};
    std::uint64_t edit_object{};
    std::shared_ptr<const Mesh> edit_source;
    std::vector<std::uint32_t> vertices, faces;
    std::vector<std::array<std::uint32_t, 2>> edges;
    glm::vec3 transform_value{};
    float amount = 0.05f;
    float inset_depth{};
    int bridge_twist{}, hole_sides{};
    float bevel_angle = 30;
    bool bevel_clamp = true, bevel_smooth = true;
    int mesh_axis = 2, bevel_segments = 3;
    bool mesh_positive = true, mesh_fill = true;
    cyui::NodeState node_state;
    bool fit_graph{};
    cymcp::Json node_parameters, node_original;
};
} // namespace meshshade
