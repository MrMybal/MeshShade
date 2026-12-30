// SPDX-License-Identifier: GPL-3.0-or-later

    void properties(ImVec2 pos, ImVec2 size, const Object* object, const Scene& scene) {
        panel("##properties", pos, size, ImGuiWindowFlags_NoScrollbar);
        if (object) {
            const auto& p = cyui::palette();
            const auto origin = ImGui::GetCursorScreenPos();
            const auto rgb = inspector.active(*object).color;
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
                door_inspector(scene, object, direct);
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
                if (object) sculpt_tools(*object, scene);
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
            else object_properties(*object, scene);
        }
        else material_properties(*object, scene);
        ImGui::EndChild();
        ImGui::End();
    }

    void object_properties(const Object& object, const Scene& scene) {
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
        module_sockets(object,scene);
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

    void sculpt_tools(const Object& object, const Scene& scene) {
        const auto id = object.id;
        if (object.design) {
            label("Bake this design to a mesh to sculpt it.");
            if (cyui::primaryButton("Bake to mesh", {-1, 31})) invoke("mesh.bake", {{"id", id}}, "Design baked");
            return;
        }
        auto morph_action = [this](const char* op, const Json& args) { invoke(op, args, "Morph updated"); };
        morph_controls(object, morph_action);
        face_panel(object, scene);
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
        zone_controls(object, scene);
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

    void material_properties(const Object& object, const Scene& scene) {
        const auto id = object.id;
        if (object.decal) {
            auto& d=inspector.decal;
            section_title(d.target ? "Projected decal" : "Mesh decal");
            if (d.target) {
                ImGui::TextDisabled("Receiver #%llu",static_cast<unsigned long long>(d.target));
                if (object.mesh->indices.empty()) ImGui::TextWrapped("Move the box back onto the receiver.");
            }
            auto commit_decal = [&] {
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    Json args{{"id",id},{"opacity",d.opacity},{"order",d.order}};
                    if (d.target) {
                        args["angle"]=d.angle;
                        args["offset"]=d.offset;
                        args["dimensions"]=coordinates(inspector.dimensions);
                    }
                    invoke("decal.set",args,"Decal updated");
                }
                inspector.editing |= ImGui::IsItemActive();
            };
            property_label("Opacity");
            ImGui::SliderFloat("##fade",&d.opacity,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp);
            commit_decal();
            property_label("Sort order");
            ImGui::DragInt("##order",&d.order,1,-100000,100000);
            commit_decal();
            if (d.target) {
                property_label("Size XYZ");
                ImGui::DragFloat3("##projector",&inspector.dimensions.x,.002f,.001f,10000.f,"%.3f");
                commit_decal();
                property_label("Cutoff angle");
                ImGui::SliderFloat("##angle",&d.angle,.1f,90.f,"%.1f deg");
                commit_decal();
                property_label("Lift (m)");
                ImGui::DragFloat("##lift",&d.offset,.0001f,0,1,"%.4f");
                commit_decal();
                if (cyui::ghostButton("Freeze to mesh decal",{-1,29}))
                    invoke("decal.freeze",{{"id",id}},"Projection converted to UV mesh");
            }
            if (cyui::ghostButton("Replace RGBA map...",{-1,29})) {
                material_target=id;
                next_file=FileAction::replace_decal;
            }
            if (cyui::ghostButton("Export decals for Unreal + GLB...",{-1,29})) next_file=FileAction::export_decals;
            if (cyui::ghostButton("Convert to opaque mesh",{-1,29})) invoke("decal.clear",{{"id",id}});
            ImGui::TextWrapped("Use the Object tab for placement, rotation and scale.");
            return;
        }
        section_title("Material slots");
        const auto title = [&](std::size_t slot) {
            const auto& name = object.material_at(slot).name;
            return std::to_string(slot) + "   " + (name.empty() ? "Material" : name);
        };
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##material-slot", title(inspector.slot).c_str())) {
            for (std::size_t i = 0; i < object.material_count(); ++i) {
                if (ImGui::Selectable(title(i).c_str(), i == inspector.slot)) {
                    inspector.slot = i;
                    inspector.refresh(object);
                    selected_paint_layer = 0;
                }
                if (i == inspector.slot) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        parallax_controls(object);
        const bool has_coating = bool(inspector.active(object).coating);
        if (!has_coating || ImGui::CollapsingHeader("Manage slots and faces")) {
            ImGui::BeginDisabled(file_job.valid());
            if (cyui::ghostButton("+ Add material", {-1, 28}) && invoke("material.add", {{"id", id}})) {
                inspector.slot = object.material_count();
                selected_paint_layer = 0;
                ImGui::EndDisabled();
                return;
            }
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##copy-material", "Copy slot from scene...")) {
                bool copied = false;
                for (const auto& source : scene.objects) {
                    for (std::size_t i = 0; i < source.material_count(); ++i) {
                        const auto& mat = source.material_at(i);
                        const auto entry = source.name + " #" + std::to_string(source.id) + " / " +
                            std::to_string(i) + "  " + mat.name;
                        if (ImGui::Selectable(entry.c_str())) {
                            copied = invoke("material.add", {{"id", id}, {"copy_from", {{"id", source.id}, {"slot", i}}}},
                                            "Slot copied. Assign faces to use it.");
                        }
                    }
                }
                ImGui::EndCombo();
                if (copied) {
                    inspector.slot = object.material_count();
                    selected_paint_layer = 0;
                    ImGui::EndDisabled();
                    return;
                }
            }
            if (inspector.slot && cyui::ghostButton("Remove material", {-1, 28}) &&
                invoke("material.remove", {{"id", id}, {"slot", inspector.slot}}, "Faces returned to slot 0")) {
                inspector.slot = 0;
                selected_paint_layer = 0;
                ImGui::EndDisabled();
                return;
            }
            const auto faces = workspaces.selected_triangles(object);
            ImGui::BeginDisabled(faces.empty());
            if (cyui::ghostButton("Assign to selected faces", {-1, 28}))
                invoke("material.assign", {{"id", id}, {"slot", inspector.slot},
                    {"triangles", std::vector<std::uint32_t>(faces.begin(), faces.end())}}, "Material assigned");
            ImGui::EndDisabled();
            if (faces.empty()) ImGui::TextDisabled("Select faces in Mesh tools");
            if (cyui::ghostButton("Assign to all faces", {-1, 28}))
                invoke("material.assign", {{"id", id}, {"slot", inspector.slot}, {"all", true}}, "Material assigned");
            ImGui::EndDisabled();
        }
        ImGui::Separator();
        section_title("Surface");
        const auto update = [&] {
            invoke("material.set", {{"id", id}, {"color", coordinates(inspector.linear_color())},
                                    {"roughness", inspector.rough}, {"metallic", inspector.metal}});
        };
        property_label("Slot name");
        ImGui::InputText("##material-name", inspector.material_name.data(), inspector.material_name.size());
        if (ImGui::IsItemDeactivatedAfterEdit())
            invoke("material.set", {{"id", id}, {"name", inspector.material_name.data()},
                                    {"color", coordinates(inspector.active(object).color)},
                                    {"roughness", inspector.rough}, {"metallic", inspector.metal}});
        inspector.editing |= ImGui::IsItemActive();
        property_label(inspector.active(object).coating ? "Paint" : "Base color");
        ImGui::ColorEdit3("##color", inspector.color, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_DisplayHex);
        if (ImGui::IsItemDeactivatedAfterEdit()) update();
        inspector.track_surface();
        property_label("Roughness");
        ImGui::SliderFloat("##rough", &inspector.rough, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) update();
        inspector.track_surface();
        property_label("Metallic");
        ImGui::SliderFloat("##metal", &inspector.metal, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) update();
        inspector.track_surface();
        ImGui::Spacing();
        ImGui::Separator();
        if (object.material_count()==1 && !object.design && !has_coating && !object.material.paint &&
            !object.material.shaderixel && cyui::ghostButton("Use UV mesh as decal...",{-1,26})) {
            material_target=id;
            next_file=FileAction::use_decal;
        }
        section_title("Shaderixel");
        if (inspector.active(object).shaderixel)
            label(inspector.active(object).shaderixel->at("name").get_ref<const std::string&>().c_str());
        if (inspector.active(object).texture_files)
            label(inspector.active(object).textures ? "Texture maps connected" : "Texture files missing");
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::primaryButton("Load preset or SXL", {-1, 31})) {
            material_target = id;
            next_file = FileAction::material;
        }
        const auto& link = inspector.active(object).link;
        if (link) {
            ImGui::TextWrapped("Live  %s", cymcp::path_utf8(link->source.filename()).c_str());
            if (cyui::ghostButton("Unlink Shaderixel", {-1, 26}))
                invoke("material.unlink", {{"id", id}}, "Shaderixel disconnected");
        } else if (cyui::ghostButton("Link SXL on save...", {-1, 26})) {
            material_target = id;
            next_file = FileAction::link_sxl;
        }
        if (!link_error.empty()) ImGui::TextWrapped("%s", link_error.c_str());
        const auto target = session.unreal_link();
        if (!target.empty()) {
            ImGui::TextWrapped("Unreal  %s", cymcp::path_utf8(target.filename()).c_str());
            if (cyui::ghostButton("Disconnect Unreal", {-1, 26}))
                invoke("scene.stop_unreal", Json::object(), "Unreal disconnected");
        } else if (has_coating && cyui::ghostButton("Link Unreal...", {-1, 26})) {
            next_file = FileAction::link_unreal;
        }
        if (has_coating) {
            auto& coating = inspector.coating;
            const auto update_parameter = [&](const char* name, Json value) {
                if (ImGui::IsItemDeactivatedAfterEdit())
                    invoke("material.coating", {{"id", id}, {"parameters", {{name, std::move(value)}}}});
                inspector.track_surface();
            };
            const auto palette = [&](const char* name, glm::vec3& rgb) {
                property_label(name);
                ImGui::PushID(name);
                ImGui::ColorEdit3("##rgb", &rgb.x, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_DisplayHex);
                update_parameter(name, coordinates(glm::convertSRGBToLinear(rgb)));
                ImGui::PopID();
            };
            const auto slider = [&](std::size_t i) {
                const auto field = Coating::controls[i];
                property_label(i == 11 ? "Rough. variation" : field.name);
                ImGui::PushID(field.name);
                ImGui::SliderFloat("##value", &coating.values[i], 0, field.maximum, "%.3f",
                    ImGuiSliderFlags_AlwaysClamp | (field.maximum > 12 ? ImGuiSliderFlags_Logarithmic : 0));
                update_parameter(field.name, coating.values[i]);
                ImGui::PopID();
            };
            bool curvature = coating.vertex_wear > 0;
            if (ImGui::Checkbox("Auto edge wear", &curvature))
                invoke("material.coating", {{"id", id}, {"parameters", {{"VertexWear", curvature ? 1.f : 0.f}}}});
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Convex curvature to vertex red. Export static FBX for Unreal.");
            if (curvature) {
                property_label("VertexWear");
                ImGui::SliderFloat("##vertex-wear", &coating.vertex_wear, .001f, 1.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
                update_parameter("VertexWear", coating.vertex_wear);
            }
            for (auto i : {2, 4, 3, 5}) slider(i);
            palette("Alloy", coating.alloy);
            palette("Oxide", coating.oxide);
            if (ImGui::CollapsingHeader("Tiling, detail and finish"))
                for (auto i : {0, 1, 6, 7, 8, 9, 10, 11, 12}) slider(i);
            property_label("Unreal parent");
            ImGui::InputText("##parent", inspector.parent.data(), inspector.parent.size());
            if (ImGui::IsItemDeactivatedAfterEdit())
                invoke("material.coating", {{"id", id}, {"parent", inspector.parent.data()}});
            inspector.editing |= ImGui::IsItemActive();
            if (cyui::ghostButton("Save coating preset", {-1, 28})) {
                material_target = id;
                next_file = FileAction::save_coating;
            }
            if (cyui::ghostButton("Export Unreal instances", {-1, 28}))
                next_file = FileAction::unreal_instances;
        }
        ImGui::EndDisabled();
        if (has_coating && !ImGui::CollapsingHeader("Paint canvas and other maps")) return;
        section_title("Paint canvas");
        const auto& stack = inspector.active(object).paint;
        int resolution = stack ? stack->resolution : default_paint_side;
        ImGui::BeginDisabled(file_job.valid() || (stack && !stack->empty_pixels()));
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputInt("##paint-resolution", &resolution, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue))
            invoke("paint.resolution", {{"id", id}, {"resolution", resolution}}, "Paint size updated");
        ImGui::EndDisabled();
        ImGui::TextDisabled("1 to %d px before painting", max_paint_side);
        ImGui::Separator();
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::ghostButton("Apply brass preset"))
            invoke("material.shaderixel_import", {{"id", id}}, "Shaderixel material applied");
        if (cyui::ghostButton("Load PBR maps")) {
            material_target = id;
            next_file = FileAction::shaderixel_maps;
        }
        if (cyui::ghostButton("Bake high to low")) {
            material_target = id;
            bake_source = 0;
            next_file = FileAction::bake_detail;
        }
        if (cyui::ghostButton("Bake mesh maps")) {
            material_target = id;
            next_file = FileAction::bake_maps;
        }
        ImGui::EndDisabled();
        if (const auto& maps = inspector.active(object).unpainted_textures)
            for (std::size_t i = 0; i < maps->images.size(); ++i)
                if (maps->files.contains(TextureSet::names[i]))
                    ImGui::TextDisabled("%s   %u x %u", TextureSet::names[i], maps->images[i]->width, maps->images[i]->height);
        if (inspector.active(object).texture_files && cyui::ghostButton("Clear texture maps"))
            invoke("material.clear_textures", {{"id", id}});
    }
