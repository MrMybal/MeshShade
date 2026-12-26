// SPDX-License-Identifier: GPL-3.0-or-later
#include "workspaces.hpp"
#include "meshshade/graph.hpp"

#include <cyui/Core.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

namespace meshshade {
namespace {
using cymcp::Json;

Json xyz(glm::vec3 v) { return Json::array({v.x, v.y, v.z}); }

void field_label(const char* text) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::SameLine(111);
    ImGui::SetNextItemWidth(-1);
}

template <std::size_t N>
void set_text(std::array<char, N>& buffer, const std::string& text) {
    buffer.fill(0);
    if (text.size() < buffer.size()) std::copy(text.begin(), text.end(), buffer.begin());
}

Json cad_example(int kind) {
    const Json box{{"kind", "box"}, {"size", {1.6, 1, 0.35}}};
    if (kind == 0) return box;
    if (kind == 1) return {{"kind", "cylinder"}, {"radius", 0.42}, {"height", 0.8}};
    if (kind == 2) return {{"kind", "extrude"}, {"height", 0.35},
        {"profile", {{0, 0}, {1.4, 0}, {1.4, 0.45}, {0.52, 0.45}, {0.52, 1.15}, {0, 1.15}}}};
    if (kind == 3) return {{"kind", "cut"}, {"a", box},
        {"b", {{"kind", "cylinder"}, {"radius", 0.19}, {"height", 0.45}, {"at", {0.8, 0.5, -0.05}}}}};
    if (kind == 6) return {{"kind", "sketch_extrude"}, {"height", 0.25},
        {"sketch", {{"points", {{0, 0}, {1.6, 0}, {1.6, 0.65}, {0.7, 0.65}, {0.7, 1.3}, {0, 1.3}}},
                    {"outline", {0, 1, 2, 3, 4, 5}}, {"holes", Json::array()}, {"constraints", Json::array()}}}};
    return {{"kind", "fillet"}, {"radius", 0.07}, {"input", box}};
}

Json plate_recipe(glm::vec4 dimensions) {
    const auto [w, h, radius, depth] = std::array{dimensions.x, dimensions.y, dimensions.z, dimensions.w};
    Json points = {{0, 0}, {w, 0}, {w, h}, {0, h}, {w / 2, h / 2}, {w / 2 + radius, h / 2}};
    Json constraints = Json::array();
    const auto add = [&](const char* type, std::initializer_list<int> ids, Json value = {}) {
        Json constraint{{"type", type}, {"points", ids}};
        if (!value.is_null()) constraint["value"] = std::move(value);
        constraints.push_back(std::move(constraint));
    };
    add("fixed", {0}, {0, 0});
    add("horizontal", {0, 1});
    add("vertical", {1, 2});
    add("horizontal", {2, 3});
    add("vertical", {3, 0});
    add("distance", {0, 1}, w);
    add("distance", {1, 2}, h);
    add("midpoint", {0, 2, 4});
    add("horizontal", {4, 5});
    add("radius", {4, 5}, radius);
    return {{"kind", "sketch_extrude"}, {"height", depth}, {"require_fully_constrained", true},
            {"plate_template", {w, h, radius, depth}},
            {"sketch", {{"points", points}, {"outline", {0, 1, 2, 3}},
                        {"holes", Json::array({{{"center", 4}, {"rim", 5}}})}, {"constraints", constraints}}}};
}

bool plate_settings(const Json& recipe, glm::vec4& plate) {
    const auto settings = recipe.find("plate_template");
    if (settings == recipe.end() || !settings->is_array() || settings->size() != 4) return false;
    glm::vec4 values;
    for (int i = 0; i < 4; ++i) {
        if (!(*settings)[i].is_number()) return false;
        values[i] = (*settings)[i].get<float>();
        if (!std::isfinite(values[i]) || values[i] <= 0 || values[i] > 1000) return false;
    }
    if (values.z * 2 >= std::min(values.x, values.y)) return false;
    plate = values;
    return true;
}

void draw_plate(glm::vec4 plate) {
    const auto& palette = cyui::palette();
    const auto canvas = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float scale = std::min(std::max(1.f, width - 32) / plate.x, 96.f / plate.y);
    const ImVec2 a{canvas.x + (width - scale * plate.x) / 2, canvas.y + 14};
    const ImVec2 b{a.x + plate.x * scale, a.y + plate.y * scale};
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRect(a, b, palette.accent, 0, 0, 1.6f);
    const ImVec2 center{(a.x + b.x) / 2, (a.y + b.y) / 2};
    draw->AddCircle(center, plate.z * scale, palette.accent, 40, 1.6f);
    for (const auto point : {a, b, ImVec2{a.x, b.y}, ImVec2{b.x, a.y}, center})
        draw->AddCircleFilled(point, 2.6f, palette.accentHover);
    ImGui::Dummy({width, b.y - canvas.y + 12});
}

void draw_solved_sketch(const Json& sketch, const Json& solution) {
    if (!sketch.is_object() || !sketch.contains("outline") || !solution.contains("points")) return;
    const auto& points = solution["points"];
    if (!points.is_array() || points.empty()) return;
    std::vector<glm::vec2> coordinates;
    coordinates.reserve(points.size());
    for (const auto& point : points) {
        if (!point.is_array() || point.size() != 2 || !point[0].is_number() || !point[1].is_number()) return;
        coordinates.emplace_back(point[0].get<float>(), point[1].get<float>());
    }
    const auto vertex = [&](const Json& index) -> const glm::vec2* {
        const auto i = index.is_number_integer() ? index.get<std::size_t>() : coordinates.size();
        return i < coordinates.size() ? &coordinates[i] : nullptr;
    };
    auto low = coordinates.front(), high = low;
    for (const auto point : coordinates) {
        low = glm::min(low, point);
        high = glm::max(high, point);
    }
    const auto& holes = sketch.value("holes", Json::array());
    if (!holes.is_array()) return;
    for (const auto& hole : holes) {
        if (!hole.is_object() || !hole.contains("center") || !hole.contains("rim")) continue;
        const auto* center = vertex(hole["center"]);
        const auto* rim = vertex(hole["rim"]);
        if (!center || !rim) continue;
        const glm::vec2 radius{glm::distance(*center, *rim)};
        low = glm::min(low, *center - radius);
        high = glm::max(high, *center + radius);
    }
    const auto canvas = ImGui::GetCursorScreenPos();
    const auto width = ImGui::GetContentRegionAvail().x;
    const auto span = glm::max(high - low, glm::vec2{0.00001f});
    const float scale = std::min(std::max(1.f, width - 30) / span.x, 108.f / span.y);
    const auto project = [&](glm::vec2 point) {
        return ImVec2{canvas.x + (width - scale * span.x) / 2 + (point.x - low.x) * scale,
                      canvas.y + 12 + (high.y - point.y) * scale};
    };
    auto* draw = ImGui::GetWindowDrawList();
    const auto& palette = cyui::palette();
    const auto loop = [&](const Json& indices) {
        if (!indices.is_array() || indices.size() < 3) return;
        for (std::size_t i = 0; i < indices.size(); ++i) {
            const auto* a = vertex(indices[i]);
            const auto* b = vertex(indices[(i + 1) % indices.size()]);
            if (a && b) draw->AddLine(project(*a), project(*b), palette.accent, 1.5f);
        }
    };
    loop(sketch.at("outline"));
    for (const auto& hole : holes) {
        if (hole.is_array()) loop(hole);
        else if (hole.is_object() && hole.contains("center") && hole.contains("rim")) {
            const auto* center = vertex(hole["center"]);
            const auto* rim = vertex(hole["rim"]);
            if (center && rim) draw->AddCircle(project(*center), glm::distance(*center, *rim) * scale, palette.accent);
        }
    }
    for (const auto point : coordinates) draw->AddCircleFilled(project(point), 2.5f, palette.accentHover);
    ImGui::Dummy({width, span.y * scale + 24});
}
} // namespace

