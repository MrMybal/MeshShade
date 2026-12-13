// SPDX-License-Identifier: GPL-3.0-or-later

    const PaintLayer* active_paint_layer(const Object& object) const {
        if (!inspector.active(object).paint) return nullptr;
        if (selected_paint_object == object.id && selected_paint_layer)
            if (const auto* layer = inspector.active(object).paint->find(selected_paint_layer)) return layer;
        return inspector.active(object).paint->find(0);
    }

    Json paint_target_args(const Object& object) const {
        Json args{{"id", object.id}};
        if (const auto* layer = active_paint_layer(object)) args["layer_id"] = layer->id;
        return args;
    }

    void paint_layer_stack(ImVec2 pos, ImVec2 size, const Object* object) {
        panel("##paint-layer-stack", pos, size, ImGuiWindowFlags_NoScrollbar);
        const auto& p = cyui::palette();
        if (tab_button("Layers", true, {68, 27})) inspector_tab = 1;
        ImGui::SameLine(0, 4);
        if (tab_button("Scene", false, {63, 27})) paint_layers_open = false;
        ImGui::Separator();
        if (!object) {
            label("Select an object in the 3D view.");
            ImGui::End();
            return;
        }

        const auto* stack = inspector.active(*object).paint.get();
        const auto* active = active_paint_layer(*object);
        const auto index = active ? static_cast<int>(active - stack->layers.data()) : -1;
        const auto size_count = stack ? static_cast<int>(stack->layers.size()) : 0;
        ImGui::BeginDisabled(file_job.valid());
        const auto choose_top = [&](const char* command, Json args, const char* status) {
            if (invoke(command, std::move(args), status)) {
                selected_paint_object = object->id;
                selected_paint_layer = 0;
            }
        };
        ImGui::BeginDisabled(size_count >= static_cast<int>(max_paint_layers));
        if (cyui::ghostButton("+ Paint", {75, 26}))
            choose_top("paint.layer_add", {{"id", object->id}}, "Paint layer added");
        ImGui::EndDisabled();
        ImGui::SameLine(0, 5);
        ImGui::BeginDisabled(index < 0 || index + 1 == size_count);
        if (icon_button("##layer-up", Icon::up, "Move layer up", false, {27, 26})) {
            auto args = paint_target_args(*object);
            args["index"] = index + 1;
            invoke("paint.layer_move", std::move(args));
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 2);
        ImGui::BeginDisabled(index <= 0);
        if (icon_button("##layer-down", Icon::down, "Move layer down", false, {27, 26})) {
            auto args = paint_target_args(*object);
            args["index"] = index - 1;
            invoke("paint.layer_move", std::move(args));
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 2);
        ImGui::BeginDisabled(!active || size_count >= static_cast<int>(max_paint_layers));
        if (icon_button("##layer-copy", Icon::copy, "Duplicate layer", false, {27, 26}))
            choose_top("paint.layer_duplicate", paint_target_args(*object), "Paint layer duplicated");
        ImGui::EndDisabled();
        ImGui::SameLine(0, 2);
        ImGui::BeginDisabled(!active || active->locked);
        if (icon_button("##layer-delete", Icon::trash, "Delete layer", false, {27, 26}))
            choose_top("paint.layer_remove", paint_target_args(*object), "Paint layer removed");
        ImGui::EndDisabled();
        ImGui::EndDisabled();

        ImGui::BeginChild("##paint-layer-rows", {0, 0});
        ImGui::PushStyleColor(ImGuiCol_Header, cyui::vec(p.selection));
        if (stack) for (auto layer = stack->layers.rbegin(); layer != stack->layers.rend(); ++layer) {
            ImGui::PushID(std::to_string(layer->id).c_str());
            ImGui::BeginDisabled(file_job.valid());
            if (icon_button("##visibility", layer->visible ? Icon::eye : Icon::eye_off,
                            layer->visible ? "Hide layer" : "Show layer", false, {28, 30}))
                invoke("paint.layer_set", {{"id", object->id}, {"layer_id", layer->id}, {"visible", !layer->visible}});
            ImGui::EndDisabled();
            ImGui::SameLine(0, 3);
            const auto start = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##layer-row", active == &*layer, ImGuiSelectableFlags_AllowDoubleClick, {0, 32})) {
                selected_paint_object = object->id;
                selected_paint_layer = layer->id;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) inspector_tab = 1;
            }
            const auto end = ImGui::GetItemRectMax();
            auto& draw = *ImGui::GetWindowDrawList();
            const auto short_channels = [&] {
                constexpr const char* codes[]{"C", "N", "R", "M", "E", "Mask"};
                std::string out;
                if (layer->pixels) for (std::size_t i = 0; i < std::size(codes); ++i) if (layer->pixels->planes[i]) {
                    if (!out.empty()) out += ' ';
                    out += codes[i];
                }
                return out;
            }();
            if (layer->locked)
                draw_icon(draw, Icon::lock, {end.x - 13, start.y + 14}, p.textFaint, 14);
            draw.PushClipRect(start, {end.x - 23, end.y}, true);
            const ImVec2 chip{start.x + 12, start.y + 13};
            draw.AddRectFilled({chip.x - 8, chip.y - 8}, {chip.x + 8, chip.y + 8}, p.bg5, 3);
            draw_icon(draw, layer->pixels && layer->pixels->has(PaintChannel::mask) ? Icon::mask : Icon::brush,
                      chip, layer->visible ? p.accentHover : p.textFaint, 13);
            draw.AddText(cyui::uiFont(), 16, {start.x + 25, start.y + (short_channels.empty() ? 6.f : 0.f)},
                         layer->visible ? p.text : p.textFaint, layer->name.c_str());
            if (!short_channels.empty())
                draw.AddText(cyui::uiFont(), 12, {start.x + 26, start.y + 16}, p.textFaint, short_channels.c_str());
            draw.PopClipRect();
            if (ImGui::BeginPopupContextItem("layer-actions")) {
                if (ImGui::MenuItem("Properties")) {
                    selected_paint_object = object->id;
                    selected_paint_layer = layer->id;
                    inspector_tab = 1;
                }
                if (ImGui::MenuItem(layer->locked ? "Unlock" : "Lock", nullptr, false, !file_job.valid()))
                    invoke("paint.layer_set", {{"id", object->id}, {"layer_id", layer->id}, {"locked", !layer->locked}});
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        if (size_count == 0) label("A layer is added when you paint.");
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::End();
    }

    void paint_layer_properties(const Object& object) {
        const auto* layer = active_paint_layer(object);
        if (!layer) {
            if (cyui::primaryButton("+ Paint layer", {-1, 30}))
                invoke("paint.layer_add", {{"id", object.id}}, "Paint layer added");
            return;
        }
        section_title("Layer properties");
        ImGui::PushID(std::to_string(layer->id).c_str());
        const auto property = [&](Json update) {
            update["id"] = object.id;
            update["layer_id"] = layer->id;
            return invoke("paint.layer_set", std::move(update));
        };
        if (paint_rename_layer != layer->id || paint_rename_object != object.id || loaded_paint_name != layer->name) {
            paint_rename_layer = layer->id;
            paint_rename_object = object.id;
            loaded_paint_name = layer->name;
            paint_layer_name.fill(0);
            std::copy_n(layer->name.data(), std::min(layer->name.size(), paint_layer_name.size() - 1), paint_layer_name.data());
        }
        ImGui::BeginDisabled(file_job.valid());
        property_label("Name");
        if (ImGui::InputText("##layer-name", paint_layer_name.data(), paint_layer_name.size(), ImGuiInputTextFlags_EnterReturnsTrue) ||
            ImGui::IsItemDeactivatedAfterEdit())
            if (paint_layer_name[0] && layer->name != paint_layer_name.data()) property({{"name", paint_layer_name.data()}});

        bool visible = layer->visible, locked = layer->locked;
        if (ImGui::Checkbox("Visible", &visible)) property({{"visible", visible}});
        ImGui::SameLine(0, 13);
        if (ImGui::Checkbox("Lock pixels", &locked)) property({{"locked", locked}});

        property_label("Opacity");
        if (ImGui::GetActiveID() != ImGui::GetID("##layer-opacity")) paint_layer_opacity = layer->opacity;
        ImGui::SliderFloat("##layer-opacity", &paint_layer_opacity, 0, 1, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit()) property({{"opacity", paint_layer_opacity}});

        property_label("Blend mode");
        constexpr const char* modes[]{"Normal", "Multiply", "Screen", "Overlay"};
        int blend = static_cast<int>(layer->blend);
        if (ImGui::Combo("##layer-blend", &blend, modes, IM_ARRAYSIZE(modes)))
            property({{"blend", paint_blends[blend]}});
        ImGui::Separator();
        section_title("Mask");
        const bool has_mask = layer->pixels && layer->pixels->has(PaintChannel::mask);
        ImGui::BeginDisabled(layer->locked);
        if (cyui::primaryButton(has_mask ? "Paint mask" : "Add paint mask", {-1, 30})) {
            if (!has_mask) {
                auto args = paint_target_args(object);
                args["channel"] = "mask";
                args["value"] = {1, 1, 1};
                start_task("paint.fill", std::move(args), "Add layer mask");
            }
            paint_brush.channel = PaintChannel::mask;
            uv_channel = static_cast<int>(PaintChannel::mask);
            paint_strength = 0;
            paint_tool = 0;
            paint_contact = false;
            inspector_tab = 0;
        }
        ImGui::BeginDisabled(!has_mask);
        if (cyui::ghostButton("Remove mask", {-1, 27})) {
            auto args = paint_target_args(object);
            args["channel"] = "mask";
            invoke("paint.clear", std::move(args), "Paint mask removed");
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::PopID();
    }
