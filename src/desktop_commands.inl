// SPDX-License-Identifier: GPL-3.0-or-later

    void command_palette(const Object* object) {
        if (std::exchange(open_command_palette, false)) {
            command_search.fill(0);
            command_selection = 0;
            ImGui::OpenPopup("##command-palette");
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {.5f, .5f});
        ImGui::SetNextWindowSize({480, 375}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("##command-palette", nullptr, ImGuiWindowFlags_NoTitleBar |
                                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar)) return;
        struct Command {
            std::string_view name, group;
            std::function<void()> execute;
        };
        std::vector<Command> commands;
        const auto add = [&](std::string_view name, std::string_view group, auto execute) {
            commands.push_back({name, group, std::move(execute)});
        };
        if (!file_job.valid()) {
            add("New project", "File", [&] { request_project(ProjectAction::fresh); });
            add("Open project", "File", [&] { request_project(ProjectAction::open); });
            if (!welcome) {
                add("Save project", "File", [&] { save_project(false); });
                add("Save project as", "File", [&] { save_project(true); });
                add("Import 3D model", "File", [&] { next_file = FileAction::import_mesh; });
                add("Export 3D model", "File", [&] { next_file = FileAction::export_mesh; });
                add("Render image", "Render", [&] { next_file = FileAction::render_png; });
                if (object && inspector.active(*object).textures) add("Export PBR textures", "Paint", [&] {
                    material_target = object->id;
                    next_file = FileAction::paint_export;
                });
            }
        }
        if (!welcome) {
            constexpr const char* names[]{"Model", "Sculpt", "CAD", "Architecture", "Nodes", "Paint", "Physics", "Animation", "Retopology"};
            for (std::size_t i = 0; i < workspace_ids.size(); ++i)
                add(names[i], "Workspace", [this, i] { switch_workspace(i); });
            if (object) {
                add("Mesh modeling tools", "Model", [&] {
                    switch_workspace(static_cast<std::size_t>(Mode::model));
                    show_inspector = true;
                });
                add("Digital sculpting brushes", "Sculpt", [&] {
                    switch_workspace(static_cast<std::size_t>(Mode::sculpt));
                    show_inspector = true;
                });
                add("Frame selected object", "View", [&] {
                    orbit.frame(object);
                    save_camera(ViewportState{}, true);
                });
                add("Open UV canvas", "Paint", [&] {
                    switch_workspace(static_cast<std::size_t>(Mode::paint));
                    if (invoke("view.set", {{"paint_layout", "uv"}})) orbit.paint_layout = "uv";
                });
                add("Split 3D and UV views", "Paint", [&] {
                    switch_workspace(static_cast<std::size_t>(Mode::paint));
                    if (invoke("view.set", {{"paint_layout", "split"}})) orbit.paint_layout = "split";
                });
                if (!file_job.valid()) add("Add paint layer", "Paint", [&] {
                    switch_workspace(static_cast<std::size_t>(Mode::paint));
                    if (invoke("paint.layer_add", {{"id", object->id}}, "Paint layer added")) {
                        selected_paint_object = object->id;
                        selected_paint_layer = 0;
                    }
                });
            }
        }

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        const bool enter = ImGui::InputTextWithHint("##command-search", "Search commands and workspaces",
            command_search.data(), command_search.size(), ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemEdited()) command_selection = 0;
        std::vector<const Command*> matches;
        const std::string_view query(command_search.data());
        const auto equal = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
        const auto match = [&](std::string_view field) {
            return query.empty() || std::search(field.begin(), field.end(), query.begin(), query.end(), equal) != field.end();
        };
        for (const auto& command : commands)
            if (match(command.name) || match(command.group)) matches.push_back(&command);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) ++command_selection;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) --command_selection;
        command_selection = std::clamp(command_selection, 0, std::max(0, static_cast<int>(matches.size()) - 1));

        const auto& p = cyui::palette();
        const Command* chosen = enter && !matches.empty() ? matches[command_selection] : nullptr;
        ImGui::Separator();
        ImGui::BeginChild("##command-results", {0, -4});
        ImGui::PushStyleColor(ImGuiCol_Header, cyui::vec(p.selection));
        for (int i = 0; i < static_cast<int>(matches.size()); ++i) {
            const auto* command = matches[i];
            ImGui::PushID(i);
            const auto start = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##command", command_selection == i, ImGuiSelectableFlags_NoAutoClosePopups, {0, 29}))
                chosen = command;
            const auto end = ImGui::GetItemRectMax();
            auto& draw = *ImGui::GetWindowDrawList();
            draw.AddText({start.x + 8, start.y + 4}, p.text, command->name.data());
            const auto category_width = ImGui::CalcTextSize(command->group.data()).x;
            draw.AddText({end.x - category_width - 10, start.y + 4}, p.textFaint, command->group.data());
            if (command_selection == i && (ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow)))
                ImGui::SetScrollHereY(.5f);
            ImGui::PopID();
        }
        if (matches.empty()) label("No matching command.");
        ImGui::PopStyleColor();
        ImGui::EndChild();
        if (chosen) {
            chosen->execute();
            ImGui::CloseCurrentPopup();
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