void Workspaces::cad(const Object* object, bool busy, const UiCommand& start, bool open_editor) {
    static constexpr const char* templates[]{"Box", "Cylinder", "Extruded sketch", "Drilled plate", "Filleted block",
                                             "Constrained plate", "Custom sketch"};
    const auto design = object && object->source == "cad" ? object->design : nullptr;
    if (design != cad_source || !recipe_text[0]) {
        cad_source = design;
        const auto recipe = design && design->at("recipe").value("kind", "") != "brep" ?
            design->at("recipe") : cad_example(cad_template);
        if (plate_settings(recipe, plate)) {
            cad_template = 5;
        } else if (recipe.value("kind", "") == "sketch_extrude") cad_template = 6;
        else if (cad_template >= 5) cad_template = 0;
        set_text(recipe_text, recipe.dump(2));
    }
    ImGui::TextUnformatted("CAD features");
    if (design) ImGui::Text("Solid volume  %.6g m³", design->value("volume_m3", 0.0));
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##feature", &cad_template, templates, IM_ARRAYSIZE(templates)))
        set_text(recipe_text, (cad_template == 5 ? plate_recipe(plate) : cad_example(cad_template)).dump(2));
    if (cyui::ghostButton("Sketch editor") || open_editor) {
        try {
            auto recipe = cymcp::parse_json(recipe_text.data());
            if (recipe.value("kind", "") != "sketch_extrude") recipe = cad_example(6);
            sketch_editor.open(std::move(recipe));
            error.clear();
        } catch (const std::exception& failure) { error = to_utf8(failure.what()); }
    }
    if (auto draft = sketch_editor.modal(busy, start)) {
        set_text(recipe_text, draft->dump(2));
        cad_template = 6;
    }
    if (cad_template == 5) {
        const auto drag = [](const char* label, const char* id, float& value, float speed, float low, float high) {
            field_label(label);
            return ImGui::DragFloat(id, &value, speed, low, high, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        };
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 5});
        bool changed = drag("Width (m)", "##plate-w", plate.x, 0.01f, 0.02f, 1000);
        changed |= drag("Height (m)", "##plate-h", plate.y, 0.01f, 0.02f, 1000);
        changed |= drag("Hole radius (m)", "##plate-r", plate.z, 0.002f, 0.001f, std::min(plate.x, plate.y) * 0.49f);
        changed |= drag("Depth (m)", "##plate-d", plate.w, 0.01f, 0.001f, 1000);
        ImGui::PopStyleVar();
        if (changed) {
            plate.z = std::min(plate.z, std::min(plate.x, plate.y) * 0.49f);
            set_text(recipe_text, plate_recipe(plate).dump(2));
        }
    }
    ImGui::BeginDisabled(busy);
    const auto apply = [&](bool replace) {
        try {
            Json args{{"recipe", cymcp::parse_json(recipe_text.data())}};
            if (replace) args["id"] = object->id;
            start("cad.set", std::move(args), "Solid evaluation");
            error.clear();
        } catch (const std::exception& failure) { error = to_utf8(failure.what()); }
    };
    // An imported solid has no recipe to edit. Updating it would replace it with the example above.
    const bool editable = design && design->at("recipe").value("kind", "") != "brep";
    if (cyui::primaryButton(editable ? "Update solid" : "Create solid")) apply(editable);
    if (editable) {
        ImGui::SameLine();
        if (cyui::ghostButton("Create solid")) apply(false);
    }
    ImGui::EndDisabled();
    if (!error.empty()) ImGui::TextWrapped("%s", error.c_str());
    if (design && design->contains("sketch_solution") && design->at("sketch_solution").is_object()) {
        const auto& solution = design->at("sketch_solution");
        const auto dof = solution.find("degrees_of_freedom");
        if (dof != solution.end() && dof->is_number_integer())
            ImGui::TextWrapped("Solved sketch · %d degrees of freedom", dof->get<int>());
        const auto& recipe = design->at("recipe");
        if (cad_template != 5 && recipe.contains("sketch")) draw_solved_sketch(recipe.at("sketch"), solution);
    }
    if (cad_template == 5) draw_plate(plate);
    if (ImGui::CollapsingHeader("Feature data")) {
        ImGui::PushFont(cyui::monoFont(), 14);
        ImGui::InputTextMultiline("##recipe", recipe_text.data(), recipe_text.size(), {-1, 210});
        ImGui::PopFont();
    }
    ImGui::Separator();
}

