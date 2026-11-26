// SPDX-License-Identifier: GPL-3.0-or-later

    void properties(ImVec2 pos, ImVec2 size, const Object* object, const Scene& scene) {
        panel("##properties", pos, size, ImGuiWindowFlags_NoScrollbar);
        if (object) {
            const auto& p = cyui::palette();
            const auto origin = ImGui::GetCursorScreenPos();
            const auto rgb = object->material.color;
            const auto tint = ImGui::ColorConvertFloat4ToU32(ImVec4(rgb.x, rgb.y, rgb.z, 1));
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(origin, {origin.x + 34, origin.y + 34}, p.bg3, 6);
            draw_icon(*draw, Icon::cube, {origin.x + 17, origin.y + 17}, cyui::mix(p.textDim, tint, .38f), 20);
            ImGui::Dummy({34, 34});
            ImGui::SameLine(0, 10);
            ImGui::BeginGroup();
            ImGui::PushFont(cyui::boldFont(), 19);
            const auto corner = ImGui::GetCursorScreenPos();
            const auto name_width = ImGui::GetContentRegionAvail().x;
            draw->PushClipRect(corner, {corner.x + name_width, corner.y + 22}, true);
            ImGui::TextUnformatted(object->name.c_str());
            draw->PopClipRect();
            ImGui::PopFont();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", object->name.c_str());
            ImGui::PushFont(cyui::uiFont(), 14);
            label(source_label(object->source));
            ImGui::PopFont();
            ImGui::EndGroup();
            inspector.refresh(*object);
            inspector.editing = false;
        } else section_title("Properties");
        const char* names[]{mode == Mode::paint ? "Brush" : "Tools", mode == Mode::paint ? "Layer" : "Object", "Material"};
        const float tab_width = (ImGui::GetContentRegionAvail().x - 8) / 3;
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine(0, 4);
            ImGui::BeginDisabled(!object && i != 0);
            if (underline_tab(names[i], inspector_tab == i, {tab_width, 29})) inspector_tab = i;
            ImGui::EndDisabled();
        }
        ImGui::Separator();
        ImGui::BeginChild("inspector-content", {0, 0}, ImGuiChildFlags_None);
        if (inspector_tab == 0 || !object) {
            const UiCommand direct = [this](const char* name, Json args, const char* title) {
                return invoke(name, std::move(args), title);
            };
            const UiCommand worker = [this](const char* name, Json args, const char* title) {
                if (file_job.valid()) return false;
                start_task(name, std::move(args), title);
                return true;
            };
            switch (mode) {
            case Mode::cad:
                workspaces.cad(object, file_job.valid(), worker, open_sketch);
                open_sketch = false;
                break;
            case Mode::architecture:
                workspaces.bim(object, direct);
                break;
            case Mode::graph:
                if (object && object->source == "graph") {
                    workspaces.graph_properties(*object, direct);
                    ImGui::Spacing();
                    ImGui::Separator();
                    section_title("Output");
                    const auto triangles = std::to_string(object->mesh->indices.size() / 3) + " triangles";
                    const auto vertices = std::to_string(object->mesh->vertices.size()) + " vertices";
                    label(vertices.c_str());
                    label(triangles.c_str());
                } else label("Select a geometry graph.");
                break;
            case Mode::sculpt:
                if (object) sculpt_tools(*object);
                else label("Select a mesh to sculpt.");
                break;
            case Mode::paint:
                paint_tools(object, scene);
                break;
            case Mode::physics:
                physics_tools(object, scene);
                break;
            case Mode::retopo:
                retopo_tools(object, scene);
                break;
            case Mode::animation:
                {
                    const auto width = (ImGui::GetContentRegionAvail().x - 6.f) * .5f;
                    const bool rig = rig_panel_active();
                    if (underline_tab("Object keys", !rig, {width, 28})) rig_panel(false);
                    ImGui::SameLine(0, 6);
                    if (underline_tab("Armature", rig, {width, 28})) rig_panel(true);
                    ImGui::Separator();
                    if (rig_panel_active()) rig_tools(object, scene);
                    else animation_tools(object, scene);
                }
                break;
            case Mode::model:
                if (object) {
                    const auto width = (ImGui::GetContentRegionAvail().x - 4.f) * .5f;
                    if (underline_tab("Mesh tools", orbit.model_panel == "tools", {width, 27})) model_panel(false);
                    ImGui::SameLine(0, 4);
                    if (underline_tab("Modifiers", orbit.model_panel == "modifiers", {width, 27})) model_panel(true);
                    ImGui::Separator();
                    if (orbit.model_panel == "modifiers") modifier_tools(*object, scene);
                    else workspaces.mesh_tools(*object, scene, file_job.valid(), direct, worker);
                } else label("Select an object in the scene.");
                break;
            }
        } else if (inspector_tab == 1) {
            if (mode == Mode::paint) paint_layer_properties(*object);
            else object_properties(*object);
        }
        else material_properties(*object);
        ImGui::EndChild();
        ImGui::End();
    }

    void object_properties(const Object& object) {
        const auto id = object.id;
        section_title("Placement");
        xyz_property("Position", inspector.position, -100000, 100000, [&](vec3 value) {
            invoke("object.transform", {{"id", id}, {"position", coordinates(value)}});
        });
        if (!object.design) {
            xyz_property("Rotation (°)", inspector.rotation, -36000, 36000, [&](vec3 value) {
                invoke("object.transform", {{"id", id}, {"rotation", coordinates(value)}});
            });
            xyz_property("Scale", inspector.scale, .001f, 1000, [&](vec3 value) {
                invoke("object.transform", {{"id", id}, {"scale", coordinates(value)}});
            });
            if (cyui::ghostButton("Duplicate mesh")) invoke("object.duplicate", {{"id", id}}, "Object duplicated");
        }
        if (object.source == "box" || object.source == "sphere" || object.source == "knot" || object.source == "plane" ||
            object.source == "cylinder" || object.source == "cone" || object.source == "torus") {
            xyz_property("Dimensions", inspector.dimensions, 0.001f, 10000.f, [&](vec3 value) {
                invoke("object.transform", {{"id", id}, {"dimensions", coordinates(value)}});
            });
        }
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Array copies")) {
            const auto update = [&] { invoke("mesh.array", {{"id", id}, {"count", inspector.count},
                                                            {"step", coordinates(inspector.step)}}); };
            property_label("Count");
            ImGui::SliderInt("##copies", &inspector.count, 1, 32, "%d", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemDeactivatedAfterEdit()) update();
            inspector.editing |= ImGui::IsItemActive();
            xyz_property("Spacing", inspector.step, -100000, 100000, [&](vec3) { update(); });
        }
    }

    void property_label(const char* title) {
        ImGui::AlignTextToFramePadding();
        label(title);
        ImGui::SameLine(std::clamp(ImGui::GetWindowWidth() * .37f, 88.f, 122.f));
        ImGui::SetNextItemWidth(-1);
    }

    void xyz_property(const char* title, vec3& value, float low, float high,
                      const std::function<void(vec3)>& changed) {
        ImGui::PushID(title);
        label(title);
        const auto cell = (ImGui::GetContentRegionAvail().x - 8) / 3;
        constexpr const char* axes[]{"X %.2f", "Y %.2f", "Z %.2f"};
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine(0, 4);
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(cell);
            ImGui::DragFloat("##axis", &value[i], .02f, low, high, axes[i], ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemDeactivatedAfterEdit()) changed(value);
            inspector.editing |= ImGui::IsItemActive();
            ImGui::PopID();
        }
        ImGui::PopID();
    }

    void sculpt_tools(const Object& object) {
        const auto id = object.id;
        if (object.design) {
            label("Bake this design to a mesh to sculpt it.");
            if (cyui::primaryButton("Bake to mesh", {-1, 31})) invoke("mesh.bake", {{"id", id}}, "Design baked");
            return;
        }
        section_title("Sculpt brushes");
        const auto width = (ImGui::GetContentRegionAvail().x - 8.f) / 3.f;
        for (int i = 0; i < IM_ARRAYSIZE(sculpt_names); ++i) {
            if (i % 3) ImGui::SameLine(0, 4);
            if (cyui::ghostButton(sculpt_names[i], {width, 27})) brush = i;
            if (brush == i) {
                const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddLine({lo.x + 4, hi.y - 1}, {hi.x - 4, hi.y - 1}, cyui::palette().accent, 2.f);
            }
        }
        label("Shift smooths   /   Alt reverses");
        property_label("Radius (m)");
        ImGui::SliderFloat("##radius", &brush_radius, 0.025f, 1.25f, "%.3f");
        property_label("Strength");
        ImGui::SliderFloat("##strength", &brush_strength, 0.005f, 0.25f, "%.3f");
        property_label("Symmetry");
        ImGui::CheckboxFlags("X", &symmetry, 1u);
        ImGui::SameLine(0, 5);
        ImGui::CheckboxFlags("Y", &symmetry, 2u);
        ImGui::SameLine(0, 5);
        ImGui::CheckboxFlags("Z", &symmetry, 4u);
        if (ImGui::CollapsingHeader("Mask controls")) {
            constexpr const char* names[]{"Invert", "Fill", "Smooth mask", "Sharpen", "Clear"};
            constexpr const char* methods[]{"invert", "fill", "smooth", "sharpen"};
            for (int i = 0; i < IM_ARRAYSIZE(names); ++i) {
                if (i % 2) ImGui::SameLine(0, 4);
                if (cyui::ghostButton(names[i], {(ImGui::GetWindowWidth() - 37.f) * .5f, 27})) {
                    if (i == 4) invoke("mesh.clear_mask", {{"id", id}}, "Sculpt mask cleared");
                    else invoke("mesh.filter_mask", {{"id", id}, {"method", methods[i]}}, "Sculpt mask updated");
                }
            }
            property_label("Threshold");
            ImGui::SliderFloat("##mask-threshold", &sculpt_mask_threshold, .05f, .99f, "%.2f");
            property_label("Thickness");
            ImGui::DragFloat("##mask-thickness", &sculpt_extract_thickness, .002f, 0, 10,
                             "%.3f m", ImGuiSliderFlags_AlwaysClamp);
            if (cyui::ghostButton("Extract masked mesh", {-1, 28}))
                invoke("mesh.extract_mask", {{"id", id}, {"threshold", sculpt_mask_threshold},
                    {"thickness", sculpt_extract_thickness}}, "Masked mesh created");
        }
        if (!ImGui::CollapsingHeader("Topology", ImGuiTreeNodeFlags_DefaultOpen)) return;
        ImGui::Text("%zu vertices  /  %zu triangles", object.mesh->vertices.size(), object.mesh->indices.size() / 3);
        if (!object.sculpt_levels.empty()) {
            auto level = static_cast<int>(object.sculpt_level);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderInt("##sculpt-level", &level, 0,
                static_cast<int>(object.sculpt_levels.size() - 1), "Level %d"))
                invoke("mesh.sculpt_level", {{"id", id}, {"level", level}});
        }
        if (cyui::ghostButton("+ Add level")) invoke("mesh.subdivide", {{"id", id}});
        if (object.sculpt_level + 1 < object.sculpt_levels.size() && cyui::ghostButton("Delete higher levels"))
            invoke("mesh.sculpt_delete_higher", {{"id", id}}, "Higher levels removed. Ctrl+Z to undo.");
        property_label("Voxel size");
        ImGui::DragFloat("##sculpt-voxel", &sculpt_voxel, .001f, .001f, 100.f, "%.3f m", ImGuiSliderFlags_AlwaysClamp);
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::ghostButton("Voxel remesh", {-1, 28}))
            start_task("mesh.blender_edit", {{"id", id}, {"method", "remesh"}, {"value", sculpt_voxel}}, "Voxel remesh");
        ImGui::EndDisabled();
    }

    void material_properties(const Object& object) {
        const auto id = object.id;
        section_title("Surface");
        const auto update = [&] {
            invoke("material.set", {{"id", id}, {"color", inspector.color},
                                    {"roughness", inspector.rough}, {"metallic", inspector.metal}});
        };
        property_label("Base color");
        ImGui::ColorEdit3("##color", inspector.color, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_DisplayHex);
        if (ImGui::IsItemDeactivatedAfterEdit()) update();
        inspector.editing |= ImGui::IsItemActive();
        property_label("Roughness");
        ImGui::SliderFloat("##rough", &inspector.rough, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) update();
        inspector.editing |= ImGui::IsItemActive();
        property_label("Metallic");
        ImGui::SliderFloat("##metal", &inspector.metal, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) update();
        inspector.editing |= ImGui::IsItemActive();
        ImGui::Spacing();
        ImGui::Separator();
        section_title("Shaderixel");
        if (object.material.shaderixel)
            label(object.material.shaderixel->at("name").get_ref<const std::string&>().c_str());
        if (object.material.texture_files)
            label(object.material.textures ? "Texture maps connected" : "Texture files missing");
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::primaryButton("Load preset", {-1, 31})) {
            material_target = id;
            next_file = FileAction::material;
        }
        if (cyui::ghostButton("Apply brass preset"))
            invoke("material.shaderixel_import", {{"id", id}}, "Shaderixel material applied");
        if (cyui::ghostButton("Load PBR maps")) {
            material_target = id;
            next_file = FileAction::shaderixel_maps;
        }
        if (cyui::ghostButton("Bake mesh maps")) {
            material_target = id;
            next_file = FileAction::bake_maps;
        }
        ImGui::EndDisabled();
        if (object.material.texture_files && cyui::ghostButton("Clear texture maps"))
            invoke("material.clear_textures", {{"id", id}});
    }
