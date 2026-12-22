// SPDX-License-Identifier: GPL-3.0-or-later

    bool rig_panel_active() const {
        return mode == Mode::animation && inspector_tab == 0 && orbit.animation_panel == "rig";
    }

    void rig_panel(bool active) {
        const char* name = active ? "rig" : "keys";
        if (orbit.animation_panel != name && invoke("view.set", {{"animation_panel", name}})) orbit.animation_panel = name;
        inspector_tab = 0;
    }

    const Bone* active_bone(const Object& object) {
        if (!object.rig || object.rig->bones.empty()) return nullptr;
        if (rig_object != object.id) {
            rig_object = object.id;
            rig_bone = 0;
            rig_draft_bone = 0;
        }
        const auto& bones = object.rig->bones;
        const auto found = std::ranges::find(bones, rig_bone, &Bone::id);
        if (found != bones.end()) return &*found;
        rig_bone = bones.front().id;
        return &bones.front();
    }

    void select_bone(const Object& object, BoneId bone) {
        rig_object = object.id;
        rig_bone = bone;
        rig_panel(true);
    }

    const TransformKey* bone_key_at(const Bone& bone, int frame) const {
        if (!bone.keys) return nullptr;
        const auto it = std::ranges::lower_bound(*bone.keys, frame, {}, &TransformKey::frame);
        return it != bone.keys->end() && it->frame == frame ? &*it : nullptr;
    }

    void refresh_rig_draft(const Bone& bone, const Scene& scene) {
        if (rig_draft_bone == bone.id && rig_draft_revision == scene.revision &&
            rig_draft_frame == orbit.animation_frame) return;
        rig_draft_bone = bone.id;
        rig_draft_revision = scene.revision;
        rig_draft_frame = rig_move_frame = orbit.animation_frame;
        rig_name.fill(0);
        std::ranges::copy(bone.name, rig_name.begin());
        rig_head = bone.head;
        rig_tail = bone.tail;
        rig_parent = bone.parent;
        rig_roll = bone.roll;
        rig_draft_pose = evaluate_track(bone.pose,
            bone.keys ? std::span<const TransformKey>(*bone.keys) : std::span<const TransformKey>{}, orbit.animation_frame);
        const auto* key = bone_key_at(bone, orbit.animation_frame);
        rig_curve = key ? static_cast<int>(key->interpolation) : static_cast<int>(KeyInterpolation::linear);
        rig_ease = key ? key->ease : default_easing;
    }

    void record_bone_key(const Object& object, const Bone& bone) {
        animation_playing = false;
        invoke("rig.key_set", {{"id", object.id}, {"bone", bone.id}, {"frame", orbit.animation_frame},
            {"position", coordinates(rig_draft_pose.position)}, {"rotation", coordinates(rig_draft_pose.rotation)},
            {"scale", coordinates(rig_draft_pose.scale)}, {"interpolation", interpolation_names[rig_curve]},
            {"ease", {rig_ease.x, rig_ease.y, rig_ease.z, rig_ease.w}}}, "Bone key recorded");
    }

    void add_bone(const Object& object, const Bone* parent) {
        vec3 head{}, tail{};
        if (parent) {
            head = parent->tail;
            tail = head + (parent->tail - parent->head) * .76f;
        } else {
            auto low = object.mesh->vertices.empty() ? vec3(0) : object.mesh->vertices.front().position, high = low;
            for (const auto& vertex : object.mesh->vertices) {
                low = glm::min(low, vertex.position);
                high = glm::max(high, vertex.position);
            }
            const auto size = high - low;
            int axis = size.z >= size.x && size.z >= size.y ? 2 : size.x >= size.y ? 0 : 1;
            head = tail = (low + high) * .5f;
            head[axis] = low[axis];
            tail[axis] = low[axis] + std::max(.1f, size[axis] * .55f);
        }
        auto number = object.rig ? object.rig->next_id : 1;
        std::string name = "Bone " + std::to_string(number);
        while (object.rig && std::ranges::find(object.rig->bones, name, &Bone::name) != object.rig->bones.end())
            name = "Bone " + std::to_string(++number);
        if (invoke("rig.bone_add", {{"id", object.id}, {"name", name}, {"parent", parent ? parent->id : 0},
            {"head", coordinates(head)}, {"tail", coordinates(tail)}}, "Bone added")) {
            rig_object = object.id;
            rig_bone = object.rig ? object.rig->next_id : 1;
            rig_mode = RigMode::edit;
            animation_playing = false;
        }
    }

    void rig_tools(const Object* object, const Scene& scene) {
        if (!object) {
            label("Select a mesh to create an armature.");
            return;
        }
        if (object->design) {
            if (cyui::primaryButton("Bake to mesh", {-1, 30})) invoke("mesh.bake", {{"id", object->id}}, "Design baked");
            return;
        }
        if (!object->rig) {
            if (cyui::primaryButton("Create armature", {-1, 32})) add_bone(*object, nullptr);
            return;
        }
        const auto mode_width = (ImGui::GetContentRegionAvail().x - 8.f) / 3.f;
        constexpr const char* modes[]{"Pose", "Edit bones", "Weights"};
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine(0, 4);
            const auto next = static_cast<RigMode>(i);
            if (underline_tab(modes[i], rig_mode == next, {mode_width, 26})) {
                rig_mode = next;
                if (next != RigMode::pose) animation_playing = false;
            }
        }
        auto* bone = active_bone(*object);
        if (!bone) return;
        const auto& rig = *object->rig;
        if (ImGui::BeginChild("##bone-list", {0, std::min(123.f, 24.f * static_cast<float>(rig.bones.size()) + 8.f)},
                              ImGuiChildFlags_Borders)) {
            const auto rows = [&](const auto& self, BoneId parent, int depth) -> void {
                for (const auto& entry : rig.bones) {
                    if (entry.parent != parent) continue;
                    ImGui::PushID(static_cast<int>(entry.id));
                    const auto indent = static_cast<float>(std::min(depth, 8)) * 11.f;
                    ImGui::Indent(indent);
                    if (ImGui::Selectable(entry.name.c_str(), bone->id == entry.id, 0, {0, 19})) {
                        select_bone(*object, entry.id);
                        bone = &entry;
                    }
                    ImGui::Unindent(indent);
                    ImGui::PopID();
                    self(self, entry.id, depth + 1);
                }
            };
            rows(rows, 0, 0);
        }
        ImGui::EndChild();
        ImGui::Checkbox("Show bones", &rig_show_bones);
        ImGui::SameLine();
        label(rig.skin ? "Skin bound" : "Skin unbound");
        refresh_rig_draft(*bone, scene);
        const Json target{{"id", object->id}, {"bone", bone->id}};
        ImGui::BeginDisabled(animation_playing);
        if (rig_mode == RigMode::edit) {
            if (cyui::ghostButton("+ Root")) add_bone(*object, nullptr);
            ImGui::SameLine();
            if (cyui::ghostButton("+ Child")) add_bone(*object, bone);
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##bone-name", rig_name.data(), rig_name.size());
            property_label("Parent");
            const auto selected = std::ranges::find(rig.bones, rig_parent, &Bone::id);
            if (ImGui::BeginCombo("##bone-parent", selected == rig.bones.end() ? "Root" : selected->name.c_str())) {
                if (ImGui::Selectable("Root", rig_parent == 0)) rig_parent = 0;
                for (const auto& entry : rig.bones) {
                    if (entry.id == bone->id) continue;
                    if (ImGui::Selectable(entry.name.c_str(), rig_parent == entry.id)) rig_parent = entry.id;
                }
                ImGui::EndCombo();
            }
            xyz_property("Head", rig_head, -100000, 100000, [](vec3) {});
            xyz_property("Tail", rig_tail, -100000, 100000, [](vec3) {});
            property_label("Roll");
            ImGui::DragFloat("##bone-roll", &rig_roll, .5f, -36000, 36000, "%.1f°", ImGuiSliderFlags_AlwaysClamp);
            if (cyui::primaryButton("Apply rest bone", {-1, 30})) {
                auto args = target;
                args.update({{"name", rig_name.data()}, {"parent", rig_parent}, {"head", coordinates(rig_head)},
                    {"tail", coordinates(rig_tail)}, {"roll", rig_roll}});
                invoke("rig.bone_set", std::move(args), "Rest bone updated");
            }
            if (cyui::ghostButton("Remove bone")) invoke("rig.bone_remove", target, "Bone removed");
        } else if (rig_mode == RigMode::weights) {
            if (rig.skin) {
                constexpr const char* directions[]{"Add influence", "Erase influence"};
                for (int i = 0; i < 2; ++i) {
                    if (i) ImGui::SameLine(0, 5);
                    const bool erase = i == 1;
                    if (underline_tab(directions[i], rig_erase == erase, {mode_width * 1.5f, 27})) rig_erase = erase;
                }
                property_label("Radius");
                ImGui::DragFloat("##rig-radius", &rig_radius, .008f, .001f, 1000, "%.3f m", ImGuiSliderFlags_AlwaysClamp);
                property_label("Strength");
                ImGui::SliderFloat("##rig-strength", &rig_strength, .01f, 1.f, "%.2f");
                label("Drag on the surface. Alt reverses the brush.");
                const auto start = ImGui::GetCursorScreenPos();
                const auto width = ImGui::GetContentRegionAvail().x;
                auto& draw = *ImGui::GetWindowDrawList();
                const auto middle = start.x + width * .5f;
                constexpr auto cold = cyui::rgb(0x16296a), mid = cyui::rgb(0x11c9ab), hot = cyui::rgb(0xff4b0c);
                draw.AddRectFilledMultiColor(start, {middle, start.y + 8}, cold, mid, mid, cold);
                draw.AddRectFilledMultiColor({middle, start.y}, {start.x + width, start.y + 8}, mid, hot, hot, mid);
                ImGui::Dummy({width, 10});
                label("0%");
                ImGui::SameLine(width - 27.f);
                label("100%");
            }
        } else {
            ImGui::Checkbox("Auto key bone edits", &rig_auto_key);
            label("Ctrl-drag a bone to rotate and key it.");
            const auto key_on_edit = [&](vec3) { if (rig_auto_key) record_bone_key(*object, *bone); };
            xyz_property("Rotation (°)", rig_draft_pose.rotation, -36000, 36000, key_on_edit);
            if (ImGui::CollapsingHeader("Bone translation and scale")) {
                xyz_property("Local translation", rig_draft_pose.position, -100000, 100000, key_on_edit);
                xyz_property("Local scale", rig_draft_pose.scale, .001f, 1000, key_on_edit);
            }
            ImGui::SetNextItemWidth(-1);
            if (ImGui::Combo("##bone-interpolation", &rig_curve, "Stepped\0Linear\0Ease in / out\0Bezier\0") &&
                rig_auto_key && bone_key_at(*bone, orbit.animation_frame)) record_bone_key(*object, *bone);
            if (rig_curve == static_cast<int>(KeyInterpolation::bezier) && easing_editor(rig_ease) &&
                rig_auto_key && bone_key_at(*bone, orbit.animation_frame)) record_bone_key(*object, *bone);
            if (cyui::primaryButton(bone_key_at(*bone, orbit.animation_frame) ? "Update bone key (I)" : "Key pose (I)", {-1, 30}))
                record_bone_key(*object, *bone);
            if (cyui::ghostButton("Key neutral pose")) {
                rig_draft_pose = {};
                record_bone_key(*object, *bone);
            }
            if (bone_key_at(*bone, orbit.animation_frame)) {
                property_label("Move to");
                ImGui::DragInt("##bone-key-frame", &rig_move_frame, .2f, scene.animation.first, scene.animation.last,
                               "%d", ImGuiSliderFlags_AlwaysClamp);
                if (cyui::ghostButton("Move key")) {
                    auto args = target;
                    args.update({{"frame", orbit.animation_frame}, {"to", rig_move_frame}});
                    if (invoke("rig.key_move", std::move(args), "Bone key moved")) seek_animation(rig_move_frame);
                }
                ImGui::SameLine();
                if (cyui::ghostButton("Remove key")) {
                    auto args = target;
                    args["frame"] = orbit.animation_frame;
                    invoke("rig.key_remove", std::move(args), "Bone key removed");
                }
            }
            rig_ik_open = ImGui::CollapsingHeader("Inverse kinematics");
            if (rig_ik_open) {
                xyz_property("Target (mesh space)", rig_ik_target, -100000, 100000, [](vec3) {});
                property_label("Chain length");
                ImGui::SliderInt("##ik-links", &rig_ik_links, 1, 16);
                if (cyui::ghostButton(rig_ik_pick ? "Cancel target pick" : "Pick target in viewport")) rig_ik_pick = !rig_ik_pick;
                if (cyui::primaryButton("Solve and key chain", {-1, 30}))
                    invoke("rig.solve_ik", {{"id", object->id}, {"bone", bone->id}, {"frame", orbit.animation_frame},
                        {"target", coordinates(rig_ik_target)}, {"links", rig_ik_links}}, "IK pose recorded");
            } else rig_ik_pick = false;
        }
        if (!rig.skin || rig_mode == RigMode::edit || rig_mode == RigMode::weights) {
            ImGui::Spacing();
            ImGui::Separator();
            if (!rig.skin) {
                property_label("Bind falloff");
                ImGui::SliderFloat("##bind-falloff", &rig_falloff, .25f, 12.f, "%.2f");
                ImGui::Checkbox("Up to 8 influences", &rig_eight_influences);
                if (cyui::primaryButton("Bind mesh", {-1, 30}))
                    invoke("rig.bind", {{"id", object->id}, {"falloff", rig_falloff}, {"max_influences", rig_eight_influences ? 8 : 4}}, "Mesh bound");
            } else if (cyui::ghostButton("Unbind mesh"))
                invoke("rig.unbind", {{"id", object->id}}, "Skin binding removed");
        }
        ImGui::EndDisabled();
    }

    bool rig_pointer(const ViewRect& rect, const ViewCamera& view, const Scene& scene,
                     const Object* selected, bool over, float pressure) {
        const auto& io = ImGui::GetIO();
        if (!rig_panel_active() || !selected || !selected->rig || io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            rig_stroking = false;
            rig_dabs.clear();
            rig_ik_pick = false;
            bone_drag.reset();
            return false;
        }
        const auto& rig = *selected->rig;
        const auto* bone = active_bone(*selected);
        const bool rest = rig_mode != RigMode::pose && !animation_playing;
        const bool painting = rest && rig_mode == RigMode::weights && rig.skin && bone;
        auto& draw = *ImGui::GetWindowDrawList();
        const auto& p = cyui::palette();
        const auto point = [&](vec3 local) { return view_point(rect, view, selected->position + local_to_object(*selected, local)); };
        if (bone_drag && (bone_drag->object != selected->id || bone_drag->stamp != scene.document_stamp ||
                          bone_drag->frame != orbit.animation_frame || rest || animation_playing)) bone_drag.reset();
        std::optional<Rig> preview;
        if (bone_drag) {
            const auto& gesture = *bone_drag;
            if (const auto radial = radial_point(gesture.rect, gesture.camera, io.MousePos, gesture.pivot, gesture.normal)) {
                float angle = std::atan2(glm::dot(gesture.normal, glm::cross(gesture.radial, *radial)),
                                         glm::dot(gesture.radial, *radial));
                if (io.KeyShift) angle = std::round(angle / glm::radians(15.f)) * glm::radians(15.f);
                if (std::abs(angle) > 1e-4f) {
                    auto pose = gesture.initial;
                    const auto orientation = glm::angleAxis(angle, gesture.axis) * object_orientation(pose.rotation);
                    pose.rotation = glm::degrees(glm::eulerAngles(orientation));
                    preview = selected->modifier_rig ? *selected->modifier_rig : rig;
                    auto& joint = *std::ranges::find(preview->bones, gesture.bone, &Bone::id);
                    joint.pose = pose;
                    joint.keys.reset();
                    if (auto mesh = deform_skin(*modified_mesh(*selected), *preview, orbit.animation_frame))
                        move_preview = MovePreview{selected->id, object_pose(*selected), std::move(mesh)};
                    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
                        invoke("rig.key_set", {{"id", selected->id}, {"bone", gesture.bone}, {"frame", gesture.frame},
                            {"rotation", coordinates(pose.rotation)}, {"expected_document_stamp", gesture.stamp}}, "Bone key recorded");
                }
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) bone_drag.reset();
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }
        if (!rest && !animation_playing && rig_ik_open && bone) {
            const auto joints = evaluate_rig(rig, orbit.animation_frame);
            const auto index = static_cast<std::size_t>(bone - rig.bones.data());
            const auto local_tip = vec3(joints[index].pose * glm::vec4(0, glm::length(bone->tail - bone->head), 0, 1));
            if (const auto at = point(rig_ik_target)) {
                if (const auto tip = point(local_tip)) draw.AddLine(*tip, *at, cyui::alpha(p.accentHover, .54f), 1.2f);
                draw.AddCircle(*at, 9, p.accentHover, 24, 1.5f);
                draw.AddLine({at->x - 13, at->y}, {at->x + 13, at->y}, p.accentHover);
                draw.AddLine({at->x, at->y - 13}, {at->x, at->y + 13}, p.accentHover);
            }
            if (over && rig_ik_pick) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    const auto origin = selected->position + local_to_object(*selected, local_tip);
                    const auto normal = glm::normalize(view.eye - origin);
                    const auto ray = pointer_ray(rect, view, io.MousePos);
                    const auto divisor = glm::dot(ray, normal);
                    if (std::abs(divisor) > 1e-5f) {
                        const auto target = view.eye + ray * (glm::dot(origin - view.eye, normal) / divisor);
                        rig_ik_target = object_to_local(*selected, target - selected->position);
                        rig_ik_pick = false;
                    }
                }
                return true;
            }
        }
        BoneId hovered = 0;
        if (rig_show_bones) {
            struct ScreenBone { BoneId id; ImVec2 head, tail; };
            std::vector<ScreenBone> paths;
            const auto joints = rest ? std::vector<JointTransform>{} : evaluate_rig(preview ? *preview : rig, orbit.animation_frame);
            float closest = 8.f;
            for (std::size_t i = 0; i < rig.bones.size(); ++i) {
                const auto& entry = rig.bones[i];
                const auto head = point(rest ? entry.head : vec3(joints[i].pose[3]));
                const auto length = glm::length(entry.tail - entry.head);
                const auto tail = point(rest ? entry.tail : vec3(joints[i].pose * glm::vec4(0, length, 0, 1)));
                if (!head || !tail) continue;
                paths.push_back({entry.id, *head, *tail});
                const auto segment = glm::vec2(tail->x - head->x, tail->y - head->y);
                const auto cursor = glm::vec2(io.MousePos.x - head->x, io.MousePos.y - head->y);
                const auto t = std::clamp(glm::dot(cursor, segment) / std::max(1e-4f, glm::dot(segment, segment)), 0.f, 1.f);
                const auto distance = glm::length(cursor - segment * t);
                if (over && !painting && !bone_drag && distance < closest) { hovered = entry.id; closest = distance; }
            }
            for (const auto& path : paths) {
                const auto active = path.id == rig_bone;
                const auto ink = active || path.id == hovered ? p.accentHover : cyui::mix(p.textDim, cyui::rgb(0x80b8d5), .56f);
                draw.AddLine(path.head, path.tail, cyui::alpha(p.bg0, .88f), active ? 8.f : 6.f);
                draw.AddLine(path.head, path.tail, ink, active ? 4.f : 2.8f);
                draw.AddCircleFilled(path.head, active ? 6.f : 4.5f, ink, 16);
                draw.AddCircleFilled(path.tail, 3.f, ink, 12);
            }
        }
        if (hovered && !animation_playing) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                select_bone(*selected, hovered);
                if (io.KeyCtrl && !rest) {
                    const auto joints = evaluate_rig(rig, orbit.animation_frame);
                    const auto joint = std::ranges::find(rig.bones, hovered, &Bone::id);
                    const auto index = static_cast<std::size_t>(joint - rig.bones.begin());
                    const auto pivot = selected->position + local_to_object(*selected, vec3(joints[index].pose[3]));
                    const auto normal = glm::normalize(view.eye - pivot);
                    const auto radial = radial_point(rect, view, io.MousePos, pivot, normal);
                    if (radial) {
                        auto parent_space = joints[index].rest;
                        if (joint->parent) {
                            const auto parent = std::ranges::find(rig.bones, joint->parent, &Bone::id);
                            const auto slot = static_cast<std::size_t>(parent - rig.bones.begin());
                            parent_space = joints[slot].pose * glm::inverse(joints[slot].rest) * parent_space;
                        }
                        const auto axis = glm::normalize(glm::inverse(glm::mat3(parent_space)) * object_to_local(*selected, normal));
                        const auto pose = evaluate_track(joint->pose,
                            joint->keys ? std::span<const TransformKey>(*joint->keys) : std::span<const TransformKey>{}, orbit.animation_frame);
                        bone_drag = BoneDrag{selected->id, scene.document_stamp, hovered, orbit.animation_frame,
                                             pivot, normal, *radial, axis, pose, rect, view};
                    }
                }
            }
            return true;
        }
        if (bone_drag) return true;
        if (!painting) return false;
        if (over) {
            const float radius = std::clamp(rig_radius / orbit.distance * rect.height * 1.49f, 5.f, 240.f);
            draw.AddCircle(io.MousePos, radius, p.accentHover, 48, 1.3f);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                rig_dabs.clear();
                rig_last_dab.reset();
                rig_stroking = true;
                rig_stroke_stamp = scene.document_stamp;
            }
            if (rig_stroking && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const auto hit = pick(scene, rect, view, io.MousePos);
                if (hit.id == selected->id && (!rig_last_dab ||
                    glm::length(*rig_last_dab - hit.local) > rig_radius * .2f)) {
                    rig_dabs.push_back({hit.local, pressure});
                    rig_last_dab = hit.local;
                }
            }
        }
        if (const bool released = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
            rig_stroking && (released || rig_dabs.size() >= stroke_limit)) {
            if (!rig_dabs.empty()) {
                auto dabs = Json::array();
                for (const auto& dab : rig_dabs) dabs.push_back({{"center", coordinates(dab.center)}, {"pressure", dab.pressure}});
                invoke("rig.weight_stroke", {{"id", selected->id}, {"bone", bone->id}, {"radius", rig_radius},
                    {"strength", (rig_erase != io.KeyAlt ? -1.f : 1.f) * rig_strength}, {"dabs", std::move(dabs)},
                    {"expected_document_stamp", rig_stroke_stamp}}, "Weights painted");
                // Another client's edit in between must still stop the stroke.
                rig_stroke_stamp = std::min(rig_stroke_stamp + 1, session.document_stamp());
            }
            if (released) rig_stroking = false;
            rig_dabs.clear();
        }
        return over || rig_stroking;
    }