void Workspaces::bim(const Object* object, const UiCommand& invoke) {
    static constexpr const char* names[]{"Wall", "Slab", "Beam", "Column"};
    static constexpr const char* classes[]{"IfcWall", "IfcSlab", "IfcBeam", "IfcColumn"};
    const bool editable = object && object->source == "bim" && object->design && object->design->value("parametric", false);
    const bool wall = editable && object->design->at("class") == "IfcWall";
    const auto openings = wall ? object->design->value("openings", Json::array()) : Json::array();
    if (editable && (bim_active != object->id || bim_source != object->design ||
                     bim_saved_position != object->position)) {
        bim_size = object->dimensions;
        bim_position = object->position;
        bim_saved_position = object->position;
        const auto cls = object->design->value("class", "");
        const auto level = object->design->value("storey", Json{{"name", "Level 0"}, {"elevation", 0}});
        set_text(storey_name, level.at("name").get<std::string>());
        storey_elevation = level.at("elevation").get<float>();
        wall_along_y = object->design->value("axis", "x") == "y";
        if (bim_active != object->id) {
            opening_id = openings.empty() ? 0u : openings.front().at("id").get<unsigned>();
            set_text(opening_name, "Opening");
        }
        if (opening_id) {
            const auto selected = std::ranges::find_if(openings, [&](const Json& item) {
                return item.at("id") == opening_id;
            });
            if (selected == openings.end()) opening_id = 0;
            else {
                set_text(opening_name, selected->at("name").get<std::string>());
                opening = {selected->at("offset").get<float>(), selected->at("sill").get<float>(),
                           selected->at("width").get<float>(), selected->at("height").get<float>()};
            }
        }
        for (int i = 0; i < IM_ARRAYSIZE(classes); ++i) if (cls == classes[i]) element_kind = i;
    }
    bim_active = editable ? object->id : 0;
    bim_source = editable ? object->design : nullptr;
    const bool tab_bar = wall && ImGui::BeginTabBar("##bim-tabs");
    if (!wall || (tab_bar && ImGui::BeginTabItem("Element"))) {
        if (!wall) ImGui::TextUnformatted("BIM element");
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##ifc-class", &element_kind, names, IM_ARRAYSIZE(names));
        ImGui::TextUnformatted("Dimensions / m");
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat3("##bim-size", glm::value_ptr(bim_size), 0.01f, 0.001f, 10000);
        ImGui::TextUnformatted("Position / m");
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat3("##bim-pos", glm::value_ptr(bim_position), 0.01f);
        field_label("Storey");
        ImGui::InputText("##storey", storey_name.data(), storey_name.size());
        field_label("Elevation (m)");
        ImGui::DragFloat("##level-height", &storey_elevation, 0.01f);
        if (element_kind == 0) ImGui::Checkbox("Wall along Y", &wall_along_y);
        const auto apply = [&](bool replace) {
            Json args{{"class", classes[element_kind]}, {"dimensions", xyz(bim_size)}, {"position", xyz(bim_position)},
                      {"storey", {{"name", storey_name.data()}, {"elevation", storey_elevation}}},
                      {"axis", wall_along_y ? "y" : "x"}};
            if (replace) args["id"] = object->id;
            invoke("architecture.element", args, "BIM element updated");
        };
        if (cyui::primaryButton(editable ? "Update element" : "Add element")) apply(editable);
        if (editable) {
            ImGui::SameLine();
            if (cyui::ghostButton("Add element")) apply(false);
        }
        if (tab_bar) ImGui::EndTabItem();
    }
    if (tab_bar && ImGui::BeginTabItem("Openings")) {
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##wall-openings", opening_id ? opening_name.data() : "New opening")) {
            if (ImGui::Selectable("New opening", !opening_id)) {
                opening_id = 0;
                set_text(opening_name, "Opening");
            }
            for (const auto& item : openings) {
                const auto id = item.at("id").get<unsigned>();
                const auto label = item.value("name", std::string("Opening")) + " " + std::to_string(id);
                if (ImGui::Selectable(label.c_str(), opening_id == id)) {
                    opening_id = id;
                    set_text(opening_name, item.value("name", std::string("Opening")));
                    opening = {item.at("offset").get<float>(), item.at("sill").get<float>(),
                               item.at("width").get<float>(), item.at("height").get<float>()};
                }
            }
            ImGui::EndCombo();
        }
        field_label("Name");
        ImGui::InputText("##opening-name", opening_name.data(), opening_name.size());
        field_label("Offset (m)");
        ImGui::DragFloat("##opening-x", &opening.x, 0.01f);
        field_label("Sill (m)");
        ImGui::DragFloat("##opening-y", &opening.y, 0.01f);
        field_label("Width (m)");
        ImGui::DragFloat("##opening-width", &opening.z, 0.01f);
        field_label("Height (m)");
        ImGui::DragFloat("##opening-height", &opening.w, 0.01f);
        if (cyui::primaryButton(opening_id ? "Update opening" : "Cut opening")) {
            Json args{{"id", object->id}, {"offset", opening.x}, {"sill", opening.y},
                      {"width", opening.z}, {"height", opening.w}};
            if (opening_id) args["opening"] = opening_id;
            if (opening_name[0]) args["name"] = opening_name.data();
            invoke("architecture.opening_set", std::move(args), "Wall opening updated");
        }
        if (opening_id && cyui::ghostButton("Remove opening") &&
            invoke("architecture.opening_remove", {{"id", object->id}, {"opening", opening_id}}, "Opening removed"))
            opening_id = 0;
        ImGui::EndTabItem();
    }
    if (tab_bar) ImGui::EndTabBar();
    ImGui::Separator();
}

void Workspaces::set_selection_mode(int mode) {
    if (selection_kind == mode) return;
    selection_kind = mode;
    vertices.clear();
    faces.clear();
    edges.clear();
}

std::span<const std::uint32_t> Workspaces::selected_vertices(const Object& object) const {
    if (edit_object != object.id || edit_source != object.mesh) return {};
    return vertices;
}

void Workspaces::transform_applied(const Object& object) {
    if (edit_object == object.id && edit_source && object.mesh->vertices.size() == edit_source->vertices.size() &&
        object.mesh->indices == edit_source->indices) edit_source = object.mesh;
}

