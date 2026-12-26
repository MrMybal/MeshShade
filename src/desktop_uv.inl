// SPDX-License-Identifier: GPL-3.0-or-later

    void refresh_uv_mesh(const Object& object) {
        const auto slot = inspector.id == object.id ? inspector.slot : 0;
        if (uv_mesh == object.mesh && uv_slot == slot) return;
        uv_slot = slot;
        uv_mesh = object.mesh;
        uv_lookup.clear();
        uv_issue.clear();
        uv_zoom = 1;
        uv_pan = {};
        try {
            uv_lookup = index_paint_uv(*uv_mesh, {}, {uv_preview_side, slot});
        } catch (const std::exception& failure) {
            uv_issue = to_utf8(failure.what());
        }
    }

    void refresh_uv_texture(const Object& object) {
        auto& texture = uv_canvas.texture;
        uv_canvas.attach();
        const auto channel = static_cast<PaintChannel>(uv_channel);
        std::shared_ptr<const PaintPixels> mask;
        if (channel == PaintChannel::mask) {
            const auto* layer = active_paint_layer(object);
            if (layer && layer->pixels) mask = layer->pixels->planes[uv_channel];
        }
        constexpr int slots[]{0, 1, 2, 2, 3, 0};
        const bool scalar = channel == PaintChannel::roughness || channel == PaintChannel::metallic;
        const int component = channel == PaintChannel::roughness ? 1 : 2;
        const auto& material = inspector.active(object);
        const auto factor = channel == PaintChannel::roughness ? material.render_roughness() : material.render_metallic();
        const vec3 fallback = channel == PaintChannel::color ? glm::pow(material.render_color(), vec3(1.f / 2.2f)) :
            channel == PaintChannel::normal ? vec3(.5f, .5f, 1.f) :
            channel == PaintChannel::mask ? vec3(1) : scalar ? vec3(factor) : vec3(0);
        if (uv_uploaded_channel == uv_channel && uv_fallback == fallback && uv_mask == mask &&
            uv_material_atlas == material.textures) return;
        uv_uploaded_channel = uv_channel;
        uv_fallback = fallback;
        uv_mask = std::move(mask);
        uv_material_atlas = material.textures;
        const auto* image = material.textures ? material.textures->images[slots[uv_channel]].get() : nullptr;
        auto* dest = static_cast<std::uint8_t*>(texture.GetPixels());
        for (std::size_t i = 0; i < uv_preview_side * uv_preview_side * 4; i += 4) {
            auto color = fallback;
            if (channel == PaintChannel::mask && uv_mask) {
                const auto size = material.paint->resolution;
                const auto x = (i / 4 % uv_preview_side) * size / uv_preview_side;
                const auto y = (i / 4 / uv_preview_side) * size / uv_preview_side;
                const auto j = (y * size + x) * 4;
                color = vec3(std::lerp(1.f, (*uv_mask)[j] / 255.f, (*uv_mask)[j + 3] / 255.f));
            }
            else if (channel != PaintChannel::mask && image) {
                const auto x = (i / 4 % uv_preview_side) * image->width / uv_preview_side;
                const auto y = (i / 4 / uv_preview_side) * image->height / uv_preview_side;
                const auto* pixels = image->rgba.data() + (y * image->width + x) * 4;
                if (scalar) color = vec3(pixels[component] / 255.f * factor);
                else {
                    color = vec3(pixels[0], pixels[1], pixels[2]) / 255.f;
                    if (channel == PaintChannel::color) color *= fallback;
                }
            }
            for (int c = 0; c < 3; ++c)
                dest[i + c] = static_cast<std::uint8_t>(std::lround(std::clamp(color[c], 0.f, 1.f) * 255));
            dest[i + 3] = 255;
        }
        if (texture.Status == ImTextureStatus_Destroyed) texture.SetStatus(ImTextureStatus_WantCreate);
        if (texture.Status != ImTextureStatus_WantCreate)
            ImTextureDataQueueUpload(&texture, 0, 0, texture.Width, texture.Height);
    }

    void uv_panel(const ViewRect& view, const Object* object, const Scene& scene, float pressure) {
        panel("##uv-canvas", {view.x, view.y}, {view.width, view.height}, ImGuiWindowFlags_NoScrollbar |
                                                                        ImGuiWindowFlags_NoScrollWithMouse);
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        const ImVec2 top{view.x, view.y}, end{view.x + view.width, view.y + view.height};
        draw.AddRectFilled({top.x + 1, top.y}, end, p.bg0);
        draw.AddLine(top, {top.x, end.y}, p.lineStrong);
        draw.AddRectFilled({top.x + 1, top.y}, {end.x, top.y + 38}, p.bg1);
        draw.AddLine({top.x, top.y + 37}, {end.x, top.y + 37}, p.line);
        ImGui::SetCursorPos({12, 11});
        section_title("UV canvas");
        constexpr const char* channels[]{"Base color", "Normals", "Roughness", "Metallic", "Emission", "Layer mask"};
        ImGui::SetCursorPos({view.width - 201, 5});
        ImGui::SetNextItemWidth(119);
        ImGui::Combo("##uv-preview-channel", &uv_channel, channels, IM_ARRAYSIZE(channels));
        ImGui::SameLine(0, 5);
        if (tab_button("Wire", paint_uv_wire, {61, 27})) paint_uv_wire = !paint_uv_wire;
        if (!object) {
            ImGui::SetCursorPos({19, 60});
            label("Select an object to see its texture.");
            ImGui::End();
            return;
        }
        refresh_uv_mesh(*object);
        refresh_uv_texture(*object);

        const ImVec2 clip_min{top.x + 1, top.y + 38}, clip_max{end.x, end.y - 29};
        const float fit = std::max(18.f, std::min(view.width - 42.f, view.height - 111.f));
        const auto& io = ImGui::GetIO();
        const bool over = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(clip_min, clip_max);
        if (over && io.MouseWheel && !paint_target)
            uv_zoom = std::clamp(uv_zoom * std::exp(io.MouseWheel * .17f), .45f, 8.f);
        if (over && ImGui::IsMouseDown(ImGuiMouseButton_Middle) && !paint_target) {
            uv_pan.x = std::clamp(uv_pan.x + io.MouseDelta.x, -view.width * 2, view.width * 2);
            uv_pan.y = std::clamp(uv_pan.y + io.MouseDelta.y, -view.height * 2, view.height * 2);
        }
        if (over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Middle)) {
            uv_zoom = 1;
            uv_pan = {};
        }
        const float side = fit * uv_zoom;
        const ImVec2 origin{(clip_min.x + clip_max.x - side) * .5f + uv_pan.x,
                            (clip_min.y + clip_max.y - side) * .5f + uv_pan.y};
        const ImVec2 limit{origin.x + side, origin.y + side};
        draw.PushClipRect(clip_min, clip_max, true);
        draw.AddRectFilled({origin.x - 5, origin.y - 5}, {limit.x + 5, limit.y + 5}, p.bg2, 5);
        draw.AddImage(uv_canvas.texture.GetTexRef(), origin, limit);
        const auto screen = [&](glm::vec2 uv) -> ImVec2 {
            return {origin.x + uv.x * side, origin.y + (1.f - uv.y) * side};
        };
        if (paint_uv_wire && uv_issue.empty()) {
            const auto& mesh = *object->mesh;
            const auto triangles = mesh.indices.size() / 3;
            const std::size_t step = std::max<std::size_t>(1, triangles / 6500);
            const auto wire = cyui::alpha(p.text, .23f);
            for (std::size_t i = 0; i < triangles; i += step) {
                const auto first = mesh.indices[i * 3], second = mesh.indices[i * 3 + 1], third = mesh.indices[i * 3 + 2];
                draw.AddTriangle(screen(mesh.vertices[first].uv), screen(mesh.vertices[second].uv), screen(mesh.vertices[third].uv),
                                 wire, .64f);
            }
        }
        draw.AddRect(origin, limit, p.lineStrong);
        const float cursor_radius = std::clamp(side * paint_brush.radius /
                            std::max({object->dimensions.x, object->dimensions.y, object->dimensions.z, .05f}), 5.f, 220.f);
        const auto ink = paint_tool == 1 ? p.text : p.accentHover;
        if (over && ImGui::IsMouseHoveringRect(origin, limit) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            const auto uv = glm::vec2((io.MousePos.x - origin.x) / side, 1 - (io.MousePos.y - origin.y) / side);
            paint_hover_surface = pick_paint_uv(*object->mesh, uv_lookup, uv);
            if (paint_hover_surface) {
                draw.AddCircle(io.MousePos, cursor_radius, ink, 48, 1.4f);
                draw.AddCircleFilled(io.MousePos, 1.6f, ink);
                if (painting_pointer(2)) {
                    auto dab = paint_hover_surface->dab;
                    dab.pressure = pressure;
                    record_paint(scene, *object, dab, 2, io.MousePos);
                }
            }
        } else if (paint_hover_uv) {
            const auto cursor = screen(*paint_hover_uv);
            draw.AddCircle(cursor, cursor_radius, ink, 48, 1.25f);
            draw.AddCircleFilled(cursor, 1.8f, ink);
        }
        if (paint_capture_source == 2 && paint_preview.size() > 1)
            draw.AddPolyline(paint_preview.data(), static_cast<int>(paint_preview.size()), ink, 0, 1.5f);
        draw.PopClipRect();
        draw.AddLine({top.x, end.y - 28}, {end.x, end.y - 28}, p.line);
        ImGui::SetCursorPos({12, std::max(0.f, view.height - 24)});
        const auto& canvas = inspector.active(*object).paint;
        const int size_px = canvas ? canvas->resolution : default_paint_side;
        if (uv_issue.empty())
            ImGui::TextColored(cyui::vec(p.textFaint), "%d × %d     %.0f%%", size_px, size_px, uv_zoom * 100.f);
        else if (cyui::ghostButton("UV layout needs attention", {179, 22}) || ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uv_issue.c_str());
        finish_paint(scene, 2);
        ImGui::End();
    }
