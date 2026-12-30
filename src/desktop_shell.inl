// SPDX-License-Identifier: GPL-3.0-or-later

    void header(float width, const Object* selected) {
        panel("##header", {0, 0}, {width, header_height}, ImGuiWindowFlags_NoScrollbar);
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        draw_icon(draw, Icon::brand, {27, 26}, p.accent, 24);
        ImGui::SetCursorPos({46, 15});
        ImGui::PushFont(cyui::boldFont(), 19);
        ImGui::TextUnformatted("MeshShade");
        ImGui::PopFont();
        draw.AddLine({153, 16}, {153, 38}, p.lineStrong);

        ImGui::SetCursorPos({162, 11});
        if (cyui::ghostButton("File", {43, 32})) ImGui::OpenPopup("files");
        if (ImGui::BeginPopup("files")) {
            if (ImGui::MenuItem("AI Reconstruction")) reconstruction_open = true;
            if (ImGui::MenuItem("New project", "Ctrl+N", false, !file_job.valid())) request_project(ProjectAction::fresh);
            if (ImGui::MenuItem("Open project", "Ctrl+O", false, !file_job.valid())) request_project(ProjectAction::open);
            if (ImGui::BeginMenu("Open recent", !recent_projects.empty() && !file_job.valid())) {
                for (std::size_t i = 0; i < recent_projects.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    const auto& path = recent_projects[i];
                    const auto name = cymcp::path_utf8(path.stem());
                    if (ImGui::MenuItem(name.c_str())) request_project(ProjectAction::open, path);
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", cymcp::path_utf8(path).c_str());
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Save", "Ctrl+S", false, !welcome && !file_job.valid())) save_project(false);
            if (ImGui::MenuItem("Save as", "Ctrl+Shift+S", false, !welcome && !file_job.valid())) save_project(true);
            ImGui::Separator();
            const auto action_item = [&](FileAction action, const char* name) {
                const auto available = action == FileAction::paint_export ? selected && inspector.active(*selected).textures :
                    action != FileAction::export_step || (selected && selected->source == "cad");
                if (ImGui::MenuItem(name, nullptr, false, available)) {
                    if (action == FileAction::export_step || action == FileAction::paint_export) material_target = selected->id;
                    next_file = action;
                }
            };
            if (ImGui::BeginMenu("Import", !file_job.valid())) {
                action_item(FileAction::import_mesh, "3D model");
                action_item(FileAction::import_step, "STEP solid");
                action_item(FileAction::import_ifc, "IFC model");
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Export", !welcome && !file_job.valid())) {
                action_item(FileAction::export_mesh, "3D model");
                action_item(FileAction::export_step, "STEP solid");
                action_item(FileAction::export_ifc, "IFC model");
                action_item(FileAction::export_plan, "Dimensioned plan");
                action_item(FileAction::paint_export, "PBR textures");
                action_item(FileAction::render_png, "Render image");
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Load study scene", nullptr, false, !file_job.valid())) request_project(ProjectAction::demo);
            std::error_code ec;
            if (!file_job.valid() && std::filesystem::is_regular_file(visit_path(),ec) &&
                ImGui::MenuItem("Visite à pied", "F9")) enter_visit();
#ifdef _WIN32
            if (ImGui::MenuItem("Documentation", "F1")) open_documentation();
#endif
#if defined(_WIN32) || defined(__linux__)
            if (ImGui::MenuItem("Check for updates…")) {
                updates.check();
                open_updates = true;
            }
#endif
            if (ImGui::MenuItem("Quit")) request_project(ProjectAction::close);
            ImGui::EndPopup();
        }
        if (open_updates) {
            ImGui::OpenPopup("MeshShade updates");
            open_updates = false;
        }
        if (ImGui::BeginPopupModal("MeshShade updates", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 390);
            const auto& status = updates.error().empty() ? updates.message() : updates.error();
            ImGui::TextUnformatted(status.c_str());
            ImGui::PopTextWrapPos();
            if (updates.available()) {
                ImGui::BeginDisabled(updates.busy());
                if (cyui::primaryButton("Open CyInstaller", {149, 32})) {
                    updates.show_update();
                    if (updates.error().empty()) ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
            }
            if (cyui::ghostButton("Close", {86, 32}) || ImGui::IsKeyPressed(ImGuiKey_Escape))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (welcome) {
            ImGui::SetCursorPos({width - 47, 11});
            if (icon_button("##search-commands", Icon::search, "Search commands (Ctrl+Shift+F)", false, {33, 32}))
                open_command_palette = true;
            command_palette(selected);
            draw.AddLine({0, header_height - 1}, {width, header_height - 1}, p.line);
            project_confirmation();
            recovery_prompt();
            file_modal(selected);
            ImGui::End();
            return;
        }
        const auto title_width = std::clamp(ImGui::CalcTextSize(project_name.c_str()).x + 57, 108.f, 181.f);
        draw.AddRectFilled({260, 10}, {260 + title_width, 43}, p.bg2, 5);
        draw_icon(draw, Icon::cube, {277, 26}, p.textDim, 15);
        draw.PushClipRect({291, 11}, {241 + title_width, 42}, true);
        draw.AddText({291, 26.5f - ImGui::GetFontSize() * .5f}, p.text, project_name.c_str());
        draw.PopClipRect();
        if (title_dirty) draw.AddCircleFilled({248 + title_width, 26}, 3, p.accentHover, 12);
        if (ImGui::IsMouseHoveringRect({260, 11}, {260 + title_width, 43}) && !project_path.empty())
            ImGui::SetTooltip("%s", cymcp::path_utf8(project_path).c_str());
        if (width >= compact_chrome_at) workspace_tabs(width, 9, 272 + title_width);
        ImGui::SetCursorPos({208, 11});
        if (cyui::ghostButton("Edit", {43, 32})) ImGui::OpenPopup("edit");
        if (ImGui::BeginPopup("edit")) {
            if (ImGui::MenuItem("Undo", "Ctrl+Z")) invoke("history.undo", {}, "Undo");
            if (ImGui::MenuItem("Redo", "Ctrl+Shift+Z")) invoke("history.redo", {}, "Redo");
            if (ImGui::MenuItem("Scene lighting...")) open_lighting = true;
            if (ImGui::MenuItem("Run Python extension...")) {
                available_plugins = session.tools().invoke("plugins.list", Json::object());
                open_plugins = true;
            }
            ImGui::EndPopup();
        }
        if (open_plugins) {
            ImGui::OpenPopup("Python extensions");
            open_plugins = false;
        }
        if (available_plugins.is_object()) plugins_modal();
        lighting_modal();

        ImGui::SetCursorPos({width - 205, 11});
        if (icon_button("##search-commands", Icon::search, "Search commands (Ctrl+Shift+F)", false, {32, 32}))
            open_command_palette = true;
        ImGui::SetCursorPos({width - 168, 11});
        if (icon_button("##panels", Icon::panels, "Show or hide panels", false, {32, 32})) ImGui::OpenPopup("panels");
        if (ImGui::BeginPopup("panels")) {
            ImGui::MenuItem("Scene", nullptr, &show_scene);
            ImGui::MenuItem("Inspector", nullptr, &show_inspector);
            if (mode == Mode::paint) ImGui::MenuItem("Brush material shelf", nullptr, &paint_shelf_open);
            ImGui::EndPopup();
        }
#ifdef MESHSHADE_HAS_AI
        ImGui::SetCursorPos({width - 132, 11});
        if (icon_button("##assistant", Icon::spark, "Design assistant", false, {32, 32}))
            ImGui::OpenPopup("Design assistant");
        assistant_modal();
#endif
        ImGui::SetCursorPos({width - 98, 11});
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::primaryButton("Render", {84, 32})) next_file = FileAction::render_png;
        ImGui::EndDisabled();
        draw.AddLine({0, header_height - 1}, {width, header_height - 1}, p.line);
        command_palette(selected);
        project_confirmation();
        recovery_prompt();
        file_modal(selected);
        ImGui::End();
    }

    void switch_workspace(std::size_t index) {
        const auto target = static_cast<Mode>(index);
        if (target == mode) return;
        auto args = Json{{"workspace", workspace_ids[index]}};
        if (target != Mode::physics && orbit.physics_frame) args["physics_frame"] = 0;
        if (invoke("view.set", std::move(args))) {
            mode = target;
            inspector_tab = 0;
            welcome = false;
        }
    }

    void workspace_tabs(float width, float y, float minimum_x = 0) {
        constexpr const char* names[]{"Model", "Sculpt", "CAD", "Architecture", "Nodes", "Paint", "Physics", "Animation", "Retopo"};
        std::array<float, workspace_ids.size()> widths{};
        float row = 4.f * (widths.size() - 1);
        for (std::size_t i = 0; i < widths.size(); ++i) {
            widths[i] = ImGui::CalcTextSize(names[i]).x + 23;
            row += widths[i];
        }
        ImGui::SetCursorPos({std::max(minimum_x, (width - row) * .5f), y});
        for (std::size_t i = 0; i < workspace_ids.size(); ++i) {
            if (i) ImGui::SameLine(0, 4);
            const auto active = mode == static_cast<Mode>(i);
            if (underline_tab(names[i], active, {widths[i], 34}) && !active) switch_workspace(i);
        }
    }

    void navigation(float width) {
        panel("##workspaces", {0, header_height}, {width, workspace_height}, ImGuiWindowFlags_NoScrollbar);
        workspace_tabs(width, 1);
        const float bottom = header_height + workspace_height - 1;
        ImGui::GetWindowDrawList()->AddLine({0, bottom}, {width, bottom}, cyui::palette().line);
        ImGui::End();
    }

    void viewport_toolbar(const ViewRect& view, bool path_available) {
        constexpr auto flags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar;
        panel("##camera-tools", {view.x + 13, view.y + 12}, {136, 33}, flags);
        ImGui::SetCursorPos({0, 0});
        ImGui::PushStyleColor(ImGuiCol_Button, cyui::vec(cyui::palette().bg2));
        if (ImGui::Button(photo_shown ? "Photo" : "Perspective", {131, 31})) ImGui::OpenPopup("view-orbit");
        ImGui::PopStyleColor();
        const auto corner = ImGui::GetItemRectMax();
        draw_icon(*ImGui::GetWindowDrawList(), Icon::down, {corner.x - 12, corner.y - 15}, cyui::palette().textDim, 12);
        if (ImGui::BeginPopup("view-orbit")) {
            const auto turn = [&](const char* text, float yaw, float pitch) {
                if (!ImGui::MenuItem(text)) return;
                orbit.yaw = yaw;
                orbit.pitch = pitch;
                save_camera(orbit, true);
            };
            turn("Front", -1.5707963f, 0);
            turn("Right", 0, 0);
            turn("Top", -1.5707963f, 1.53f);
            ImGui::EndPopup();
        }
        ImGui::End();
        panel("##shading-tools", {view.x + view.width - shading_tools_width - 12, view.y + 12},
              {shading_tools_width, 37}, flags);
        const auto region = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddRectFilled(region, {region.x + shading_tools_width, region.y + 36}, cyui::palette().bg2, 7);
        ImGui::SetCursorPos({3, 2});
        if (tab_button("Material", !orbit.path_preview && !(orbit.cyveyl_preview && cyveyl_available), {72, 32})) {
            orbit.path_preview = false;
            orbit.cyveyl_preview = false;
            invoke("view.set", {{"path_preview", false},{"cyveyl_preview",false}});
        }
        ImGui::SameLine(0, 3);
        ImGui::BeginDisabled(!path_available);
        if (tab_button("Path", orbit.path_preview && path_available, {52, 32}) && !orbit.path_preview) {
            orbit.path_preview = true;
            orbit.cyveyl_preview = false;
            invoke("view.set", {{"path_preview", true}});
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", path_available ? "Progressive path tracing" : "Path tracing is unavailable at this triangle count");
        ImGui::EndDisabled();
        ImGui::SameLine(0,3);
        ImGui::BeginDisabled(!cyveyl_available);
        if (tab_button("Cyveyl",orbit.cyveyl_preview && cyveyl_available,{68,32})) {
            orbit.path_preview=false;
            orbit.cyveyl_preview=true;
            invoke("view.set",{{"cyveyl_preview",true}});
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",cyveyl_available?"Cyveyl ReSTIR / automatic refinement":"Requires Cyveyl and Vulkan ray queries");
        ImGui::EndDisabled();
        ImGui::End();
    }

    void tool_rail(float top, float height, const Object* selected) {
        panel("##tool-rail", {0, top}, {tool_rail_width, height}, ImGuiWindowFlags_NoScrollbar);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, height < 430 ? 3.f : 5.f});
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        draw.AddLine({tool_rail_width - 1, top}, {tool_rail_width - 1, top + height}, p.line);
        const auto button = [&](const char* id, Icon icon, const char* tip, bool active = false) {
            ImGui::SetCursorPosX((tool_rail_width - 35) * .5f);
            return icon_button(id, icon, tip, active, {35, 34});
        };
        if (button("##add", Icon::add, "Add to scene")) ImGui::OpenPopup("add");
        if (ImGui::BeginPopup("add")) {
            if (ImGui::MenuItem("Box")) add_primitive("box");
            if (ImGui::MenuItem("Sphere")) add_primitive("sphere");
            if (ImGui::MenuItem("Cylinder")) add_primitive("cylinder");
            if (ImGui::MenuItem("Cone")) add_primitive("cone");
            if (ImGui::MenuItem("Torus")) add_primitive("torus");
            if (ImGui::MenuItem("Trefoil")) add_primitive("knot");
            if (ImGui::MenuItem("Grid plane"))
                invoke("mesh.add", {{"type", "plane"}, {"name", "Grid plane"}, {"dimensions", {3, 3, .01}},
                       {"position", {orbit.target.x, orbit.target.y, orbit.target.z}}}, "Grid plane added");
            ImGui::Separator();
            if (ImGui::BeginMenu("Decals")) {
                ImGui::DragFloat3("Width / height / depth", &decal_size.x, .005f, .001f, 10000.f, "%.3f");
                if (ImGui::MenuItem("Project onto surface...")) next_file = FileAction::place_projector;
                if (ImGui::MenuItem("Place mesh decal...")) next_file = FileAction::place_mesh;
                ImGui::Separator();
                if (ImGui::MenuItem("Export decals for Unreal + GLB...")) next_file = FileAction::export_decals;
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Tube between points")) {
                ImGui::DragFloat3("End relative to pivot", &tube_end.x, .01f);
                ImGui::DragFloat("Radius", &cable_radius, .001f, .0001f, 1000.f, "%.4f");
                ImGui::DragInt("Sides", &cable_sides, 1, 3, 1024);
                if (ImGui::MenuItem("Add tube"))
                    invoke("mesh.tube", {{"position",coordinates(orbit.target)},
                        {"path",Json::array({coordinates(vec3(0)),coordinates(tube_end)})},
                        {"radius",cable_radius},{"sides",cable_sides}}, "Tube added");
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Hollow frame")) {
                ImGui::DragFloat3("Width / depth / height", &frame_size.x, .01f, .001f, 10000.f, "%.3f");
                ImGui::DragFloat("Wall thickness", &frame_wall, .001f, .001f, 5000.f, "%.3f");
                ImGui::DragFloat("Corner chamfer", &frame_chamfer, .001f, 0, 5000.f, "%.3f");
                if (ImGui::MenuItem("Add frame"))
                    invoke("mesh.frame", {{"dimensions", coordinates(frame_size)}, {"position", coordinates(orbit.target)},
                           {"thickness", frame_wall}, {"chamfer", frame_chamfer}}, "Frame added");
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Cable or rod")) {
                ImGui::DragFloat("Span", &cable_length, .01f, .001f, 10000.f);
                ImGui::DragFloat("Sag", &cable_sag, .005f, 0, 10000.f);
                ImGui::DragFloat("Radius", &cable_radius, .001f, .0001f, 1000.f, "%.4f");
                ImGui::DragInt("Segments", &cable_segments, 1, 1, 10000);
                ImGui::DragInt("Sides", &cable_sides, 1, 3, 1024);
                if (ImGui::MenuItem("Add cable"))
                    invoke("mesh.cable", {{"position", coordinates(orbit.target)}, {"length", cable_length},
                           {"radius", cable_radius}, {"sag", cable_sag}, {"segments", cable_segments},
                           {"sides", cable_sides}}, "Cable added");
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Room shell"))
                invoke("architecture.room", {{"width", 5.0}, {"length", 4.0}, {"height", 2.7},
                       {"thickness", 0.2}, {"origin", {orbit.target.x + 4.0f, orbit.target.y, 0}}}, "Room shell added");
            if (ImGui::MenuItem("Geometry graph")) invoke("graph.set", {}, "Geometry graph added");
            ImGui::EndPopup();
        }
        if (button("##frame", Icon::frame, "Frame selection (F)")) {
            orbit.frame(selected);
            save_camera(ViewportState{}, true);
        }
        if (mode == Mode::model || mode == Mode::sculpt || mode == Mode::cad || mode == Mode::paint ||
            mode == Mode::animation) {
            const auto line = ImGui::GetCursorScreenPos();
            draw.AddLine({8, line.y + 2}, {tool_rail_width - 8, line.y + 2}, p.lineStrong);
            ImGui::Dummy({1, 5});
        }
        if (mode == Mode::model) {
            constexpr Icon icons[]{Icon::cursor, Icon::vertex, Icon::edge, Icon::face};
            constexpr const char* tips[]{"Object selection", "Vertex selection", "Edge selection", "Face selection"};
            for (int i = 0; i < 4; ++i) {
                ImGui::PushID(i);
                if (button("##select", icons[i], tips[i], workspaces.selection_mode() == i))
                    workspaces.set_selection_mode(i);
                ImGui::PopID();
            }
        }
        if (mode == Mode::animation && rig_panel_active()) {
            if (button("##bone-display", Icon::edge, "Show armature bones", rig_show_bones)) rig_show_bones = !rig_show_bones;
        } else if (mode == Mode::model || mode == Mode::animation) {
            constexpr Icon transform_icons[]{Icon::move, Icon::orbit, Icon::frame};
            constexpr const char* tools[]{"Move (G)", "Rotate (R)", "Scale (S)"};
            for (int i = 0; i < 3; ++i) {
                const auto tool = static_cast<GizmoTool>(i);
                ImGui::PushID(i);
                if (button("##transform-handle", transform_icons[i], tools[i], gizmo_tool == tool))
                    gizmo_tool = gizmo_tool == tool ? GizmoTool::none : tool;
                ImGui::PopID();
            }
        }
        if (mode == Mode::sculpt) {
            constexpr Icon icons[]{Icon::inflate, Icon::clay, Icon::flatten, Icon::smooth, Icon::mask, Icon::pinch, Icon::crease};
            for (int i = 0; i < IM_ARRAYSIZE(icons); ++i) {
                ImGui::PushID(i);
                if (button("##brush", icons[i], sculpt_names[i], brush == i)) brush = i;
                ImGui::PopID();
            }
        }
        if (mode == Mode::paint) {
            const bool normal = paint_brush.channel == PaintChannel::normal;
            constexpr Icon icons[]{Icon::brush, Icon::eraser, Icon::inflate, Icon::crease, Icon::pinch};
            constexpr const char* names[]{"Paint", "Erase", "Raise normals", "Indent normals", "Tilt normals"};
            for (int i = 0; i < (normal ? 5 : 2); ++i) {
                ImGui::PushID(i);
                if (button("##paint-tool", i == 0 && normal ? Icon::flatten : icons[i],
                           i == 0 && normal ? "Flatten normals" : names[i], paint_tool == i)) {
                    paint_tool = i;
                    if (i != 0) paint_contact = false;
                }
                ImGui::PopID();
            }
        }
        if (mode == Mode::cad && button("##sketch", Icon::sketch, "Open sketch editor")) {
            show_inspector = true;
            inspector_tab = 0;
            open_sketch = true;
        }
        ImGui::PopStyleVar();
        ImGui::End();
    }