void Workspaces::extend_edge_selection(const Object& object, bool ring) {
    if (selection_kind != 2 || selected_vertices(object).empty()) return;
    auto extended = quad_edge_selection(*object.mesh, edges, ring);
    if (extended.empty()) return;
    edges = std::move(extended);
    vertices.clear();
    for (const auto& edge : edges) vertices.insert(vertices.end(), edge.begin(), edge.end());
    std::ranges::sort(vertices);
    vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
}

bool Workspaces::delete_selection(const Object& object, const UiCommand& start) const {
    if (!selection_kind || selected_vertices(object).empty()) return false;
    if (selection_kind == 1)
        return start("mesh.blender_edit", {{"id", object.id}, {"method", "delete_vertices"}, {"vertices", vertices}}, "Delete vertices");
    if (selection_kind == 2)
        return start("mesh.blender_edit", {{"id", object.id}, {"method", "delete_edges"}, {"edges", edges}}, "Delete edges");
    return start("mesh.blender_edit", {{"id", object.id}, {"method", "delete_faces"}, {"faces", faces}}, "Delete faces");
}

void Workspaces::mesh_tools(const Object& object, const Scene& scene, bool busy,
                            const UiCommand& invoke, const UiCommand& start) {
    if (object.design) {
        if (cyui::ghostButton("Bake to mesh")) invoke("mesh.bake", {{"id", object.id}}, "Design baked");
        return;
    }
    static constexpr const char* choices[]{"Object", "Vertex", "Edge", "Face"};
    static constexpr const char* operations[]{"Translate", "Rotate", "Scale"};
    static constexpr const char* operation_keys[]{"translate", "rotate", "scale"};
    ImGui::TextUnformatted("Selection");
    auto selection = selection_kind;
    const auto width = (ImGui::GetContentRegionAvail().x - 9.f) / 4.f;
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine(0, 3);
        if (cyui::ghostButton(choices[i], {width, 27})) selection = i;
        if (selection_kind == i) {
            const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine({min.x + 4, max.y - 1}, {max.x - 4, max.y - 1}, cyui::palette().accent, 2.f);
        }
    }
    set_selection_mode(selection);
    const bool ready = !selected_vertices(object).empty();
    if (selection_kind) {
        if (ready) ImGui::Text("%zu vertices   %zu edges   %zu triangles", vertices.size(), edges.size(), faces.size());
        else if (selection_kind == 3) ImGui::TextDisabled("Click selects  /  Ctrl picks one triangle");
        else ImGui::TextDisabled("Click to select  /  Shift-click to add");
    }
    if (selection_kind == 2 && ready && !object.mesh->face_sizes.empty()) {
        if (cyui::ghostButton("Select loop")) extend_edge_selection(object, false);
        ImGui::SameLine();
        if (cyui::ghostButton("Select ring")) extend_edge_selection(object, true);
    }
    if (selection_kind && ImGui::CollapsingHeader("Transform selection")) {
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##vertex-transform", &transform_kind, operations, IM_ARRAYSIZE(operations)))
            transform_value = transform_kind == 2 ? glm::vec3{1} : glm::vec3{};
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat3("##vertex-values", glm::value_ptr(transform_value), 0.01f);
        const auto neutral = glm::vec3(transform_kind == 2 ? 1.f : 0.f);
        ImGui::BeginDisabled(!ready || transform_value == neutral);
        if (cyui::ghostButton("Apply transform", {-1, 29})) {
            glm::vec3 center{};
            for (const auto vertex : vertices) center += object.mesh->vertices[vertex].position;
            invoke("mesh.transform_vertices", {{"id", object.id}, {"operation", operation_keys[transform_kind]},
                {"value", xyz(transform_value)}, {"vertices", vertices},
                {"pivot", xyz(center / static_cast<float>(vertices.size()))}}, "Selection transformed");
        }
        ImGui::EndDisabled();
    } else if (!selection_kind) ImGui::TextDisabled("G Move   R Rotate   S Scale");
    else ImGui::TextDisabled("B box-select   /   Shift adds");

    enum class Parameter { none, length, ratio, levels, segments, axis, plane, operand };
    struct Operation { const char* name; const char* key; Parameter property; float initial; int mode; };
    constexpr Operation tools[]{
        {"Bevel", "bevel", Parameter::length, .05f, 0},
        {"Extrude", "extrude", Parameter::length, .15f, 3},
        {"Inset", "inset", Parameter::length, .06f, 3},
        {"Subdivide edge", "subdivide_edges", Parameter::segments, 1.f, 2},
        {"Delete", "delete_faces", Parameter::none, 0.f, 4},
        {"Subdivision", "subdivision", Parameter::levels, 1.f, 0},
        {"Solidify", "solidify", Parameter::length, .08f, 0},
        {"Mirror", "mirror", Parameter::axis, 0.f, 0},
        {"Bisect", "bisect", Parameter::plane, 0.f, 0},
        {"Weld", "weld", Parameter::length, .001f, 0},
        {"Smooth", "smooth", Parameter::ratio, .35f, 0},
        {"Normals", "recalculate_normals", Parameter::none, 0.f, 0},
        {"Decimate", "decimate", Parameter::ratio, .5f, 0},
        {"Voxel remesh", "remesh", Parameter::length, .04f, 0},
        {"UV unwrap", "uv", Parameter::none, 0.f, 0},
        {"Union", "union", Parameter::operand, 0.f, 0},
        {"Difference", "cut", Parameter::operand, 0.f, 0},
        {"Intersect", "intersect", Parameter::operand, 0.f, 0},
        {"Bridge loops", "bridge_edges", Parameter::none, 0.f, 2},
        {"Fill holes", "fill_holes", Parameter::none, 0.f, 0},
        {"Loop cut", "loop_cut", Parameter::segments, 1.f, 2}
    };
    const auto activate = [&](int index) {
        if (tools[index].mode == 2 || tools[index].mode == 3) set_selection_mode(tools[index].mode);
        if (mesh_method == index) return;
        mesh_method = index;
        amount = tools[index].initial;
        bevel_segments = tools[index].property == Parameter::segments ? 1 : 3;
    };
    const auto row = [&](const char* title, int first, int last) {
        ImGui::Spacing();
        ImGui::TextUnformatted(title);
        const auto cell = (ImGui::GetContentRegionAvail().x - 8.f) / 3.f;
        for (int i = first; i < last; ++i) {
            if ((i - first) % 3) ImGui::SameLine(0, 4);
            if (cyui::ghostButton(tools[i].name, {cell, 28})) activate(i);
            if (mesh_method == i) {
                const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddLine({min.x + 5, max.y - 1}, {max.x - 5, max.y - 1}, cyui::palette().accent, 2.f);
            }
        }
    };
    row("Edit mesh", 0, 5);
    if (selection_kind == 3 && ready && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl &&
        ImGui::IsKeyPressed(ImGuiKey_E)) activate(1);
    const auto& tool = tools[mesh_method];
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted(tools[mesh_method].name);
    Json args{{"id", object.id}, {"method", tool.key}};
    const std::string_view method = tool.key;
    const bool signed_size = method == "extrude" || method == "inset" || method == "solidify";
    static constexpr const char* axes[]{"X", "Y", "Z"};
    switch (tool.property) {
    case Parameter::length:
    case Parameter::ratio:
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat("##value", &amount, tool.property == Parameter::ratio ? .01f : .002f,
            signed_size ? -1000.f : .00001f,
            tool.property == Parameter::ratio ? 1.f : 1000.f, tool.property == Parameter::ratio ? "%.3f" : "%.4f m",
            ImGuiSliderFlags_AlwaysClamp);
        args["value"] = amount;
        break;
    case Parameter::levels: {
        auto levels = static_cast<int>(amount);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##levels", &levels, 1, 3, "%d levels")) amount = static_cast<float>(levels);
        args["value"] = levels;
        break;
    }
    case Parameter::axis:
    case Parameter::plane:
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##operation-axis", &mesh_axis, axes, IM_ARRAYSIZE(axes));
        args["axis"] = std::string(1, "xyz"[mesh_axis]);
        if (tool.property == Parameter::plane) {
            ImGui::SetNextItemWidth(-1);
            ImGui::DragFloat("##plane-offset", &amount, .01f, -1000, 1000, "Offset %.3f m");
            ImGui::Checkbox("Keep positive side", &mesh_positive);
            ImGui::SameLine();
            ImGui::Checkbox("Cap", &mesh_fill);
            args["offset"] = amount;
            args["side"] = mesh_positive ? "positive" : "negative";
            args["cap"] = mesh_fill;
        }
        break;
    case Parameter::operand: {
        const auto found = std::ranges::find(scene.objects, operand, &Object::id);
        if (found == scene.objects.end() || operand == object.id) operand = 0;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##operand", operand ? found->name.c_str() : "Choose operand")) {
            for (const auto& candidate : scene.objects) {
                if (candidate.id == object.id) continue;
                ImGui::PushID(std::to_string(candidate.id).c_str());
                if (ImGui::Selectable(candidate.name.c_str(), candidate.id == operand)) operand = candidate.id;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if (operand) args["operand"] = operand;
        break;
    }
    default: break;
    }
    if (method == "inset") {
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat("##inset-depth", &inset_depth, .002f, -1000, 1000, "Depth %.3f m", ImGuiSliderFlags_AlwaysClamp);
        args["depth"] = inset_depth;
    } else if (method == "bridge_edges") {
        ImGui::SetNextItemWidth(-1);
        ImGui::DragInt("##bridge-twist", &bridge_twist, .2f, -200, 200, "Twist %d", ImGuiSliderFlags_AlwaysClamp);
        args["twist"] = bridge_twist;
    } else if (method == "fill_holes") {
        ImGui::SetNextItemWidth(-1);
        ImGui::DragInt("##hole-sides", &hole_sides, .2f, 0, 500, hole_sides ? "Up to %d sides" : "All sizes",
                       ImGuiSliderFlags_AlwaysClamp);
        args["sides"] = hole_sides;
    }
    if (tool.property == Parameter::segments || method == "bevel") {
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##segments", &bevel_segments, 1, method=="bevel"?32:8, method == "bevel" ? "%d segments" : "%d cuts");
        args["segments"] = bevel_segments;
    }
    const bool have_selection = !selected_vertices(object).empty();
    if (have_selection) {
        if (selection_kind == 2 && (method == "bevel" || method == "subdivide_edges" ||
                                   method == "bridge_edges" || method == "fill_holes" || method == "loop_cut")) args["edges"] = edges;
        if (selection_kind == 3 && (method == "extrude" || method == "inset")) args["faces"] = faces;
        if (method == "smooth" || method == "weld") args["vertices"] = vertices;
    }
    if (method=="bevel") {
        args.erase("method");
        args["radius"]=amount;
        args.erase("value");
        if (!args.contains("edges")) {
            ImGui::SetNextItemWidth(-1);
            ImGui::SliderFloat("##bevel-angle",&bevel_angle,0,180,"Min angle %.1f deg");
            args["angle"]=bevel_angle;
        } else ImGui::TextDisabled("Selected edges only");
        ImGui::Checkbox("Clamp radius",&bevel_clamp);
        ImGui::Checkbox("Smooth bevel",&bevel_smooth);
        args["clamp"]=bevel_clamp;
        args["smooth"]=bevel_smooth;
    }
    const bool wrong_mode = (tool.mode == 4 && !selection_kind) ||
        (tool.mode != 0 && tool.mode != 4 && selection_kind != tool.mode);
    if (wrong_mode || (tool.mode && !have_selection)) ImGui::TextDisabled("Select %s in the viewport",
        tool.mode == 2 ? "edges" : tool.mode == 3 ? "faces" : "mesh components");
    ImGui::BeginDisabled(busy || wrong_mode || (tool.mode && !have_selection) ||
                         (tool.property == Parameter::operand && !operand) || (signed_size && std::abs(amount) < .00001f));
    if (cyui::primaryButton("Apply", {-1, 30})) {
        if (method == "delete_faces") delete_selection(object, start);
        else start(method=="bevel" ? "mesh.bevel" : "mesh.blender_edit", std::move(args), tool.name);
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    row("Shape and surface", 5, 15);
    row("Open boundaries", 18, 20);
    row("Quad topology", 20, 21);
    row("Booleans", 15, 18);
}

void Workspaces::select_geometry(const Object& object, std::uint32_t face, glm::vec3 point, bool extend, bool triangle_only) {
    if (!selection_kind || object.design || face >= object.mesh->indices.size() / 3) return;
    if (!extend || edit_object != object.id || edit_source != object.mesh) {
        vertices.clear();
        faces.clear();
        edges.clear();
    }
    edit_object = object.id;
    edit_source = object.mesh;
    const auto first = static_cast<std::size_t>(face) * 3;
    const std::array triangle{object.mesh->indices[first], object.mesh->indices[first + 1], object.mesh->indices[first + 2]};
    MeshFace polygon{{triangle[0], triangle[1], triangle[2], 0}, 3};
    auto polygon_triangle = face;
    if (!triangle_only && !object.mesh->face_sizes.empty()) {
        std::uint32_t at = 0;
        for (auto count : object.mesh->face_sizes) {
            const auto triangles = count == 4 ? 2u : 1u;
            if (face < at + triangles) {
                const auto* corners = object.mesh->indices.data() + at * 3;
                polygon = {{corners[0], corners[1], corners[2], count == 4 ? corners[5] : 0}, count};
                polygon_triangle = at;
                break;
            }
            at += triangles;
        }
    }
    const auto position = [&](std::uint32_t vertex) { return object.mesh->vertices[vertex].position; };
    if (selection_kind == 1) {
        const auto at = std::ranges::min_element(std::span(polygon.vertices.data(), polygon.size), {}, [&](auto vertex) {
            return glm::length(position(vertex) - point);
        });
        vertices.push_back(*at);
    } else if (selection_kind == 2) {
        int edge = 0;
        float nearest = std::numeric_limits<float>::max();
        for (int n = 0; n < polygon.size; ++n) {
            const auto a = position(polygon.vertices[n]), b = position(polygon.vertices[(n + 1) % polygon.size]);
            const auto ab = b - a;
            const float along = std::clamp(glm::dot(point - a, ab) / std::max(glm::dot(ab, ab), 1e-9f), 0.f, 1.f);
            const float distance = glm::length(a + along * ab - point);
            if (distance < nearest) { edge = n; nearest = distance; }
        }
        auto endpoints = std::array{polygon.vertices[edge], polygon.vertices[(edge + 1) % polygon.size]};
        std::ranges::sort(endpoints);
        if (std::ranges::find(edges, endpoints) == edges.end()) edges.push_back(endpoints);
        vertices.insert(vertices.end(), endpoints.begin(), endpoints.end());
    } else {
        if (std::ranges::find(faces, face) == faces.end()) faces.push_back(face);
        vertices.insert(vertices.end(), triangle.begin(), triangle.end());
        const auto& indices = object.mesh->indices;
        if (polygon.size == 4) {
            const auto second = face == polygon_triangle ? face + 1 : polygon_triangle;
            if (std::ranges::find(faces, second) == faces.end()) faces.push_back(second);
            vertices.insert(vertices.end(), polygon.vertices.begin(), polygon.vertices.end());
        } else if (!triangle_only && object.mesh->face_sizes.empty() && indices.size() < 240000) {
            const auto longest_edge = [&](const std::array<std::uint32_t, 3>& candidate) {
                std::array<std::uint32_t, 2> longest{};
                float distance = 0;
                for (int i = 0; i < 3; ++i) {
                    const auto a = candidate[i], b = candidate[(i + 1) % 3];
                    const auto edge = position(a) - position(b);
                    if (glm::dot(edge, edge) <= distance) continue;
                    distance = glm::dot(edge, edge);
                    longest = {std::min(a, b), std::max(a, b)};
                }
                return longest;
            };
            const auto normal = [&](const std::array<std::uint32_t, 3>& candidate) {
                return glm::cross(position(candidate[1]) - position(candidate[0]),
                                  position(candidate[2]) - position(candidate[0]));
            };
            const auto diagonal = longest_edge(triangle);
            const auto plane = normal(triangle);
            for (std::uint32_t i = 0; i < indices.size() / 3; ++i) {
                if (i == face) continue;
                const std::array neighbor{indices[i * 3], indices[i * 3 + 1], indices[i * 3 + 2]};
                if (std::ranges::find(neighbor, diagonal[0]) == neighbor.end() ||
                    std::ranges::find(neighbor, diagonal[1]) == neighbor.end() || longest_edge(neighbor) != diagonal) continue;
                const auto adjacent = normal(neighbor);
                if (glm::dot(plane, adjacent) <= glm::length(plane) * glm::length(adjacent) * .99998f) continue;
                if (std::ranges::find(faces, i) == faces.end()) faces.push_back(i);
                vertices.insert(vertices.end(), neighbor.begin(), neighbor.end());
                break;
            }
        }
    }
    std::ranges::sort(vertices);
    vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
}

void Workspaces::draw_selection(const Object& object, ImDrawList& draw,
                               const std::function<std::optional<ImVec2>(glm::vec3)>& project, const Mesh* preview) const {
    if (!selection_kind || edit_object != object.id || edit_source != object.mesh) return;
    const auto color = cyui::palette().accentHover;
    const auto& mesh = preview ? *preview : *object.mesh;
    const auto at = [&](std::uint32_t index) {
        return project(local_to_object(object, mesh.vertices[index].position) + object.position);
    };
    constexpr std::size_t overlay_limit = 12000;
    const auto stride = [](std::size_t count) {
        return std::max(std::size_t{1}, (count + overlay_limit - 1) / overlay_limit);
    };
    const auto edge_stride = stride(edges.size());
    for (std::size_t i = 0; i < edges.size(); i += edge_stride) {
        const auto& edge = edges[i];
        const auto a = at(edge[0]), b = at(edge[1]);
        if (a && b) draw.AddLine(*a, *b, color, 3);
    }
    std::map<std::array<std::uint32_t, 2>, int> boundaries;
    const auto face_stride = stride(faces.size());
    for (std::size_t face_index = 0; face_index < faces.size(); face_index += face_stride) {
        const auto face = faces[face_index];
        const auto i = static_cast<std::size_t>(face) * 3;
        const auto* indices = &object.mesh->indices[i];
        const auto a = at(indices[0]), b = at(indices[1]), c = at(indices[2]);
        if (a && b && c) draw.AddTriangleFilled(*a, *b, *c, cyui::alpha(color, .15f));
        if (face_stride > 1) continue;
        for (int n = 0; n < 3; ++n) {
            const auto edge = std::minmax(indices[n], indices[(n + 1) % 3]);
            ++boundaries[{edge.first, edge.second}];
        }
    }
    for (const auto& [edge, count] : boundaries) {
        if (count != 1) continue;
        const auto a = at(edge[0]), b = at(edge[1]);
        if (a && b) draw.AddLine(*a, *b, color, 2);
    }
    const auto vertex_stride = stride(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); i += vertex_stride) {
        const auto point = at(vertices[i]);
        if (point) draw.AddCircleFilled(*point, 4, color);
    }
}

