// SPDX-License-Identifier: GPL-3.0-or-later

    void seek_animation(int frame) {
        if (frame != orbit.animation_frame && invoke("view.set", {{"animation_frame", frame}}))
            orbit.animation_frame = frame;
    }

    void tick_animation(const Scene& scene) {
        if (mode != Mode::animation) {
            animation_playing = false;
            animation_preview.reset();
            key_drag.reset();
            curve_drag.reset();
            return;
        }
        const auto& range = scene.animation;
        if (orbit.animation_frame < range.first || orbit.animation_frame > range.last)
            seek_animation(range.first);
        if (!animation_playing) return;
        const auto now = glfwGetTime();
        const int advance = static_cast<int>(std::min(now - animation_tick, 60.) * range.fps);
        if (advance <= 0) return;
        animation_tick += static_cast<double>(advance) / range.fps;
        seek_animation(range.first + (orbit.animation_frame - range.first + advance) % (range.last - range.first + 1));
    }

    const Scene& displayed_animation(const Scene& scene) {
        std::uint64_t rest = 0;
        BoneId weights = 0;
        if (rig_panel_active() && rig_mode != RigMode::pose && !animation_playing) {
            const auto selected = std::ranges::find(scene.objects, scene.selected, &Object::id);
            if (selected != scene.objects.end() && selected->rig) {
                rest = selected->id;
                if (const auto* bone = active_bone(*selected); rig_mode == RigMode::weights && bone && selected->rig->skin)
                    weights = bone->id;
            }
        }
        if (!animation_preview || animation_revision != scene.revision || animation_preview_frame != orbit.animation_frame ||
            rest != rig_preview_object || weights != rig_preview_bone) {
            animation_revision = scene.revision;
            animation_preview_frame = orbit.animation_frame;
            rig_preview_object = rest;
            rig_preview_bone = weights;
            animation_preview = sample_animation(scene, orbit.animation_frame, rest);
            if (weights) {
                auto& preview = *std::ranges::find(animation_preview->objects, rest, &Object::id);
                auto mesh = std::make_shared<Mesh>(*preview.mesh);
                for (std::size_t i = 0; i < mesh->vertices.size(); ++i)
                    mesh->vertices[i].mask = skin_weight((*preview.rig->skin)[i], weights);
                preview.deformed_mesh = std::move(mesh);
                preview.show_skin_weights = true;
                update_pose_mesh(preview);
            }
            if (rest) animation_preview->content_revision ^= (1ULL << 31) | static_cast<std::uint64_t>(weights) << 32;
        }
        return *animation_preview;
    }

    void refresh_animation_controls(const Object& object, const Scene& scene) {
        if (animation_object == object.id && animation_edit_frame == orbit.animation_frame &&
            animation_edit_revision == scene.revision) return;
        animation_object = object.id;
        animation_edit_frame = orbit.animation_frame;
        animation_edit_revision = scene.revision;
        animation_move_frame = orbit.animation_frame;
        animation_pose = evaluate_animation(object, orbit.animation_frame);
        const auto* key = animation_key_at(object, orbit.animation_frame);
        animation_curve = key ? static_cast<int>(key->interpolation) : 1;
        animation_ease = key ? key->ease : default_easing;
    }

    const TransformKey* animation_key_at(const Object& object, int frame) const {
        if (!object.keys) return nullptr;
        const auto it = std::ranges::lower_bound(*object.keys, frame, {}, &TransformKey::frame);
        return it != object.keys->end() && it->frame == frame ? &*it : nullptr;
    }

    void record_animation_key(const Object& object) {
        if (object.design) return;
        animation_playing = false;
        invoke("animation.key_set", {{"id", object.id}, {"frame", animation_edit_frame},
            {"position", coordinates(animation_pose.position)}, {"rotation", coordinates(animation_pose.rotation)},
            {"scale", coordinates(animation_pose.scale)}, {"interpolation", interpolation_names[animation_curve]},
            {"ease", {animation_ease.x, animation_ease.y, animation_ease.z, animation_ease.w}}},
            "Keyframe recorded");
    }

    void animation_tools(const Object* object, const Scene& scene) {
        section_title("Keyframe");
        ImGui::Text("Frame %d", orbit.animation_frame);
        if (!object || object->design) {
            label(object ? "Bake this design to animate its transform." : "Select a mesh to add a track.");
            if (object && cyui::ghostButton("Bake to mesh"))
                invoke("mesh.bake", {{"id", object->id}}, "Design baked");
        } else {
            refresh_animation_controls(*object, scene);
            ImGui::BeginDisabled(animation_playing);
            ImGui::Checkbox("Auto key on edit", &animation_auto_key);
            const auto on_edit = [&](vec3) { if (animation_auto_key) record_animation_key(*object); };
            xyz_property("Position", animation_pose.position, -100000, 100000, on_edit);
            xyz_property("Rotation (°)", animation_pose.rotation, -36000, 36000, on_edit);
            xyz_property("Scale", animation_pose.scale, .001f, 1000, on_edit);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::Combo("##interpolation", &animation_curve, "Stepped\0Linear\0Ease in / out\0Bezier\0") &&
                animation_auto_key) record_animation_key(*object);
            if (animation_curve == static_cast<int>(KeyInterpolation::bezier) && easing_editor(animation_ease) &&
                animation_auto_key) record_animation_key(*object);
            const bool has_key = animation_key_at(*object, orbit.animation_frame) != nullptr;
            if (cyui::primaryButton(has_key ? "Update key  (I)" : "Insert key  (I)", {-1, 30}))
                record_animation_key(*object);
            if (has_key) {
                property_label("Move to");
                ImGui::DragInt("##move-key", &animation_move_frame, .2f, scene.animation.first, scene.animation.last, "%d",
                               ImGuiSliderFlags_AlwaysClamp);
                ImGui::BeginDisabled(animation_move_frame == orbit.animation_frame);
                if (cyui::ghostButton("Move key") &&
                    invoke("animation.key_move", {{"id", object->id}, {"frame", orbit.animation_frame},
                        {"to", animation_move_frame}}, "Keyframe moved")) seek_animation(animation_move_frame);
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (cyui::ghostButton("Remove key"))
                    invoke("animation.key_remove", {{"id", object->id}, {"frame", orbit.animation_frame}}, "Keyframe removed");
            }
            if (object->keys && cyui::ghostButton("Use as rest pose"))
                invoke("animation.apply_pose", {{"id", object->id}, {"frame", orbit.animation_frame}}, "Rest pose set");
            ImGui::EndDisabled();
        }
        ImGui::Spacing();
        ImGui::Separator();
        section_title("Playback range");
        if (animation_saved_range != scene.animation) animation_range = animation_saved_range = scene.animation;
        property_label("First frame");
        ImGui::DragInt("##animation-start", &animation_range.first, .2f, 1, animation_limit, "%d", ImGuiSliderFlags_AlwaysClamp);
        property_label("Last frame");
        ImGui::DragInt("##animation-end", &animation_range.last, .2f, 1, animation_limit, "%d", ImGuiSliderFlags_AlwaysClamp);
        property_label("FPS");
        ImGui::DragInt("##animation-fps", &animation_range.fps, .2f, 1, 120, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::BeginDisabled(animation_saved_range == animation_range || animation_range.first > animation_range.last);
        if (cyui::ghostButton("Apply range")) {
            animation_playing = false;
            invoke("animation.configure", {{"first", animation_range.first}, {"last", animation_range.last},
                {"fps", animation_range.fps}}, "Playback range updated");
        }
        ImGui::EndDisabled();
    }

    bool easing_editor(glm::vec4& ease) {
        const auto top = ImGui::GetCursorScreenPos();
        const ImVec2 size{ImGui::GetContentRegionAvail().x, 100};
        const auto x = [&](float t) { return top.x + 11 + t * (size.x - 22); };
        const auto y = [&](float t) { return top.y + size.y - 10 - t * (size.y - 20); };
        auto& draw = *ImGui::GetWindowDrawList();
        const auto& p = cyui::palette();
        draw.AddRectFilled(top, {top.x + size.x, top.y + size.y}, p.bg2, 5);
        for (int i = 1; i < 4; ++i) {
            const auto tick = static_cast<float>(i) * .25f;
            draw.AddLine({x(tick), y(0)}, {x(tick), y(1)}, p.line);
            draw.AddLine({x(0), y(tick)}, {x(1), y(tick)}, p.line);
        }
        const ImVec2 a{x(0), y(0)}, first{x(ease.x), y(ease.y)}, second{x(ease.z), y(ease.w)}, b{x(1), y(1)};
        draw.AddLine(a, first, p.textDim);
        draw.AddLine(b, second, p.textDim);
        draw.AddBezierCubic(a, first, second, b, p.accentHover, 2.2f, 48);
        draw.AddCircleFilled(first, 4.6f, p.accentHover);
        draw.AddCircleFilled(second, 4.6f, p.accentHover);
        ImGui::InvisibleButton("##easing-handles", size);
        const auto mouse = ImGui::GetIO().MousePos;
        bool complete = false;
        if (ImGui::IsItemActivated()) {
            const auto distance = [&](ImVec2 handle) { return std::hypot(handle.x - mouse.x, handle.y - mouse.y); };
            easing_handle = distance(first) < distance(second) ? 0 : 2;
        }
        if (ImGui::IsItemActive() && easing_handle >= 0) {
            ease[easing_handle] = std::clamp((mouse.x - x(0)) / (x(1) - x(0)),
                easing_handle == 0 ? 0.f : ease.x, easing_handle == 0 ? ease.z : 1.f);
            ease[easing_handle + 1] = std::clamp((y(0) - mouse.y) / (y(0) - y(1)), 0.f, 1.f);
        }
        if (ImGui::IsItemDeactivated()) { complete = easing_handle >= 0; easing_handle = -1; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Drag handles to shape the timing to the next key");
        return complete;
    }

    void animation_curve_view(const Object* selected, const Bone* bone, const std::vector<TransformKey>* keys,
                              const AnimationRange& range, const Scene& scene) {
        if (!keys || keys->empty() || !selected) {
            label("Select a track with keyframes.");
            return;
        }
        constexpr const char* channels[]{"Position X", "Position Y", "Position Z", "Rotation X", "Rotation Y", "Rotation Z",
                                          "Scale X", "Scale Y", "Scale Z"};
        const auto component_at = [](const ObjectPose& pose, int index) {
            if (index < 3) return pose.position[index];
            if (index < 6) return pose.rotation[index - 3];
            return pose.scale[index - 6];
        };
        if (curve_channel < 0) {
            curve_channel = 0;
            for (int i = 0; i < IM_ARRAYSIZE(channels); ++i) {
                const auto base = component_at(keys->front().pose, i);
                if (std::ranges::any_of(*keys, [&](const TransformKey& key) {
                        return std::abs(component_at(key.pose, i) - base) > 1e-5f;
                    })) {
                    curve_channel = i;
                    break;
                }
            }
        }
        ImGui::SetNextItemWidth(126.f);
        ImGui::Combo("##curve-channel", &curve_channel, channels, IM_ARRAYSIZE(channels));
        ImGui::SameLine(0, 12);
        label(bone ? bone->name.c_str() : selected->name.c_str());
        const auto rest = bone ? bone->pose : object_pose(*selected);
        const auto component = [&](const ObjectPose& pose) { return component_at(pose, curve_channel); };
        const auto top = ImGui::GetCursorScreenPos();
        const auto available = ImGui::GetContentRegionAvail();
        const ImVec2 size{available.x, std::max(45.f, available.y - 3)};
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        draw.AddRectFilled(top, {top.x + size.x, top.y + size.y}, p.bg2, 4);
        const auto count = std::max(1, range.last - range.first);
        float low = std::numeric_limits<float>::infinity(), high = -low;
        for (const auto& key : *keys) {
            if (key.frame < range.first || key.frame > range.last) continue;
            low = std::min(low, component(key.pose));
            high = std::max(high, component(key.pose));
        }
        const auto step = std::max(1, (count + 534) / 535);
        std::vector<std::pair<int, float>> values;
        for (int frame = range.first; frame <= range.last; frame += step) {
            const auto value = component(evaluate_track(rest, *keys, frame));
            values.emplace_back(frame, value);
            low = std::min(low, value);
            high = std::max(high, value);
        }
        if (values.back().first != range.last) {
            const auto value = component(evaluate_track(rest, *keys, range.last));
            values.emplace_back(range.last, value);
            low = std::min(low, value);
            high = std::max(high, value);
        }
        const auto padding = std::max((high - low) * .13f, curve_channel >= 3 && curve_channel < 6 ? 1.f : .02f);
        low -= padding;
        high += padding;
        const auto x = [&](int frame) {
            return top.x + 59.f + (size.x - 72.f) * static_cast<float>(frame - range.first) / static_cast<float>(count);
        };
        const auto y = [&](float value) { return top.y + 9.f + (size.y - 21.f) * (high - value) / (high - low); };
        for (int i = 0; i <= 4; ++i) {
            const auto value = glm::mix(low, high, static_cast<float>(i) * .25f);
            draw.AddLine({x(range.first), y(value)}, {x(range.last), y(value)}, p.line);
            if (i % 2) {
                char out[32];
                std::snprintf(out, sizeof(out), "%.2f", static_cast<double>(value));
                draw.AddText({top.x + 5, y(value) - 8}, p.textDim, out);
            }
        }
        for (std::size_t i = 1; i < values.size(); ++i) {
            const auto [from, a] = values[i - 1];
            const auto [to, b] = values[i];
            draw.AddLine({x(from), y(a)}, {x(to), y(b)}, p.accentHover, 2.f);
        }
        draw.AddLine({x(orbit.animation_frame), y(low)}, {x(orbit.animation_frame), y(high)}, cyui::alpha(p.text, .48f));
        int nearest = 0;
        float distance = 10.f;
        const auto mouse = ImGui::GetIO().MousePos;
        for (const auto& key : *keys) {
            if (key.frame < range.first || key.frame > range.last) continue;
            const ImVec2 at{x(key.frame), y(component(key.pose))};
            draw.AddCircleFilled(at, 4.3f, key.frame == orbit.animation_frame ? p.text : p.accent, 16);
            const auto separation = std::hypot(mouse.x - at.x, mouse.y - at.y);
            if (separation < distance) { nearest = key.frame; distance = separation; }
        }
        ImGui::InvisibleButton("##curve-plot", size);
        if (ImGui::IsItemClicked()) {
            animation_playing = false;
            const auto t = std::clamp((mouse.x - x(range.first)) / std::max(1.f, x(range.last) - x(range.first)), 0.f, 1.f);
            seek_animation(nearest ? nearest : range.first + static_cast<int>(std::lround(t * static_cast<float>(count))));
            if (bone) refresh_rig_draft(*bone, scene);
            else refresh_animation_controls(*selected, scene);
            if (nearest) {
                const auto key = std::ranges::find(*keys, nearest, &TransformKey::frame);
                curve_drag = CurveDrag{selected->id, scene.document_stamp, bone ? bone->id : 0,
                    nearest, curve_channel, mouse.y, (high - low) / std::max(1.f, size.y - 21.f),
                    component(key->pose), key->pose};
            }
        }
        if (curve_drag && (ImGui::IsKeyPressed(ImGuiKey_Escape) || curve_drag->stamp != scene.document_stamp ||
            curve_drag->object != selected->id || curve_drag->bone != (bone ? bone->id : 0))) curve_drag.reset();
        if (curve_drag && (ImGui::IsItemActive() || ImGui::IsItemDeactivated())) {
            const auto& edit = *curve_drag;
            const auto delta = (edit.start_y - mouse.y) * edit.units_per_pixel;
            auto pose = edit.pose;
            float value = edit.value + delta;
            if (edit.channel < 3) pose.position[edit.channel] = value = std::clamp(value, -100000.f, 100000.f);
            else if (edit.channel < 6) pose.rotation[edit.channel - 3] = value = std::clamp(value, -36000.f, 36000.f);
            else pose.scale[edit.channel - 6] = value = std::clamp(value, .001f, 1000.f);
            if (ImGui::IsItemActive() && std::abs(mouse.y - edit.start_y) > 1.f) {
                draw.AddCircleFilled({x(edit.frame), std::clamp(y(value), y(high), y(low))}, 6, p.accentHover);
                ImGui::SetTooltip("%.3f", static_cast<double>(value));
            }
            if (ImGui::IsItemDeactivated()) {
                if (std::abs(mouse.y - edit.start_y) > 1.f && std::isfinite(value)) {
                    Json args{{"id", edit.object}, {"frame", edit.frame}, {"position", coordinates(pose.position)},
                              {"rotation", coordinates(pose.rotation)}, {"scale", coordinates(pose.scale)},
                              {"expected_document_stamp", edit.stamp}};
                    if (edit.bone) args["bone"] = edit.bone;
                    invoke(edit.bone ? "rig.key_set" : "animation.key_set", std::move(args), "Curve key updated");
                }
                curve_drag.reset();
            }
        }
    }

    void animation_timeline(const ViewRect& view, float height, const Scene& scene, const Object* selected) {
        const ImVec2 top{view.x, view.y + view.height};
        panel("##animation-timeline", top, {view.width, height}, ImGuiWindowFlags_NoScrollbar);
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        draw.AddLine(top, {top.x + view.width, top.y}, p.lineStrong);
        const auto range = scene.animation;
        const bool shortcut = !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        if (cyui::primaryButton(animation_playing ? "Pause" : "Play", {61, 28}) ||
            (shortcut && ImGui::IsKeyPressed(ImGuiKey_Space))) {
            animation_playing = !animation_playing;
            animation_tick = glfwGetTime();
            if (animation_playing && rig_panel_active()) rig_mode = RigMode::pose;
        }
        const bool bone_mode = rig_panel_active();
        const auto* bone = selected && bone_mode ? active_bone(*selected) : nullptr;
        const auto* keys = bone_mode ? (bone ? bone->keys.get() : nullptr) : (selected ? selected->keys.get() : nullptr);
        const auto jump = [&](int direction, bool key) {
            animation_playing = false;
            int frame = direction < 0 ? range.first : range.last;
            if (key && keys) {
                for (const auto& marker : *keys) {
                    if (direction < 0 && marker.frame < orbit.animation_frame) frame = std::max(frame, marker.frame);
                    if (direction > 0 && marker.frame > orbit.animation_frame) frame = std::min(frame, marker.frame);
                }
            }
            seek_animation(frame);
        };
        static constexpr const char* jumps[]{"|<", "< Key", "Key >", ">|"};
        for (int i = 0; i < 4; ++i) {
            ImGui::SameLine(0, 4);
            if (cyui::ghostButton(jumps[i], {i == 0 || i == 3 ? 31.f : 49.f, 28}))
                jump(i < 2 ? -1 : 1, i == 1 || i == 2);
        }
        ImGui::SameLine(0, 8);
        const bool can_key = selected && !selected->design && (!bone_mode || (bone && rig_mode == RigMode::pose));
        ImGui::BeginDisabled(!can_key);
        if ((cyui::ghostButton("+ Key", {57, 28}) || (shortcut && ImGui::IsKeyPressed(ImGuiKey_I))) &&
            can_key) {
            if (bone) {
                refresh_rig_draft(*bone, scene);
                record_bone_key(*selected, *bone);
            } else {
                refresh_animation_controls(*selected, scene);
                record_animation_key(*selected);
            }
        }
        if (can_key && !animation_playing && shortcut && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
            if (bone && bone_key_at(*bone, orbit.animation_frame))
                invoke("rig.key_remove", {{"id", selected->id}, {"bone", bone->id},
                    {"frame", orbit.animation_frame}}, "Bone key removed");
            else if (!bone && animation_key_at(*selected, orbit.animation_frame))
                invoke("animation.key_remove", {{"id", selected->id}, {"frame", orbit.animation_frame}}, "Keyframe removed");
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 10);
        int frame = orbit.animation_frame;
        ImGui::SetNextItemWidth(std::max(56.f, ImGui::GetContentRegionAvail().x - 78.f));
        if (ImGui::SliderInt("##animation-frame", &frame, range.first, range.last, "Frame %d",
                             ImGuiSliderFlags_AlwaysClamp)) {
            animation_playing = false;
            seek_animation(frame);
        }
        ImGui::SameLine(0, 6);
        if (cyui::ghostButton(animation_curves ? "Dope sheet" : "Curves", {72, 28})) {
            animation_curves = !animation_curves;
            key_drag.reset();
            curve_drag.reset();
        }
        if (animation_curves) {
            animation_curve_view(selected, bone, keys, range, scene);
            ImGui::End();
            return;
        }

        const auto ruler = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float sidebar = std::clamp(width * .22f, 78.f, 170.f);
        const float lane = ruler.x + sidebar + 8;
        const float lane_width = std::max(1.f, width - sidebar - 20);
        const int span = std::max(1, range.last - range.first);
        const auto at = [&](int time) { return lane + lane_width * static_cast<float>(time - range.first) / static_cast<float>(span); };
        const auto time_at = [&](float x) {
            return range.first + static_cast<int>(std::lround(std::clamp((x - lane) / lane_width, 0.f, 1.f) *
                                                            static_cast<float>(range.last - range.first)));
        };
        draw.AddRectFilled(ruler, {ruler.x + width, ruler.y + 23}, p.bg3, 3);
        draw.AddText({ruler.x + 6, ruler.y + 3}, p.text, "DOPE SHEET");
        ImGui::InvisibleButton("##frame-ruler", {width, 23});
        if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            animation_playing = false;
            seek_animation(time_at(ImGui::GetIO().MousePos.x));
        }
        const auto tick = std::max(1, static_cast<int>(std::ceil(static_cast<float>(span) / std::max(1.f, lane_width / 60.f))));
        for (int time = range.first; time <= range.last; time += tick) {
            const auto x = at(time);
            if (x + 18 > ruler.x + width) break;
            draw.AddText({x + 3, ruler.y + 3}, p.textDim, std::to_string(time).c_str());
        }
        ImGui::BeginChild("##animation-tracks", {width, 0});
        auto& tracks_draw = *ImGui::GetWindowDrawList();
        int row = 0;
        const auto track = [&](const Object& actor, const Bone* joint) {
            const auto& channels = joint ? joint->keys : actor.keys;
            ImGui::PushID(static_cast<int>(joint ? joint->id : 0));
            const auto start = ImGui::GetCursorScreenPos();
            const bool active = selected && selected->id == actor.id &&
                (joint ? bone_mode && joint->id == rig_bone : !bone_mode);
            const bool visible = ImGui::IsRectVisible({width, 23});
            ImGui::InvisibleButton("##track", {width, 23});
            if (visible) {
                tracks_draw.AddRectFilled(start, {start.x + width, start.y + 23}, active ? cyui::mix(p.bg2, p.accent, .16f) :
                                   (row % 2 ? p.bg2 : p.bg1));
                tracks_draw.PushClipRect(start, {start.x + sidebar, start.y + 23}, true);
                tracks_draw.AddText({start.x + (joint ? 20 : 7), start.y + 4}, active ? p.text : p.textDim,
                                    joint ? joint->name.c_str() : actor.name.c_str());
                tracks_draw.PopClipRect();
                for (int time = range.first; time <= range.last; time += tick)
                    tracks_draw.AddLine({at(time), start.y}, {at(time), start.y + 23}, p.line);
                if (channels) for (const auto& key : *channels) {
                    if (key.frame < range.first || key.frame > range.last) continue;
                    const auto x = at(key.frame), y = start.y + 11.5f;
                    tracks_draw.AddQuadFilled({x, y - 5.f}, {x + 5.f, y}, {x, y + 5.f}, {x - 5.f, y},
                        key.frame == orbit.animation_frame && active ? p.text : p.accentHover);
                }
                tracks_draw.AddLine({at(orbit.animation_frame), start.y}, {at(orbit.animation_frame), start.y + 23}, p.accentHover);
            }
            if (ImGui::IsItemClicked()) {
                animation_playing = false;
                if (!selected || selected->id != actor.id) invoke("object.select", {{"id", actor.id}});
                if (joint) {
                    select_bone(actor, joint->id);
                    rig_mode = RigMode::pose;
                } else rig_panel(false);
                const auto x = ImGui::GetIO().MousePos.x;
                if (x >= lane - 6) {
                    auto target = time_at(x);
                    bool marker = false;
                    float closest = 7;
                    if (channels) for (const auto& key : *channels) {
                        if (key.frame < range.first || key.frame > range.last) continue;
                        const auto distance = std::abs(at(key.frame) - x);
                        if (distance < closest) { closest = distance; target = key.frame; marker = true; }
                    }
                    seek_animation(target);
                    if (marker) key_drag = KeyDrag{actor.id, scene.document_stamp, joint ? joint->id : 0, target};
                }
            }
            if (key_drag && (key_drag->stamp != scene.document_stamp || ImGui::IsKeyPressed(ImGuiKey_Escape)))
                key_drag.reset();
            if (key_drag && key_drag->object == actor.id && key_drag->bone == (joint ? joint->id : 0)) {
                const auto time = time_at(ImGui::GetIO().MousePos.x);
                if (ImGui::IsItemActive() && time != key_drag->frame) {
                    const auto x = at(time), y = start.y + 11.5f;
                    tracks_draw.AddQuadFilled({x, y - 5.f}, {x + 5.f, y}, {x, y + 5.f}, {x - 5.f, y}, p.text);
                    ImGui::SetTooltip("Frame %d", time);
                }
                if (ImGui::IsItemDeactivated()) {
                    const auto drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
                    if (time != key_drag->frame && std::abs(drag.x) > 3.f) {
                        Json args{{"id", actor.id}, {"frame", key_drag->frame}, {"to", time}};
                        if (joint) args["bone"] = joint->id;
                        if (invoke(joint ? "rig.key_move" : "animation.key_move", std::move(args), "Keyframe moved"))
                            seek_animation(time);
                    }
                    key_drag.reset();
                }
            }
            ++row;
            ImGui::PopID();
        };
        for (const auto& actor : scene.objects) {
            if (actor.design || (!actor.keys && !actor.rig && (!selected || selected->id != actor.id))) continue;
            ImGui::PushID(std::to_string(actor.id).c_str());
            track(actor, nullptr);
            if (actor.rig && selected && selected->id == actor.id)
                for (const auto& joint : actor.rig->bones)
                    if (joint.keys || bone_mode) track(actor, &joint);
            ImGui::PopID();
        }
        if (!row) label("Select a mesh to insert its first keyframe.");
        ImGui::EndChild();
        ImGui::End();
    }
