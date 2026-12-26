// SPDX-License-Identifier: GPL-3.0-or-later

    bool move_gizmo(const ViewRect& rect, const ViewCamera& view, const Scene& scene, const Object* selected, bool over) {
        const bool animating = mode == Mode::animation;
        const bool components = selected && mode == Mode::model && workspaces.selection_mode() != 0;
        const auto vertices = components ? workspaces.selected_vertices(*selected) : std::span<const std::uint32_t>{};
        const bool enabled = (mode == Mode::model || (animating && !animation_playing && !rig_panel_active())) && selected &&
            gizmo_tool != GizmoTool::none && (!components || !vertices.empty()) &&
            (!selected->design || (!animating && gizmo_tool == GizmoTool::move));
        if (moving && (!enabled || selected->id != moving->object || moving->tool != gizmo_tool ||
                       ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::GetIO().AppFocusLost)) {
            moving.reset();
            return true;
        }
        if (!enabled) return false;
        const auto mouse = ImGui::GetIO().MousePos;
        if (moving && moving->revision != scene.content_revision) {
            moving.reset();
            error = "The scene changed during the transform";
            return true;
        }
        if (handle_mesh != effective_mesh(*selected)) {
            handle_mesh = effective_mesh(*selected);
            auto low = handle_mesh->vertices.empty() ? vec3(0) : handle_mesh->vertices.front().position, high = low;
            for (const auto& vertex : handle_mesh->vertices) {
                low = glm::min(low, vertex.position);
                high = glm::max(high, vertex.position);
            }
            handle_pivot = (low + high) * .5f;
        }
        if (moving) {
            auto& gesture = *moving;
            const bool snap = ImGui::GetIO().KeyShift;
            if (gesture.tool == GizmoTool::rotate) {
                if (const auto radial = radial_point(gesture.rect, gesture.camera, mouse, gesture.pivot, gesture.direction)) {
                    auto angle = glm::degrees(std::atan2(glm::dot(gesture.direction, glm::cross(gesture.radial, *radial)),
                                                        glm::dot(gesture.radial, *radial)));
                    if (snap) angle = std::round(angle / 15) * 15;
                    if (components) gesture.current.rotation[gesture.axis] = angle;
                    else {
                        const auto rotation = glm::angleAxis(glm::radians(angle), gesture.direction) *
                                              object_orientation(gesture.initial.rotation);
                        gesture.current.rotation = glm::degrees(glm::eulerAngles(rotation));
                    }
                }
            } else if (const auto distance = point_on_axis(gesture.rect, gesture.camera, mouse, gesture.pivot, gesture.direction)) {
                float delta = *distance - gesture.anchor;
                if (gesture.tool == GizmoTool::scale) {
                    float factor = 1 + delta / std::max(gesture.length, .001f);
                    if (snap) factor = std::round(factor * 10) * .1f;
                    gesture.current.scale[gesture.axis] = std::clamp(gesture.initial.scale[gesture.axis] * factor, .001f, 1000.f);
                } else {
                    if (snap) delta = std::round(delta * 10) * .1f;
                    gesture.current.position = glm::clamp(gesture.initial.position + gesture.direction * delta,
                                                         vec3(-100000), vec3(100000));
                }
            }
            if (gesture.current != gesture.initial) {
                MovePreview preview{gesture.object, gesture.current, {}};
                auto value = object_to_local(*selected, gesture.current.position - gesture.initial.position);
                const auto local_pivot = object_to_local(*selected, gesture.pivot - selected->position);
                const char* operation = "translate";
                if (!gesture.vertices.empty()) {
                    auto mesh = std::make_shared<Mesh>(*selected->mesh);
                    if (gesture.tool == GizmoTool::rotate) {
                        operation = "rotate";
                        value = gesture.current.rotation;
                        const auto rotation = object_orientation(value);
                        for (const auto index : gesture.vertices) {
                            auto& point = mesh->vertices[index].position;
                            point = local_pivot + rotation * (point - local_pivot);
                        }
                    } else if (gesture.tool == GizmoTool::scale) {
                        operation = "scale";
                        value = gesture.current.scale;
                        for (const auto index : gesture.vertices) {
                            auto& point = mesh->vertices[index].position;
                            point = local_pivot + (point - local_pivot) * value;
                        }
                    } else for (const auto index : gesture.vertices) mesh->vertices[index].position += value;
                    calculate_normals(*mesh);
                    preview.pose = object_pose(*selected);
                    preview.mesh = std::move(mesh);
                }
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    Json change{{"id", gesture.object}, {"expected_content_revision", gesture.revision}};
                    bool applied;
                    if (!gesture.vertices.empty()) {
                        change["operation"] = operation;
                        change["value"] = coordinates(value);
                        change["pivot"] = coordinates(local_pivot);
                        change["vertices"] = std::vector<std::uint32_t>(vertices.begin(), vertices.end());
                        applied = invoke("mesh.transform_vertices", std::move(change), "Components transformed");
                    } else if (animating) {
                        applied = invoke("animation.key_set", {{"id", gesture.object}, {"frame", orbit.animation_frame},
                            {"position", coordinates(gesture.current.position)}, {"rotation", coordinates(gesture.current.rotation)},
                            {"scale", coordinates(gesture.current.scale)}}, "Keyframe recorded");
                    } else {
                        if (gesture.tool == GizmoTool::move) change["position"] = coordinates(gesture.current.position);
                        if (gesture.tool == GizmoTool::rotate) change["rotation"] = coordinates(gesture.current.rotation);
                        if (gesture.tool == GizmoTool::scale) change["scale"] = coordinates(gesture.current.scale);
                        applied = invoke("object.transform", std::move(change), "Object transform applied");
                    }
                    if (applied) move_preview = std::move(preview);
                    moving.reset();
                    return true;
                }
                move_preview = std::move(preview);
            } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                moving.reset();
                return true;
            }
        }

        auto pivot = selected->position;
        if (components) {
            vec3 center(0);
            for (const auto vertex : vertices) center += handle_mesh->vertices[vertex].position;
            pivot += center / static_cast<float>(vertices.size());
        } else if (gizmo_tool == GizmoTool::move) pivot += handle_pivot;
        if (moving && gizmo_tool == GizmoTool::move) pivot += moving->current.position - moving->initial.position;
        const auto middle = view_point(rect, view, pivot);
        if (!middle) return moving.has_value();
        const auto clip = view.clip * glm::vec4(pivot, 1);
        const float length = 83.f * .669f * clip.w / rect.height;
        const glm::vec2 start{middle->x, middle->y}, cursor{mouse.x, mouse.y};
        constexpr std::array colors{cyui::rgb(0xf69b91), cyui::rgb(0xb6dba1), cyui::rgb(0x9bbbff)};
        constexpr const char* labels[]{"X", "Y", "Z"};
        const auto screen = [](glm::vec2 point) { return ImVec2{point.x, point.y}; };
        const auto distance_to = [&](glm::vec2 a, glm::vec2 b) {
            const auto line = b - a;
            const auto t = std::clamp(glm::dot(cursor - a, line) / std::max(glm::dot(line, line), .0001f), 0.f, 1.f);
            return glm::length(cursor - (a + t * line));
        };
        auto& draw = *ImGui::GetWindowDrawList();
        const auto& p = cyui::palette();
        constexpr int ring_samples = 60;
        std::array<std::vector<ImVec2>, 3> paths;
        std::array<vec3, 3> directions{};
        std::array<glm::vec2, 3> tips{};
        int nearest = -1;
        float distance = 8;
        for (int axis = 0; axis < 3; ++axis) {
            vec3 direction(0);
            direction[axis] = 1;
            const auto orientation = object_orientation(selected->rotation);
            if (gizmo_tool == GizmoTool::scale || (components && gizmo_tool == GizmoTool::rotate))
                direction = orientation * direction;
            directions[axis] = direction;
            if (gizmo_tool == GizmoTool::rotate) {
                vec3 u(0), v(0);
                u[(axis + 1) % 3] = 1;
                v[(axis + 2) % 3] = 1;
                if (components) { u = orientation * u; v = orientation * v; }
                auto& path = paths[axis];
                for (int i = 0; i <= ring_samples; ++i) {
                    const float angle = float(i) * 6.2831853f / ring_samples;
                    const auto point = view_point(rect, view, pivot + (u * std::cos(angle) + v * std::sin(angle)) * length * .79f);
                    if (point) path.push_back(*point);
                }
                if (over && radial_point(rect, view, mouse, pivot, direction)) {
                    for (std::size_t i = 1; i < path.size(); ++i) {
                        const auto d = distance_to({path[i-1].x, path[i-1].y}, {path[i].x, path[i].y});
                        if (d < distance) { distance = d; nearest = axis; }
                    }
                }
            } else {
                const auto endpoint = view_point(rect, view, pivot + direction * length);
                if (!endpoint) continue;
                const auto tip = glm::vec2(endpoint->x, endpoint->y) - start;
                tips[axis] = tip;
                if (!over || glm::dot(tip, tip) < 130) continue;
                const auto d = distance_to(start + tip * .18f, start + tip);
                if (d < distance && glm::dot(cursor - start, tip) >= glm::dot(tip, tip) * .16f) {
                    distance = d;
                    nearest = axis;
                }
            }
        }
        if (!moving && nearest >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const auto direction = directions[nearest];
            const auto anchor = point_on_axis(rect, view, mouse, pivot, direction);
            const auto radial = radial_point(rect, view, mouse, pivot, direction);
            if (gizmo_tool == GizmoTool::rotate ? bool(radial) : bool(anchor)) {
                const auto pose = components ? ObjectPose{} : object_pose(*selected);
                // The edit moves every copy of a split corner, and so must its preview.
                std::vector<std::uint32_t> moved;
                if (components) {
                    const auto points = coincident_vertices(*selected->mesh);
                    std::vector<unsigned char> chosen(points.size());
                    for (const auto vertex : vertices) chosen[points[vertex]] = 1;
                    for (std::uint32_t i = 0; i < points.size(); ++i) if (chosen[points[i]]) moved.push_back(i);
                }
                moving = MoveDrag{selected->id, scene.content_revision, nearest, gizmo_tool, pivot, direction,
                    radial.value_or(vec3(0)), pose, pose, rect, view, anchor.value_or(0), length,
                    std::move(moved)};
            }
        }
        for (int axis = 0; axis < 3; ++axis) {
            const bool active = moving ? moving->axis == axis : nearest == axis;
            auto ink = active ? p.accentHover : colors[axis];
            if (moving && !active) ink = cyui::alpha(ink, .39f);
            if (gizmo_tool == GizmoTool::rotate) {
                const auto& ring = paths[axis];
                if (ring.size() > 1) {
                    draw.AddPolyline(ring.data(), static_cast<int>(ring.size()), cyui::alpha(p.bg0, .65f), 4.f, ImDrawFlags_None);
                    draw.AddPolyline(ring.data(), static_cast<int>(ring.size()), ink, active ? 2.5f : 1.55f, ImDrawFlags_None);
                }
                continue;
            }
            if (glm::length(tips[axis]) < 12) continue;
            const auto end = start + tips[axis];
            const auto dir = glm::normalize(tips[axis]);
            const glm::vec2 cross_axis{-dir.y, dir.x};
            draw.AddLine(*middle, screen(end), cyui::alpha(p.bg0, .72f), 4);
            draw.AddLine(*middle, screen(end - dir * 4.f), ink, active ? 2.4f : 1.65f);
            if (gizmo_tool == GizmoTool::scale)
                draw.AddRectFilled(screen(end - glm::vec2(4)), screen(end + glm::vec2(4)), ink, 1.2f);
            else draw.AddTriangleFilled(screen(end), screen(end - dir * 10.f + cross_axis * 3.5f),
                                       screen(end - dir * 10.f - cross_axis * 3.5f), ink);
            if (active)
                draw.AddText(cyui::boldFont(), 14, screen(end + dir * 10.f - glm::vec2(4, 7)), ink, labels[axis]);
        }
        draw.AddCircleFilled(*middle, 3.7f, p.text, 16);
        if (moving) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            const int axis = moving->axis;
            if (moving->tool == GizmoTool::scale)
                ImGui::SetTooltip("%s   %.3f×   ·   Shift snaps", labels[axis], moving->current.scale[axis]);
            else if (moving->tool == GizmoTool::rotate)
                ImGui::SetTooltip("%s   Rotate   ·   Shift snaps to 15°", labels[axis]);
            else ImGui::SetTooltip("%s  %+.3f m   ·   Shift snaps", labels[axis],
                                   moving->current.position[axis] - moving->initial.position[axis]);
        } else if (nearest >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return moving.has_value() || nearest >= 0;
    }