void Workspaces::box_select(const Object& object, ImVec2 low, ImVec2 high, bool extend,
                            const std::function<std::optional<ImVec2>(glm::vec3)>& project) {
    if (!selection_kind || object.design) return;
    if (!extend || edit_object != object.id || edit_source != object.mesh) {
        vertices.clear();
        faces.clear();
        edges.clear();
    }
    edit_object = object.id;
    edit_source = object.mesh;
    const auto& mesh = *object.mesh;
    const auto rotation = object_orientation(object.rotation);
    const auto inside = [&](glm::vec3 local) {
        const auto point = project(object.position + rotation * (local * object.scale));
        return point && point->x >= low.x && point->x <= high.x && point->y >= low.y && point->y <= high.y;
    };
    if (selection_kind == 1) {
        for (std::uint32_t i = 0; i < mesh.vertices.size(); ++i)
            if (inside(mesh.vertices[i].position)) vertices.push_back(i);
    } else if (selection_kind == 2) {
        std::set<std::array<std::uint32_t, 2>> selected(edges.begin(), edges.end());
        for (const auto& face : mesh_faces(mesh)) {
            for (unsigned n = 0; n < face.size; ++n) {
                const auto a = face.vertices[n], b = face.vertices[(n + 1) % face.size];
                if (inside((mesh.vertices[a].position + mesh.vertices[b].position) * .5f))
                    selected.insert({std::min(a, b), std::max(a, b)});
            }
        }
        edges.assign(selected.begin(), selected.end());
        vertices.clear();
        vertices.reserve(edges.size() * 2);
        for (const auto& edge : edges) vertices.insert(vertices.end(), edge.begin(), edge.end());
    } else {
        // A quad is taken or left as a whole, like with a click.
        std::uint32_t triangle = 0;
        for (const auto& face : mesh_faces(mesh)) {
            const auto first = triangle;
            triangle += face.size - 2u;
            glm::vec3 center{};
            for (unsigned n = 0; n < face.size; ++n) center += mesh.vertices[face.vertices[n]].position;
            if (!inside(center / float(face.size))) continue;
            for (auto i = first; i < triangle; ++i) faces.push_back(i);
            vertices.insert(vertices.end(), face.vertices.begin(), face.vertices.begin() + face.size);
        }
        std::ranges::sort(faces);
        faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    }
    std::ranges::sort(vertices);
    vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
}

