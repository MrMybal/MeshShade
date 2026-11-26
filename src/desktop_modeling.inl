// SPDX-License-Identifier: GPL-3.0-or-later

    void model_panel(bool modifiers) {
        const char* panel = modifiers ? "modifiers" : "tools";
        if (orbit.model_panel != panel && invoke("view.set", {{"model_panel", panel}})) orbit.model_panel = panel;
        if (modifiers) workspaces.set_selection_mode(0);
        inspector_tab = 0;
    }

    const Scene& displayed_modeling(const Scene& scene) {
        const bool editing_surface = mode == Mode::sculpt || mode == Mode::paint;
        const bool editing_components = mode == Mode::model && workspaces.selection_mode() != 0;
        const auto selected = editing_components ? scene.selected : 0;
        if ((!editing_surface && !selected) || !std::ranges::any_of(scene.objects, [&](const Object& object) {
                return object.modifier_mesh && (editing_surface || object.id == selected);
            })) {
            modeling_preview.reset();
            return scene;
        }
        if (!modeling_preview || modeling_revision != scene.revision || modeling_view != mode || modeling_target != selected) {
            modeling_preview = scene;
            modeling_revision = scene.revision;
            modeling_view = mode;
            modeling_target = selected;
            for (auto& object : modeling_preview->objects) {
                if (!object.modifier_mesh || (!editing_surface && object.id != selected)) continue;
                object.modifier_mesh.reset();
                object.modifier_rig.reset();
                update_pose_mesh(object);
            }
            modeling_preview->display_revision = (1ULL << 62) ^ (scene.revision << 4) ^ static_cast<unsigned>(mode);
        }
        return *modeling_preview;
    }

    const char* modifier_parameter_label(std::string_view name) const {
        if (name == "count") return "Copies";
        if (name == "step") return "Local spacing";
        if (name == "radius") return "Radius (m)";
        if (name == "sweep_degrees") return "Sweep (°)";
        if (name == "rotate_copies") return "Rotate copies";
        if (name == "axis") return "Axis";
        if (name == "side") return "Keep side";
        if (name == "offset") return "Plane offset (m)";
        if (name == "merge") return "Merge seam vertices";
        if (name == "levels") return "Levels";
        if (name == "thickness") return "Thickness (m)";
        if (name == "rim") return "Close open boundaries";
        if (name == "distance") return "Distance (m)";
        if (name == "preserve_uv") return "Preserve UV seams";
        if (name == "iterations") return "Iterations";
        if (name == "strength") return "Strength";
        if (name == "keep_boundary") return "Keep boundary fixed";
        if (name == "degrees_per_metre") return "Degrees per metre";
        if (name == "factor") return "Scale change";
        if (name == "amplitude") return "Amplitude (m)";
        if (name == "frequency") return "Frequency";
        if (name == "seed") return "Seed";
        return "Octaves";
    }

    void modifier_tools(const Object& object, const Scene& scene) {
        if (object.design) {
            if (cyui::primaryButton("Bake design to mesh", {-1, 32}))
                invoke("mesh.bake", {{"id", object.id}}, "Design baked");
            return;
        }
        const auto kinds = modifier_kinds();
        const auto count = object.modifiers ? object.modifiers->size() : 0;
        if (modifier_object != object.id) {
            modifier_object = object.id;
            selected_modifier = 0;
            modifier_draft_id = 0;
        }
        const auto request = [&](const char* tool, Json args, const char* success) {
            args["id"] = object.id;
            args["expected_document_stamp"] = scene.document_stamp;
            return invoke(tool, std::move(args), success);
        };
        ImGui::BeginDisabled(count >= modifier_limit);
        if (cyui::primaryButton("+ Add modifier", {-1, 32})) ImGui::OpenPopup("##add-modifier");
        if (ImGui::BeginPopup("##add-modifier")) {
            for (const auto& kind : kinds) {
                if (ImGui::MenuItem(kind.label.data()) && request("modifier.add", {{"type", kind.type}}, "Modifier added"))
                    selected_modifier = 0;
            }
            ImGui::EndPopup();
        }
        ImGui::EndDisabled();
        if (!count) {
            label("Add a modifier to change the evaluated mesh.");
            return;
        }
        if (workspaces.selection_mode()) label("Base mesh visible in component mode");
        ImGui::Text("%zu base  /  %zu evaluated triangles", object.mesh->indices.size() / 3,
                    modified_mesh(object)->indices.size() / 3);
        const auto& stack = *object.modifiers;
        if (std::ranges::find(stack, selected_modifier, &Modifier::id) == stack.end()) selected_modifier = stack.back().id;
        ImGui::Spacing();
        for (std::size_t i = 0; i < count; ++i) {
            const auto& item = stack[i];
            const auto kind = std::ranges::find(kinds, item.type, &ModifierKind::type);
            ImGui::PushID(static_cast<int>(item.id));
            bool enabled = item.enabled;
            if (ImGui::Checkbox("##enabled", &enabled))
                request("modifier.update", {{"modifier", item.id}, {"enabled", enabled}}, enabled ? "Modifier enabled" : "Modifier bypassed");
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Enable or bypass this modifier");
            ImGui::SameLine(0, 6);
            const auto width = std::max(64.f, ImGui::GetContentRegionAvail().x - 84.f);
            if (ImGui::Selectable(kind->label.data(), selected_modifier == item.id, 0, {width, 23})) selected_modifier = item.id;
            ImGui::SameLine(0, 4);
            ImGui::BeginDisabled(i == 0);
            if (cyui::ghostButton("Up", {28, 24}))
                request("modifier.move", {{"modifier", item.id}, {"index", i - 1}}, "Modifier reordered");
            ImGui::EndDisabled();
            ImGui::SameLine(0, 4);
            ImGui::BeginDisabled(i + 1 == count);
            if (cyui::ghostButton("Down", {40, 24}))
                request("modifier.move", {{"modifier", item.id}, {"index", i + 1}}, "Modifier reordered");
            ImGui::EndDisabled();
            ImGui::PopID();
        }

        const auto& item = *std::ranges::find(stack, selected_modifier, &Modifier::id);
        const auto& kind = *std::ranges::find(kinds, item.type, &ModifierKind::type);
        if (modifier_draft_id != item.id || modifier_draft_source.lock() != object.modifiers) {
            modifier_draft_id = item.id;
            modifier_draft_source = object.modifiers;
            modifier_draft = item.parameters;
        }
        ImGui::Separator();
        section_title(kind.label.data());
        for (const auto& [name, options] : kind.schema.at("properties").items()) {
            ImGui::PushID(name.c_str());
            auto& value = modifier_draft.at(name);
            const auto title = modifier_parameter_label(name);
            if (options.contains("enum")) {
                property_label(title);
                if (ImGui::BeginCombo("##value", value.get_ref<const std::string&>().c_str())) {
                    for (const auto& choice : options.at("enum"))
                        if (ImGui::Selectable(choice.get_ref<const std::string&>().c_str(), value == choice)) value = choice;
                    ImGui::EndCombo();
                }
            } else if (value.is_boolean()) {
                bool editing = value.get<bool>();
                if (ImGui::Checkbox(title, &editing)) value = editing;
            } else if (value.is_array()) {
                vec3 step{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
                const auto before = step;
                xyz_property(title, step, -10000, 10000, [](vec3) {});
                if (step != before) value = coordinates(step);
            } else if (options.at("type") == "integer") {
                property_label(title);
                auto editing = value.get<int>();
                if (ImGui::DragInt("##value", &editing, .25f, options.at("minimum").get<int>(),
                    options.at("maximum").get<int>(), "%d", ImGuiSliderFlags_AlwaysClamp)) value = editing;
            } else {
                property_label(title);
                auto editing = value.get<float>();
                if (ImGui::DragFloat("##value", &editing, name == "distance" ? .0001f : .01f,
                    options.at("minimum").get<float>(), options.at("maximum").get<float>(), "%.4f",
                    ImGuiSliderFlags_AlwaysClamp)) value = editing;
            }
            ImGui::PopID();
        }
        if (!modifier_draft.empty()) {
            ImGui::BeginDisabled(modifier_draft == item.parameters);
            if (cyui::primaryButton("Apply settings", {-1, 30}))
                request("modifier.update", {{"modifier", item.id}, {"parameters", modifier_draft}}, "Modifier updated");
            ImGui::EndDisabled();
        }
        if (cyui::ghostButton("Remove selected"))
            request("modifier.remove", {{"modifier", item.id}}, "Modifier removed");
        ImGui::SameLine();
        if (cyui::ghostButton("Bake stack"))
            request("modifier.bake", Json::object(), "Modifier stack baked");
    }
