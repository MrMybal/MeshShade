// SPDX-License-Identifier: GPL-3.0-or-later

    Json paint_parameters(std::uint64_t id) const {
        constexpr const char* tools[]{"deposit", "erase", "raised", "recessed", "deposit"};
        const auto channel = static_cast<std::size_t>(paint_brush.channel);
        auto value = paint_color;
        if (paint_brush.channel == PaintChannel::normal)
            value = paint_tool == 0 ? vec3(.5f, .5f, 1) : vec3(paint_strength);
        else if (paint_brush.channel == PaintChannel::roughness || paint_brush.channel == PaintChannel::metallic ||
                 paint_brush.channel == PaintChannel::mask)
            value = vec3(paint_strength);
        if (paint_brush.channel == PaintChannel::normal && paint_tool == 4) {
            const float angle = glm::radians(paint_angle), tilt = paint_strength * 1.5f;
            value = vec3(std::cos(angle) * std::sin(tilt), std::sin(angle) * std::sin(tilt), std::cos(tilt)) * .5f + .5f;
        }
        return {{"id", id}, {"channel", paint_names[channel]}, {"radius", paint_brush.radius},
                {"opacity", paint_brush.opacity}, {"hardness", paint_brush.hardness},
                {"value", coordinates(value)}, {"brush", tools[paint_tool]}};
    }

    Json brush_material_channels() const {
        return {{"base_color", coordinates(paint_color)}, {"roughness", coordinates(vec3(paint_roughness))},
                {"metallic", coordinates(vec3(paint_metallic))}};
    }

    void paint_tools(const Object* object, const Scene& scene) {
        if (!object) {
            label("Select a canvas in the viewport or add a grid plane.");
            return;
        }
        section_title("Surface brush");
        constexpr const char* channels[]{"Base color", "Tangent normals", "Roughness", "Metallic", "Emission", "Layer mask"};
        int channel = static_cast<int>(paint_brush.channel);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##paint-channel", &channel, channels, IM_ARRAYSIZE(channels))) {
            paint_brush.channel = static_cast<PaintChannel>(channel);
            uv_channel = channel;
            if (channel != 0) paint_material_brush = false;
            paint_tool = channel == static_cast<int>(PaintChannel::normal) ? 2 : 0;
            if (paint_tool != 0) paint_contact = false;
        }
        const bool normals = paint_brush.channel == PaintChannel::normal;
        constexpr const char* basic[]{"Paint", "Erase"};
        constexpr const char* normal[]{"Flatten", "Erase", "Raise", "Indent", "Tilt"};
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##paint-brush", &paint_tool, normals ? normal : basic, normals ? 5 : 2) && paint_tool != 0)
            paint_contact = false;
        property_label("Radius (m)");
        ImGui::DragFloat("##paint-radius", &paint_brush.radius, .004f, .005f, 10.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        property_label("Opacity");
        ImGui::SliderFloat("##paint-opacity", &paint_brush.opacity, .01f, 1, "%.2f");
        property_label("Hardness");
        ImGui::SliderFloat("##paint-hardness", &paint_brush.hardness, 0, 1, "%.2f");
        if (paint_tool != 1 && (normals ? paint_tool > 1 :
                paint_brush.channel == PaintChannel::roughness || paint_brush.channel == PaintChannel::metallic ||
                paint_brush.channel == PaintChannel::mask)) {
            property_label(paint_tool == 4 ? "Tilt" : normals ? "Depth" : "Value");
            ImGui::SliderFloat("##paint-strength", &paint_strength, 0, 1, "%.2f");
            if (paint_tool == 4) {
                property_label("Angle (°)");
                ImGui::SliderFloat("##paint-angle", &paint_angle, -180, 180, "%.0f");
            }
        } else if (paint_brush.channel == PaintChannel::color || paint_brush.channel == PaintChannel::emissive) {
            property_label("Color");
            ImGui::ColorEdit3("##paint-color", glm::value_ptr(paint_color), ImGuiColorEditFlags_NoInputs);
        }
        if (paint_brush.channel == PaintChannel::color && paint_tool == 0) {
            ImGui::Checkbox("Paint material channels", &paint_material_brush);
            if (paint_material_brush) {
                property_label("Roughness");
                ImGui::SliderFloat("##brush-roughness", &paint_roughness, 0, 1, "%.2f");
                property_label("Metallic");
                ImGui::SliderFloat("##brush-metallic", &paint_metallic, 0, 1, "%.2f");
            }
        }
        const auto* active = active_paint_layer(*object);
        const bool locked = active && active->locked;
        if (ImGui::TreeNode("Brush symmetry")) {
            ImGui::CheckboxFlags("X", &paint_symmetry, 1u);
            ImGui::SameLine();
            ImGui::CheckboxFlags("Y", &paint_symmetry, 2u);
            ImGui::SameLine();
            ImGui::CheckboxFlags("Z", &paint_symmetry, 4u);
            ImGui::TreePop();
        }
        ImGui::BeginDisabled(locked || file_job.valid() || (paint_tool != 0 && paint_tool != 4));
        if (cyui::ghostButton("Fill UV islands", {-1, 29})) {
            const auto brush_args = paint_parameters(object->id);
            auto args = paint_target_args(*object);
            args["channel"] = brush_args.at("channel");
            args["value"] = brush_args.at("value");
            args["opacity"] = paint_brush.opacity;
            if (paint_material_brush && paint_tool == 0 && paint_brush.channel == PaintChannel::color)
                args["channels"] = brush_material_channels();
            start_task("paint.fill", std::move(args), "Fill UV islands");
        }
        ImGui::EndDisabled();
        const auto current = paint_names[static_cast<std::size_t>(paint_brush.channel)];
        const bool has_layer = active && active->pixels && active->pixels->has(paint_brush.channel);
        ImGui::Spacing();
        ImGui::Separator();
        section_title("Wet paint");
        ImGui::BeginDisabled(paint_tool != 0);
        ImGui::Checkbox("Contact deposition", &paint_contact);
        ImGui::EndDisabled();
        if (paint_contact) {
            property_label("Contact reach (m)");
            ImGui::DragFloat("##paint-reach", &paint_reach, .005f, .005f, 5.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        }
        property_label("Diffusion");
        ImGui::SliderFloat("##paint-flow", &paint_flow, 0, 1, "%.2f");
        property_label("Drying");
        ImGui::SliderFloat("##paint-drying", &paint_drying, 0, 1, "%.2f");
        property_label("Runoff");
        ImGui::SliderFloat("##paint-runoff", &paint_runoff, 0, 1, "%.2f");
        property_label("Steps");
        ImGui::SliderInt("##paint-steps", &paint_steps, 1, 120);
        ImGui::BeginDisabled(locked || file_job.valid() || !has_layer);
        if (cyui::primaryButton("Simulate spread", {-1, 29})) {
            auto args = paint_target_args(*object);
            args.update({{"channel", current}, {"steps", paint_steps}, {"flow", paint_flow},
                         {"drying", paint_drying}, {"runoff", paint_runoff}});
            start_task("paint.diffuse", std::move(args), "Wet paint simulation");
        }
        if (cyui::ghostButton("Clear channel", {-1, 29})) {
            auto args = paint_target_args(*object);
            args["channel"] = current;
            invoke("paint.clear", std::move(args), "Paint channel cleared");
        }
        ImGui::EndDisabled();
        if (scene.physics && ImGui::TreeNode("Baked emitter contact")) {
            const auto source = std::ranges::find(scene.objects, paint_emitter, &Object::id);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##contact-emitter", source == scene.objects.end() ? "Select a rigid emitter" : source->name.c_str())) {
                for (const auto& track : scene.physics->tracks) {
                    if (track.kind != "rigid" || track.id == object->id) continue;
                    const auto actor = std::ranges::find(scene.objects, track.id, &Object::id);
                    if (actor == scene.objects.end()) continue;
                    ImGui::PushID(static_cast<int>(track.id));
                    if (ImGui::Selectable(actor->name.c_str(), paint_emitter == track.id)) paint_emitter = track.id;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (!paint_contact) {
                property_label("Contact reach (m)");
                ImGui::DragFloat("##emitter-reach", &paint_reach, .005f, .005f, 5.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            }
            ImGui::BeginDisabled(locked || !paint_emitter || paint_tool != 0 || file_job.valid());
            if (cyui::primaryButton("Bake emitter contact", {-1, 29})) {
                auto args = paint_parameters(object->id);
                if (active) args["layer_id"] = active->id;
                args.erase("brush");
                args["emitter_id"] = paint_emitter;
                args["reach"] = paint_reach;
                args["steps"] = paint_steps;
                args["flow"] = paint_flow;
                args["drying"] = paint_drying;
                args["runoff"] = paint_runoff;
                start_task("paint.contact", std::move(args), "Emitter contact");
            }
            ImGui::EndDisabled();
            ImGui::TreePop();
        }
        ImGui::Separator();
        section_title("UV and exchange");
        ImGui::BeginDisabled(file_job.valid() || object->design ||
            (inspector.active(*object).paint && !inspector.active(*object).paint->empty_pixels()) || !object->sculpt_levels.empty());
        if (cyui::ghostButton("Unwrap UV islands", {-1, 29}))
            start_task("mesh.blender_edit", {{"id", object->id}, {"method", "uv"}}, "UV unwrap");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(file_job.valid() || !inspector.active(*object).textures);
        if (cyui::ghostButton("Export PBR maps", {-1, 29})) {
            material_target = object->id;
            next_file = FileAction::paint_export;
        }
        ImGui::EndDisabled();
    }

    void reset_paint_stroke() {
        paint_target = 0;
        paint_stroke_layer = 0;
        paint_capture_source = 0;
        paint_dabs.clear();
        paint_end.reset();
        paint_mesh.reset();
        paint_preview.clear();
    }

    bool paint_running() const {
        return file_job.valid() && (job_tool == "paint.stroke" || job_tool == "paint.contact");
    }

    // Other clients may edit the scene between strokes. A stroke stays valid while its surface does.
    bool same_paint_surface(const Object& object, const std::shared_ptr<const Mesh>& mesh, const ObjectPose& pose) const {
        return object.mesh == mesh && object_pose(object) == pose;
    }

    void queue_paint(const Object& object, bool contact) {
        auto args = paint_parameters(paint_target);
        if (paint_stroke_layer) args["layer_id"] = paint_stroke_layer;
        args["slot"] = inspector.id == object.id ? inspector.slot : 0;
        if (contact) {
            args.erase("brush");
            args["path"] = Json::array();
            for (const auto& dab : paint_dabs)
                args["path"].push_back(coordinates(object.position + local_to_object(object, dab.center) + vec3(0, 0, paint_reach * .25f)));
            args["reach"] = paint_reach;
            args["steps"] = paint_steps;
            args["flow"] = paint_flow;
            args["drying"] = paint_drying;
            args["runoff"] = paint_runoff;
        } else {
            args["symmetry"] = paint_symmetry;
            args["dabs"] = Json::array();
            for (const auto& dab : paint_dabs)
                args["dabs"].push_back({{"center", coordinates(dab.center)}, {"normal", coordinates(dab.normal)},
                                         {"pressure", dab.pressure}});
            if (paint_material_brush && paint_tool == 0 && paint_brush.channel == PaintChannel::color)
                args["channels"] = brush_material_channels();
        }
        paint_queue.push_back({contact ? "paint.contact" : "paint.stroke", contact ? "Contact paint" : "Paint stroke",
                               std::move(args), paint_target, paint_mesh, paint_pose});
        paint_dabs.clear();
        dispatch_paint();
    }

    void dispatch_paint(bool keep_error = false) {
        while (!paint_queue.empty() && !file_job.valid()) {
            auto next = std::move(paint_queue.front());
            paint_queue.pop_front();
            const auto scene = session.snapshot();
            const auto object = std::ranges::find(scene.objects, next.target, &Object::id);
            if (object == scene.objects.end() || !same_paint_surface(*object, next.mesh, next.pose)) {
                error = "The surface changed before the paint stroke was applied";
                keep_error = true;
                continue;
            }
            next.args["expected_content_revision"] = scene.content_revision;
            const auto failure = keep_error ? error : std::string{};
            start_task(next.tool, std::move(next.args), next.title.c_str());
            job_error = failure;
        }
    }

    bool painting_pointer(int source) {
        if (file_job.valid() && !paint_running()) {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) message = "Painting resumes when " + job_title + " completes";
            return false;
        }
        return (paint_capture_source == 0 || paint_capture_source == source) &&
            (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                (paint_target && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                 (ImGui::GetIO().MouseDelta.x || ImGui::GetIO().MouseDelta.y)));
    }

    void record_paint(const Scene& scene, const Object& object, PaintDab dab, int source, ImVec2 cursor) {
        if (paint_target && (paint_target != object.id || paint_capture_source != source)) return;
        const bool contact = paint_contact && paint_tool == 0;
        const auto limit = std::min<std::size_t>(stroke_limit, 16384u >> std::popcount(paint_symmetry));
        if (!paint_target) {
            if (scene.selected != object.id) invoke("object.select", {{"id", object.id}});
            const auto* layer = active_paint_layer(object);
            if (layer && layer->locked) { error = "Unlock the selected paint layer"; return; }
            paint_target = object.id;
            paint_stroke_layer = layer ? layer->id : 0;
            paint_mesh = object.mesh;
            paint_pose = object_pose(object);
            paint_capture_source = source;
        }
        const auto place = [&](const PaintDab& next) {
            if (paint_dabs.size() >= limit) {
                queue_paint(object, contact);
                // Contact paint follows a path, so the next part starts where this one ends.
                if (contact && paint_end) paint_dabs.push_back(*paint_end);
            }
            paint_dabs.push_back(next);
            paint_end = next;
        };
        if (!paint_end) place(dab);
        else {
            const auto previous = *paint_end;
            const float distance = glm::distance(dab.center, previous.center);
            if (distance <= paint_brush.radius * .1f) return;
            if (distance <= paint_brush.radius * 1.75f && glm::dot(dab.normal, previous.normal) > .25f) {
                const int count = std::max(1, int(std::ceil(distance / (paint_brush.radius * .33f))));
                for (int i = 1; i <= count; ++i) {
                    const float t = float(i) / float(count);
                    place({glm::mix(previous.center, dab.center, t),
                        glm::normalize(glm::mix(previous.normal, dab.normal, t)), std::lerp(previous.pressure, dab.pressure, t)});
                }
            } else place(dab);
        }
        paint_preview.push_back(cursor);
    }

    void finish_paint(const Scene& scene, int source) {
        if (paint_capture_source != source || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
        const auto object = std::ranges::find(scene.objects, paint_target, &Object::id);
        if (object == scene.objects.end() || !same_paint_surface(*object, paint_mesh, paint_pose))
            error = "The surface changed during the paint stroke";
        else if (!paint_dabs.empty()) queue_paint(*object, paint_contact && paint_tool == 0);
        reset_paint_stroke();
    }

    void paint_workbench(const ViewRect& rect, const Object* object) {
        panel("##paint-workbench", {rect.x, rect.y}, {rect.width, rect.height}, ImGuiWindowFlags_NoScrollbar);
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        draw.AddLine({rect.x, rect.y + rect.height - 1}, {rect.x + rect.width, rect.y + rect.height - 1}, p.lineStrong);
        ImGui::SetCursorPos({10, 5});
        const bool can_split = rect.width >= 645;
        std::string_view displayed = orbit.paint_layout;
        if (displayed == "split" && !can_split) displayed = "model";
        constexpr const char* tags[]{"model", "split", "uv"};
        constexpr const char* titles[]{"3D", "Split", "UV"};
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine(0, 3);
            ImGui::BeginDisabled(i == 1 && !can_split);
            if (tab_button(titles[i], displayed == tags[i], {46, 27}) && displayed != tags[i]) {
                reset_paint_stroke();
                if (invoke("view.set", {{"paint_layout", tags[i]}})) orbit.paint_layout = tags[i];
            }
            ImGui::EndDisabled();
        }
        ImGui::SameLine(0, 10);
        ImGui::SetNextItemWidth(rect.width < 610 ? 90.f : 124.f);
        ImGui::DragFloat("##bar-radius", &paint_brush.radius, .004f, .005f, 10, "Radius %.3f m", ImGuiSliderFlags_AlwaysClamp);
        if (rect.width >= 535) {
            ImGui::SameLine(0, 5);
            ImGui::SetNextItemWidth(112);
            ImGui::SliderFloat("##bar-opacity", &paint_brush.opacity, .01f, 1, "Opacity %.2f");
        }
        ImGui::SetCursorPos({rect.width - 115, 5});
        ImGui::BeginDisabled(!object || !inspector.active(*object).textures || file_job.valid());
        if (cyui::ghostButton("Export PBR", {105, 27})) {
            material_target = object->id;
            next_file = FileAction::paint_export;
        }
        ImGui::EndDisabled();
        ImGui::End();
    }

    void paint_material_shelf(const ViewRect& rect) {
        const auto materials = brush_material_presets();
        panel("##brush-materials", {rect.x, rect.y}, {rect.width, rect.height}, ImGuiWindowFlags_NoScrollbar);
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        draw.AddLine({rect.x, rect.y}, {rect.x + rect.width, rect.y}, p.lineStrong);
        ImGui::SetCursorPos({11, 6});
        section_title("Brush materials");
        const float card = std::clamp((rect.width - 26) / float(std::size(materials)), 52.f, 98.f);
        const float radius = rect.height < 90 ? 12.f : 19.f;
        ImGui::SetCursorPos({10, 27});
        for (int i = 0; i < static_cast<int>(std::size(materials)); ++i) {
            if ((i + 1) * card + 12 > rect.width) break;
            ImGui::PushID(i);
            if (i) ImGui::SameLine(0, 0);
            const auto start = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##brush-material", {card, rect.height - 34})) {
                paint_preset = i;
                paint_color = materials[i].color;
                paint_roughness = materials[i].roughness;
                paint_metallic = materials[i].metallic;
                paint_brush.channel = PaintChannel::color;
                uv_channel = 0;
                paint_tool = 0;
                paint_contact = false;
                paint_material_brush = true;
            }
            if (paint_preset == i || ImGui::IsItemHovered())
                draw.AddRectFilled({start.x + 2, start.y + 1}, {start.x + card - 2, start.y + rect.height - 35},
                                   paint_preset == i ? p.selection : p.bg3, 5);
            const ImVec2 center{start.x + card * .5f, start.y + radius + 3};
            const auto sphere_ink = [&](float shade) {
                const auto tint = glm::clamp(materials[i].color * shade, vec3(0), vec3(1));
                return ImGui::ColorConvertFloat4ToU32({tint.x, tint.y, tint.z, 1});
            };
            for (int ring = 15; ring > 0; --ring) {
                const float t = float(ring) / 15;
                draw.AddCircleFilled({center.x - (1 - t) * radius * .28f, center.y - (1 - t) * radius * .27f},
                                      t * radius, sphere_ink(1.14f - .81f * t * t), 32);
            }
            draw.AddCircleFilled({center.x - radius * .31f, center.y - radius * .39f}, radius * .14f,
                                 cyui::alpha(0xffffffff, (1 - materials[i].roughness) * .52f), 16);
            const float font = 14;
            const auto* name = materials[i].name.data();
            const auto name_size = cyui::uiFont()->CalcTextSizeA(font, std::numeric_limits<float>::max(), 0, name);
            draw.PushClipRect(start, {start.x + card, start.y + rect.height - 27}, true);
            draw.AddText(cyui::uiFont(), font, {center.x - name_size.x * .5f, center.y + radius + 4},
                         p.textDim, name);
            draw.PopClipRect();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                ImGui::SetTooltip("%s\nRoughness %.2f • Metal %.2f", name, materials[i].roughness, materials[i].metallic);
            ImGui::PopID();
        }
        ImGui::End();
    }

    void paint_input(const ViewRect& rect, const ViewCamera& view, const Scene& scene, bool over, float pressure) {
        paint_hover_uv.reset();
        if (mode != Mode::paint) return;
        auto& draw = *ImGui::GetWindowDrawList();
        const auto& io = ImGui::GetIO();
        const auto ink = paint_tool == 1 ? cyui::palette().text : cyui::palette().accentHover;
        const float radius = std::clamp(paint_brush.radius / orbit.distance * rect.height * 1.49f, 5.f, 240.f);
        if (paint_hover_surface && scene.selected && uv_mesh && !over) {
            const auto object = std::ranges::find(scene.objects, scene.selected, &Object::id);
            if (object != scene.objects.end() && object->mesh == uv_mesh)
                if (const auto screen = view_point(rect, view, local_to_object(*object, paint_hover_surface->dab.center) + object->position))
                    draw.AddCircle(*screen, radius, ink, 48, 1.35f);
        }
        if (over && !orbiting && !panning) {
            draw.AddCircle(io.MousePos, radius, ink, 48, 1.3f);
            draw.AddCircleFilled(io.MousePos, 1.7f, ink, 12);
            const bool apply = painting_pointer(1);
            if (apply || orbit.paint_layout == "split") {
                const auto hit = pick(scene, rect, view, io.MousePos);
                const auto object = std::ranges::find(scene.objects, hit.id, &Object::id);
                if (object != scene.objects.end()) {
                    if (object->mesh == uv_mesh)
                        paint_hover_uv = project_paint_uv(*object->mesh, hit.triangle, hit.local);
                    if (apply) {
                        const auto& mesh = *object->mesh;
                        const auto offset = static_cast<std::size_t>(hit.triangle) * 3;
                        const auto a = mesh.vertices[mesh.indices[offset]].position;
                        const auto b = mesh.vertices[mesh.indices[offset + 1]].position;
                        const auto c = mesh.vertices[mesh.indices[offset + 2]].position;
                        record_paint(scene, *object, {hit.local, glm::normalize(glm::cross(b - a, c - a)), pressure}, 1, io.MousePos);
                    }
                }
            }
        }
        if (paint_capture_source == 1 && paint_preview.size() > 1)
            draw.AddPolyline(paint_preview.data(), static_cast<int>(paint_preview.size()), ink, 0, 1.6f);
        finish_paint(scene, 1);
    }