void Workspaces::graph(const Object* object, std::uint64_t revision, const UiCommand& invoke) {
    if (!object || object->source != "graph" || !object->design) {
        if (cyui::primaryButton("Create graph")) invoke("graph.set", {}, "Graph created");
        ImGui::SameLine();
        ImGui::TextUnformatted("Select a graph object to see its nodes.");
        return;
    }
    if (current_graph != object->id) {
        current_graph = object->id;
        current_node = 0;
        node_state = {};
        node_state.selection = {object->design->at("output").get<std::uint64_t>()};
        fit_graph = true;
    }
    Json graph = *object->design;
    auto& specs = graph.at("nodes");
    const auto output = graph.at("output").get<std::uint64_t>();
    const auto apply = [&] { return invoke("graph.set", {{"id", object->id}, {"graph", graph}}, "Graph updated"); };
    const auto operators = graph_operators();
    std::vector<cyui::Node> nodes;
    std::vector<cyui::NodeLink> links;
    std::map<std::uint64_t, std::size_t> indices;
    std::uint64_t next = 1;
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const auto& spec = specs[i];
        const auto id = spec.at("id").get<std::uint64_t>();
        next = std::max(next, id + 1);
        indices[id] = i;
        const auto point = spec.value("ui", Json::array({50 + i * 170, 60}));
        const auto op = std::ranges::find(operators, spec.at("op").get<std::string>(), &GraphOperator::name);
        const std::string label = op == operators.end() ? spec.at("op").get<std::string>() : op->label;
        cyui::Node node{id, {point.at(0).get<double>(), point.at(1).get<double>()},
            (output == id ? "Output · " : "") + label, {}, {{id * 8 + 1, "Mesh", 0}}, 0};
        const auto inputs = spec.value("inputs", Json::array());
        for (std::size_t n = 0; n < inputs.size(); ++n) {
            const auto pin = id * 8 + n + 2;
            const auto from = inputs[n].get<std::uint64_t>();
            const auto name = label == "Surface scatter" ? (n ? "Shape" : "Surface") : (n ? "Mesh B" : "Input");
            node.inputs.push_back({pin, name, 0});
            if (from) links.push_back({pin, from * 8 + 1, pin, 0});
        }
        nodes.push_back(std::move(node));
    }
    ImGui::SetNextItemWidth(180);
    if (ImGui::BeginCombo("##type", operators[node_kind].label)) {
        for (int i = 0; i < static_cast<int>(operators.size()); ++i)
            if (ImGui::Selectable(operators[i].label, node_kind == i)) node_kind = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (cyui::ghostButton("+ Node")) {
        Json inputs = Json::array();
        for (std::size_t i = 0; i < operators[node_kind].inputs; ++i) inputs.push_back(output);
        specs.push_back({{"id", next}, {"op", operators[node_kind].name}, {"inputs", inputs},
                         {"params", Json::object()}, {"ui", {64 + specs.size() * 35, 110}}});
        if (apply()) node_state.selection = {next};
        return;
    }
    const auto move_nodes = [&](const std::vector<cyui::NodeMove>& changes) {
        auto layout = Json::array();
        for (const auto& move : changes) if (indices.contains(move.id))
            layout.push_back({{"id", move.id}, {"position", {move.position.x, move.position.y}}});
        if (!layout.empty()) invoke("graph.layout", {{"id", object->id}, {"nodes", layout}}, "Graph layout updated");
    };
    ImGui::SameLine();
    if (cyui::ghostButton("Arrange nodes")) {
        move_nodes(cyui::arrangeNodes(nodes, links));
        fit_graph = true;
        return;
    }
    ImGui::SameLine();
    if (cyui::ghostButton("Fit nodes")) fit_graph = true;
    cyui::NodeOptions options;
    options.revision = revision;
    options.width = 156;
    options.canConnect = [](auto from, auto to) {
        return from % 8 == 1 && (to % 8 == 2 || to % 8 == 3) && to / 8 != from / 8;
    };
    const auto room = ImGui::GetContentRegionAvail();
    if (fit_graph && !nodes.empty()) {
        auto low = nodes.front().position, high = low;
        for (const auto& node : nodes) {
            low.x = std::min(low.x, node.position.x);
            low.y = std::min(low.y, node.position.y);
            high.x = std::max(high.x, node.position.x + options.width);
            const auto rows = std::max(node.inputs.size(), node.outputs.size());
            high.y = std::max(high.y, node.position.y + options.header + options.row * static_cast<double>(rows));
        }
        node_state.canvas.view.fit(low, high, room, 22);
        fit_graph = false;
    }
    const auto changed = cyui::nodeEditor("mesh-graph", node_state, nodes, links, room, options);
    bool dirty = false;
    if (changed.moved.committed()) { move_nodes(changed.moved.value); return; }
    if (changed.connect && options.canConnect(changed.connectFrom, changed.connectTo)) {
        const auto target = changed.connectTo / 8;
        if (indices.contains(target)) {
            specs[indices.at(target)]["inputs"][changed.connectTo % 8 - 2] = changed.connectFrom / 8;
            dirty = true;
        }
    }
    for (const auto pin : changed.removeLinks) {
        const auto target = pin / 8;
        if (!indices.contains(target) || pin % 8 < 2) continue;
        auto& inputs = specs[indices.at(target)]["inputs"];
        const auto socket = pin % 8 - 2;
        if (socket < inputs.size()) { inputs[socket] = 0; dirty = true; }
    }
    for (const auto id : changed.removeNodes) {
        if (id == output) continue;
        const auto in_use = std::ranges::any_of(specs, [=](const Json& spec) {
            const auto inputs = spec.value("inputs", Json::array());
            return std::ranges::find(inputs, Json(id)) != inputs.end();
        });
        if (in_use) continue;
        const auto node = std::ranges::find_if(specs, [=](const Json& spec) { return spec.at("id") == id; });
        if (node != specs.end()) { specs.erase(node); dirty = true; }
    }
    if (dirty) apply();
}

