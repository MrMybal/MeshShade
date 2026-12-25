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
        const auto* zone = displayed_zone(scene);
        const auto shown = zone ? zone->name : std::string{};
        if (!zone && ((!editing_surface && !selected) || !std::ranges::any_of(scene.objects, [&](const Object& object) {
                return object.modifier_mesh && (editing_surface || object.id == selected);
            }))) {
            modeling_preview.reset();
            return scene;
        }
        if (!modeling_preview || modeling_revision != scene.revision || modeling_view != mode || modeling_target != selected ||
            modeling_zone != shown) {
            modeling_preview = scene;
            modeling_revision = scene.revision;
            modeling_view = mode;
            modeling_target = selected;
            modeling_zone = shown;
            for (auto& object : modeling_preview->objects) {
                if (!object.modifier_mesh || (!editing_surface && object.id != selected)) continue;
                object.modifier_mesh.reset();
                object.modifier_rig.reset();
                update_pose_mesh(object);
            }
            if (zone) paint_zone(*std::ranges::find(modeling_preview->objects, zone_object, &Object::id), shown);
            modeling_preview->display_revision = (1ULL << 62) ^ (scene.revision << 4) ^ static_cast<unsigned>(mode) ^
                (std::hash<std::string>{}(shown) << 5 & ~(3ULL << 62));
        }
        return *modeling_preview;
    }

    const char* modifier_parameter_label(std::string_view name) const {
        if (name == "count") return "Copies";
        if (name == "step") return "Local spacing";
        if (name == "radius") return "Radius (m)";
        if (name == "segments") return "Segments";
        if (name == "angle") return "Minimum angle (degrees)";
        if (name == "clamp") return "Limit radius";
        if (name == "smooth") return "Smooth bevel";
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

    void topology_tools(const Object& object, const Scene& scene) {
        if (!ImGui::CollapsingHeader("Topology and UVs")) return;
        label("Base mesh / exact position weld");
        ImGui::Checkbox("Intersections and contacts", &audit_intersections);
        ImGui::Checkbox("UV overlaps", &audit_uv);
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::ghostButton("Analyze mesh", {-1, 28})) {
            start_task("mesh.analyze_topology", {{"id",object.id},{"intersections",audit_intersections},
                       {"uv_overlaps",audit_uv},{"limit",64}}, "Topology analysis");
        }
        if (job_result.is_object() && (job_tool == "mesh.analyze_topology" || job_tool == "mesh.repair_orientation") &&
            job_result.value("id",std::uint64_t{}) == object.id &&
            job_result.value("document_stamp",std::uint64_t{}) == scene.document_stamp) {
            if (job_tool == "mesh.analyze_topology") {
                const auto& welded = job_result.at("welded");
                const auto metric = [&](const char* title,const char* key) {
                    if (welded.contains(key) && !welded.at(key).is_null())
                        ImGui::Text("%s  %s", title, welded.at(key).dump().c_str());
                };
                ImGui::Text("Raw boundaries  %s", job_result.at("raw").at("boundary_edges").dump().c_str());
                metric("Welded boundaries","boundary_edges");
                metric("Components","components");
                metric("Non-manifold edges","non_manifold_edges");
                metric("Split fans","singular_vertices");
                metric("Winding conflicts","winding_conflicts");
                metric("Zero-area triangles","degenerate_triangles");
                metric("Self-intersections","self_intersections");
                metric("UV islands","uv_islands");
                metric("Collapsed UV triangles","zero_uv_triangles");
                metric("Overlapping UV pairs","uv_overlap_pairs");
                if (welded.at("winding_conflicts") != 0 && cyui::ghostButton("Preview winding fix", {-1, 28}))
                    start_task("mesh.repair_orientation", {{"id",object.id}}, "Winding preview");
            } else if (!job_result.at("applied").get<bool>()) {
                ImGui::Text("Polygons to reverse  %s",job_result.at("count").dump().c_str());
                label("Custom normals are preserved.");
                if (job_result.at("count") != 0 && cyui::ghostButton("Reverse these polygons", {-1, 28}))
                    start_task("mesh.repair_orientation", {{"id",object.id},{"apply",true},
                               {"expected_document_stamp",scene.document_stamp}}, "Winding repair");
            }
            if (!job_result.is_null() && cyui::ghostButton("Copy report as JSON", {-1, 28}))
                ImGui::SetClipboardText(job_result.dump(2).c_str());
        }
        ImGui::EndDisabled();
        ImGui::Separator();
    }

    void production_tools(const Object& object, const Scene& scene) {
        if (!ImGui::CollapsingHeader("Instances, LODs and volume")) return;
        ImGui::BeginDisabled(file_job.valid());
        if (object.instance_of) {
            ImGui::Text("Linked to #%llu", static_cast<unsigned long long>(object.instance_of));
            if (cyui::ghostButton("Detach geometry", {-1, 28}))
                invoke("object.detach", {{"id",object.id}}, "Independent geometry");
        }
        if (cyui::ghostButton("Create linked instance", {-1, 28}))
            invoke("object.duplicate", {{"id",object.id},{"linked",true}}, "Linked instance created");
        if (!scene.connections.empty() && cyui::ghostButton("Check connections", {-1, 28}))
            start_task("scene.check_connections", Json::object(), "Check connections");
        if (job_tool == "scene.check_connections" && job_result.is_object())
            ImGui::Text("Last check: %zu issues", job_result.at("issues").size());
        ImGui::Separator();
        ImGui::SliderFloat("Crease (deg)", &lod_angle, 0.f, 180.f, "%.0f");
        ImGui::DragFloat("First LOD (m)", &lod_start, .25f, .01f, 100000.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (cyui::ghostButton("Generate LODs (80, 55, 30%)", {-1, 28}))
            start_task("mesh.generate_lods", {{"ids",Json::array({object.id})},{"ratios",{.8,.55,.3}},
                       {"sharp_angle",lod_angle},{"distances",{lod_start,2*lod_start,4*lod_start}}}, "Generate LODs");
        if (job_tool == "mesh.generate_lods" && job_result.is_object()) {
            ImGui::Text("Last batch: %zu hidden, %zu skipped", job_result.at("levels").size(),job_result.at("skipped").size());
            for (const auto& entry:job_result.at("levels"))
                ImGui::Text("LOD %d    %s triangles",entry.at("level").get<int>(),entry.at("triangles").dump().c_str());
        }
        ImGui::Separator();
        const auto source=std::ranges::find(scene.objects,detail_source,&Object::id);
        const auto title=source==scene.objects.end() || source->id==object.id?"Select source":source->name.c_str();
        if (ImGui::BeginCombo("Detail mesh",title)) {
            for (const auto& item:scene.objects) if (item.id!=object.id && !item.decal) {
                ImGui::PushID(static_cast<int>(item.id));
                if (ImGui::Selectable(item.name.c_str(),detail_source==item.id)) detail_source=item.id;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if (detail_source && detail_source!=object.id && !object.instance_of) {
            Json transfer{{"source",detail_source},{"target",object.id},{"expected_document_stamp",scene.document_stamp}};
            if (cyui::ghostButton("Check vertex transfer",{-1,28}))
                start_task("mesh.transfer_attributes",transfer,"Transfer preview");
            if (job_tool=="mesh.transfer_attributes" && job_result.is_object() && !job_result.at("applied").get<bool>() &&
                job_result.at("source")==detail_source && job_result.at("target")==object.id &&
                job_result.at("document_stamp")==scene.document_stamp) {
                ImGui::Text("Max gap %.4f m",job_result.at("max_distance_m").get<double>());
                ImGui::Text("Opposed normals %s",job_result.at("opposing_normals").dump().c_str());
                if (cyui::ghostButton("Transfer RGBA, mask and UV1",{-1,28})) {
                    transfer["apply"]=true;
                    start_task("mesh.transfer_attributes",transfer,"Vertex transfer");
                }
            }
        }
        ImGui::Combo("Volume", &volume_mode, "Solid\0Extend base\0Envelope\0");
        ImGui::SliderInt("Resolution", &volume_resolution, 12, 256);
        ImGui::SliderInt("Smoothing", &volume_smooth, 0, 20);
        if (volume_mode==1) ImGui::SliderFloat("Fill", &volume_strength, 0, 1);
        Json params{{"id",object.id},{"mode",std::array{"solid","base","envelope"}[volume_mode]},
                    {"resolution",volume_resolution},{"strength",volume_strength},{"smooth",volume_smooth},
                    {"expected_document_stamp",scene.document_stamp}};
        if (cyui::ghostButton("Preview volume metrics", {-1, 28}))
            start_task("mesh.reconstruct_volume", params, "Volume preview");
        if (job_tool=="mesh.reconstruct_volume" && job_result.is_object() && !job_result.at("applied").get<bool>()
            && job_result.at("parameters")==params) {
            const auto& topo=job_result.at("topology");
            ImGui::Text("Triangles  %s",topo.at("triangles").dump().c_str());
            ImGui::Text("Components  %s",topo.at("components").dump().c_str());
            ImGui::Text("Intersections  %s",topo.at("self_intersections").dump().c_str());
            ImGui::Text("Odd columns  %s",job_result.at("odd_columns").dump().c_str());
            if (topo.at("signed_volume_m3").is_number())
                ImGui::Text("Volume  %.4f m3",topo.at("signed_volume_m3").get<double>());
            ImGui::TextWrapped("Hides the source. Reproject UVs and masks on the new surface.");
            if (cyui::ghostButton("Create volume copy", {-1, 28})) {
                params["apply"]=true;
                start_task("mesh.reconstruct_volume", std::move(params), "Volume reconstruction");
            }
        }
        ImGui::EndDisabled();
        ImGui::Separator();
    }

    void modifier_tools(const Object& object, const Scene& scene) {
        if (object.design) {
            if (cyui::primaryButton("Bake design to mesh", {-1, 32}))
                invoke("mesh.bake", {{"id", object.id}}, "Design baked");
            return;
        }
        production_tools(object, scene);
        topology_tools(object, scene);
        if (object.instance_of) return;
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