void Workspaces::graph_properties(const Object& object, const UiCommand& invoke) {
    if (current_graph != object.id || node_state.selection.empty()) {
        ImGui::TextDisabled("Select a node to edit it.");
        return;
    }
    Json graph = *object.design;
    const auto operators = graph_operators();
    auto& specs = graph.at("nodes");
    const auto output = graph.at("output").get<std::uint64_t>();
    const auto selected = node_state.selection.front();
    const auto found = std::ranges::find_if(specs, [selected](const Json& node) { return node.at("id") == selected; });
    if (found != specs.end()) {
        auto& spec = *found;
        const auto apply = [&] { return invoke("graph.set", {{"id", object.id}, {"graph", graph}}, "Graph updated"); };
        const auto original = spec.value("params", Json::object());
        if (current_node != selected || node_original != original) {
            current_node = selected;
            node_original = node_parameters = original;
        }
        const auto op = std::ranges::find(operators, spec.at("op").get<std::string>(), &GraphOperator::name);
        if (op != operators.end()) {
            ImGui::TextUnformatted(op->label);
            ImGui::BeginDisabled(output == selected);
            if (cyui::ghostButton("Set as output")) {
                graph["output"] = selected;
                apply();
            }
            ImGui::EndDisabled();
            const auto defaults = cymcp::parse_json(op->defaults);
            for (const auto& [key, fallback] : defaults.items()) {
                const auto value = node_parameters.value(key, fallback);
                ImGui::PushID(key.c_str());
                auto label = key;
                std::replace(label.begin(), label.end(), '_', ' ');
                label.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(label.front())));
                if (fallback.is_boolean()) {
                    auto checked = value.is_boolean() ? value.get<bool>() : fallback.get<bool>();
                    if (ImGui::Checkbox(label.c_str(), &checked)) node_parameters[key] = checked;
                } else {
                    ImGui::TextUnformatted(label.c_str());
                    ImGui::SetNextItemWidth(-1);
                    if (fallback.is_number_integer()) {
                        auto number = value.is_number_unsigned() ? value.get<std::uint32_t>() : fallback.get<std::uint32_t>();
                        if (ImGui::DragScalar("##value", ImGuiDataType_U32, &number, 1.f)) node_parameters[key] = number;
                    } else if (fallback.is_number_float()) {
                        auto number = value.is_number() ? value.get<float>() : fallback.get<float>();
                        if (ImGui::DragFloat("##value", &number, .025f, 0, 0, "%.4g")) node_parameters[key] = number;
                    } else if (fallback.is_array()) {
                        auto vector = graph_vector(fallback);
                        try { vector = graph_vector(value); } catch (const cymcp::Error&) {}
                        if (ImGui::DragFloat3("##value", glm::value_ptr(vector), .025f)) node_parameters[key] = xyz(vector);
                    } else {
                        const auto choice = value.is_string() ? value.get<std::string>() : fallback.get<std::string>();
                        if (ImGui::BeginCombo("##value", choice.c_str())) {
                            const std::array choices = key == "axis" ? std::array{"x", "y", "z"} :
                                                                      std::array{"box", "sphere", "knot"};
                            for (const auto item : choices)
                                if (ImGui::Selectable(item, choice == item)) node_parameters[key] = item;
                            ImGui::EndCombo();
                        }
                    }
                }
                ImGui::PopID();
            }
            ImGui::BeginDisabled(node_parameters == node_original);
            if (cyui::primaryButton("Apply parameters")) {
                spec["params"] = node_parameters;
                apply();
            }
            ImGui::EndDisabled();
        }
    } else ImGui::TextDisabled("Select a node to edit it.");
}
} // namespace meshshade
