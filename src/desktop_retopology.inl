// SPDX-License-Identifier: GPL-3.0-or-later

    void reset_cage_selection() {
        retopo_corners.clear();
        retopo_point.reset();
        retopo_face.reset();
        retopo_drag.reset();
    }

    void retopo_tools(const Object* selected, const Scene& scene) {
        const auto* draft = scene.retopology.get();
        if (!draft) {
            if (!selected) {
                label("Select a target mesh in the scene.");
                return;
            }
            section_title("Reference surface");
            ImGui::TextWrapped("%s", selected->name.c_str());
            const auto cage = std::ranges::find(scene.objects, retopo_source, &Object::id);
            if (cage == scene.objects.end() || cage->id == selected->id) retopo_source = 0;
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##retopo-source", retopo_source ? cage->name.c_str() : "Empty cage")) {
                if (ImGui::Selectable("Empty cage", !retopo_source)) retopo_source = 0;
                for (const auto& object : scene.objects) {
                    if (object.id == selected->id) continue;
                    ImGui::PushID(std::to_string(object.id).c_str());
                    if (ImGui::Selectable(object.name.c_str(), retopo_source == object.id)) retopo_source = object.id;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (cyui::primaryButton("Start cage", {-1, 32})) {
                Json args{{"target", selected->id}, {"expected_document_stamp", scene.document_stamp}};
                if (retopo_source) args["cage"] = retopo_source;
                if (invoke("retopo.start", std::move(args), "Cage created")) reset_cage_selection();
            }
            ImGui::Spacing();
            ImGui::Separator();
            section_title("Automatic retopology");
            property_label("Target faces");
            ImGui::DragInt("##quad-count", &retopo_auto_faces, 8.f, 16, 250000, "%d", ImGuiSliderFlags_AlwaysClamp);
            ImGui::Checkbox("Symmetry", &retopo_symmetry);
            ImGui::Checkbox("Preserve sharp edges", &retopo_keep_sharp);
            ImGui::Checkbox("Hide reference on finish", &retopo_hide_target);
            ImGui::BeginDisabled(file_job.valid());
            if (cyui::ghostButton("Run QuadriFlow", {-1, 30}))
                start_task("retopo.auto", {{"target", selected->id}, {"faces", retopo_auto_faces},
                    {"symmetry", retopo_symmetry}, {"preserve_sharp", retopo_keep_sharp}, {"hide_target", retopo_hide_target},
                    {"expected_document_stamp", scene.document_stamp}}, "QuadriFlow");
            ImGui::EndDisabled();
            return;
        }
        const auto target = std::ranges::find(scene.objects, draft->target, &Object::id);
        if (target == scene.objects.end()) return;
        section_title("Cage");
        if (!selected || selected->id != target->id) ImGui::TextWrapped("%s", target->name.c_str());
        const auto quads = std::ranges::count(draft->faces, 4, &MeshFace::size);
        ImGui::Text("%zu points   %zd quads", draft->points.size(), quads);
        if (static_cast<std::size_t>(quads) != draft->faces.size())
            ImGui::Text("%zu triangles", draft->faces.size() - static_cast<std::size_t>(quads));
        bool visible = target->visible;
        if (ImGui::Checkbox("Show reference", &visible))
            invoke("object.visibility", {{"id", target->id}, {"visible", visible}}, visible ? "Reference visible" : "Reference hidden");
        ImGui::Spacing();
        constexpr const char* names[]{"Quad draw", "Grid patch", "Move"};
        const auto width = (ImGui::GetContentRegionAvail().x - 8.f) / 3.f;
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine(0, 4);
            const auto tool = static_cast<RetopoTool>(i);
            if (underline_tab(names[i], retopo_tool == tool, {width, 28}) && retopo_tool != tool) {
                retopo_tool = tool;
                reset_cage_selection();
            }
        }
        if (retopo_tool == RetopoTool::move) {
            label("Drag a point along the surface.");
            ImGui::Checkbox("Weld on snap", &retopo_weld);
        } else {
            ImGui::Text("%zu / 4 corners", retopo_corners.size());
            label("Click corners in perimeter order.");
        }
        label("Ctrl-click selects a face. Delete removes it.");
        const auto action = [&](const char* tool, Json params, const char* title) {
            params["expected_document_stamp"] = scene.document_stamp;
            return invoke(tool, std::move(params), title);
        };
        if (retopo_tool == RetopoTool::grid) {
            property_label("Columns");
            ImGui::DragInt("##patch-columns", &retopo_columns, .3f, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
            property_label("Rows");
            ImGui::DragInt("##patch-rows", &retopo_rows, .3f, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
        } else if (retopo_tool == RetopoTool::quads && retopo_corners.size() == 3) {
            if (cyui::ghostButton("Create triangle") &&
                action("retopo.face_add", {{"points", retopo_corners}}, "Triangle created")) retopo_corners.clear();
        }
        if (retopo_face && cyui::ghostButton("Remove selected face") &&
            action("retopo.face_remove", {{"face", *retopo_face}}, "Face removed")) retopo_face.reset();
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Surface and relaxation")) {
            if (retopo_settings.lock() != scene.retopology) {
                retopo_settings = scene.retopology;
                retopo_name.fill(0);
                std::copy_n(draft->name.begin(), std::min(draft->name.size(), retopo_name.size() - 1), retopo_name.begin());
                retopo_offset = draft->offset;
            }
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##cage-name", "Cage name", retopo_name.data(), retopo_name.size());
            property_label("Offset (m)");
            ImGui::DragFloat("##cage-offset", &retopo_offset, .001f, -10.f, 10.f, "%.4f", ImGuiSliderFlags_AlwaysClamp);
            if (cyui::ghostButton("Apply cage settings"))
                action("retopo.configure", {{"name", retopo_name.data()}, {"offset", retopo_offset}}, "Cage settings updated");
            property_label("Iterations");
            ImGui::DragInt("##relax-iterations", &retopo_iterations, .3f, 1, 24, "%d", ImGuiSliderFlags_AlwaysClamp);
            property_label("Strength");
            ImGui::SliderFloat("##relax-strength", &retopo_relax_factor, 0, 1, "%.2f");
            ImGui::Checkbox("Preserve cage boundary", &retopo_keep_boundary);
            ImGui::BeginDisabled(draft->faces.empty() || file_job.valid());
            if (cyui::ghostButton("Relax cage")) start_task("retopo.relax",
                {{"iterations", retopo_iterations}, {"factor", retopo_relax_factor}, {"keep_boundary", retopo_keep_boundary},
                 {"expected_document_stamp", scene.document_stamp}}, "Relax cage");
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(draft->points.empty() || file_job.valid());
            if (cyui::ghostButton("Resnap to surface")) start_task("retopo.reproject",
                {{"expected_document_stamp", scene.document_stamp}}, "Resnap cage");
            ImGui::EndDisabled();
        }
        ImGui::Separator();
        ImGui::Checkbox("Hide reference on finish", &retopo_hide_target);
        ImGui::BeginDisabled(draft->faces.empty() || file_job.valid());
        if (cyui::primaryButton("Finish cage", {-1, 31}) &&
            action("retopo.finish", {{"hide_target", retopo_hide_target}}, "Editable cage created")) reset_cage_selection();
        ImGui::EndDisabled();
        if (cyui::ghostButton("Discard cage") &&
            action("retopo.discard", Json::object(), "Cage discarded")) reset_cage_selection();
    }

    bool retopo_pointer(const ViewRect& rect, const ViewCamera& view, const Scene& scene, bool over) {
        if (mode != Mode::retopo || !scene.retopology) {
            retopo_target = 0;
            reset_cage_selection();
            return false;
        }
        const auto& draft = *scene.retopology;
        const auto target = std::ranges::find(scene.objects, draft.target, &Object::id);
        if (target == scene.objects.end()) return false;
        if (retopo_target != draft.target || retopo_point_count > draft.points.size()) reset_cage_selection();
        retopo_target = draft.target;
        retopo_point_count = draft.points.size();
        const auto& io = ImGui::GetIO();
        if (io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape)) reset_cage_selection();
        if (retopo_face && *retopo_face >= draft.faces.size()) retopo_face.reset();
        const auto request = [&](const char* tool, Json args, const char* title, std::uint64_t stamp) {
            args["expected_document_stamp"] = stamp;
            return invoke(tool, std::move(args), title);
        };
        const auto local_origin = object_to_local(*target, view.eye - target->position);
        const auto local_direction = object_to_local(*target, pointer_ray(rect, view, io.MousePos));
        const auto hit = over ? session.surface_for(*target)->ray(local_origin, local_direction) : std::nullopt;
        const auto locate = [&](const Vertex& vertex) {
            return view_point(rect, view, target->position + local_to_object(*target, vertex.position + vertex.normal * draft.offset));
        };
        std::vector<std::optional<ImVec2>> points;
        points.reserve(draft.points.size());
        std::optional<std::uint32_t> nearest;
        float closest = 9.f * 9.f;
        for (std::uint32_t i = 0; i < draft.points.size(); ++i) {
            const auto& vertex = hit && retopo_drag == i ? hit->vertex : draft.points[i];
            points.push_back(locate(vertex));
            if (over && points.back() && retopo_drag != i) {
                const auto x = (*points.back()).x - io.MousePos.x, y = (*points.back()).y - io.MousePos.y;
                if (x * x + y * y < closest) { nearest = i; closest = x * x + y * y; }
            }
        }
        auto& draw = *ImGui::GetWindowDrawList();
        const auto& p = cyui::palette();
        draw.PushClipRect({rect.x, rect.y}, {rect.x + rect.width, rect.y + rect.height}, true);
        std::optional<std::uint32_t> hovered_face;
        float face_depth = std::numeric_limits<float>::max();
        const auto contains = [&](ImVec2 a, ImVec2 b, ImVec2 c) {
            const auto edge = [&](ImVec2 first, ImVec2 second) {
                return (second.x - first.x) * (io.MousePos.y - first.y) - (second.y - first.y) * (io.MousePos.x - first.x);
            };
            const auto d0 = edge(a, b), d1 = edge(b, c), d2 = edge(c, a);
            return (d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0);
        };
        for (std::uint32_t i = 0; i < draft.faces.size(); ++i) {
            const auto& face = draft.faces[i];
            std::array<ImVec2, 4> on_screen{};
            bool shown = true;
            vec3 center(0);
            for (unsigned c = 0; c < face.size; ++c) {
                const auto corner = face.vertices[c];
                if (!points[corner]) { shown = false; break; }
                on_screen[c] = *points[corner];
                center += draft.points[corner].position;
            }
            if (!shown) continue;
            const auto ink = retopo_face == i ? p.accentHover : cyui::rgb(0x93d8ed);
            draw.AddConvexPolyFilled(on_screen.data(), face.size, cyui::alpha(ink, retopo_face == i ? .30f : .12f));
            for (unsigned c = 0; c < face.size; ++c) {
                const auto& from = on_screen[c];
                const auto& to = on_screen[(c + 1) % face.size];
                draw.AddLine(from, to, cyui::alpha(p.bg0, .86f), 3.1f);
                draw.AddLine(from, to, ink, 1.25f);
            }
            if (over && io.KeyCtrl &&
                (contains(on_screen[0], on_screen[1], on_screen[2]) ||
                 (face.size == 4 && contains(on_screen[0], on_screen[2], on_screen[3])))) {
                const auto delta = center / static_cast<float>(face.size) - local_origin;
                const auto depth = glm::dot(delta, delta);
                if (depth < face_depth) { hovered_face = i; face_depth = depth; }
            }
        }
        for (std::uint32_t i = 0; i < points.size(); ++i) if (points[i]) {
            const bool pending = std::ranges::find(retopo_corners, i) != retopo_corners.end();
            draw.AddCircleFilled(*points[i], nearest == i || pending || retopo_point == i ? 5.f : 3.f,
                pending || retopo_point == i ? p.accentHover : nearest == i ? p.text : cyui::rgb(0xa6dcf1), 16);
        }
        for (std::size_t i = 1; i < retopo_corners.size(); ++i) {
            const auto& a = points[retopo_corners[i - 1]];
            const auto& b = points[retopo_corners[i]];
            if (a && b) draw.AddLine(*a, *b, p.accentHover, 2.4f);
        }
        if (hit && retopo_tool != RetopoTool::move && !io.KeyCtrl) {
            const auto preview = nearest ? points[*nearest] : locate(hit->vertex);
            if (preview) {
                draw.AddCircle(*preview, 7, p.accentHover, 18, 1.5f);
                if (!retopo_corners.empty()) if (const auto& a = points[retopo_corners.back()])
                    draw.AddLine(*a, *preview, p.accentHover, 1.8f);
            }
        }
        draw.PopClipRect();

        if (retopo_drag && (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || retopo_move_stamp != scene.document_stamp)) {
            if (retopo_move_stamp == scene.document_stamp) {
                if (retopo_weld && nearest) {
                    if (request("retopo.point_merge", {{"from", *retopo_drag}, {"to", *nearest}},
                                "Cage points welded", retopo_move_stamp)) reset_cage_selection();
                } else if (hit)
                    request("retopo.point_move", {{"point", *retopo_drag}, {"origin", coordinates(local_origin)},
                        {"direction", coordinates(local_direction)}}, "Cage point moved", retopo_move_stamp);
            }
            retopo_drag.reset();
        }
        if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
            if (retopo_face && request("retopo.face_remove", {{"face", *retopo_face}}, "Face removed", scene.document_stamp))
                retopo_face.reset();
            else if (!retopo_face && retopo_point &&
                request("retopo.point_remove", {{"point", *retopo_point}}, "Point removed", scene.document_stamp)) reset_cage_selection();
        }
        if (!over || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return over || retopo_drag.has_value();
        if (io.KeyCtrl) {
            retopo_face = hovered_face;
            retopo_point.reset();
            return true;
        }
        retopo_face.reset();
        if (retopo_tool == RetopoTool::move) {
            retopo_point = nearest;
            retopo_drag = nearest;
            retopo_move_stamp = scene.document_stamp;
            return true;
        }
        auto stamp = scene.document_stamp;
        if (!nearest && hit && request("retopo.point_add", {{"origin", coordinates(local_origin)},
                                                           {"direction", coordinates(local_direction)}}, "Cage point added", stamp)) {
            nearest = static_cast<std::uint32_t>(draft.points.size());
            stamp = session.document_stamp();
        }
        if (!nearest) return true;
        const auto exists = std::ranges::find(retopo_corners, *nearest);
        if (exists != retopo_corners.end()) {
            retopo_corners.erase(exists);
            return true;
        }
        if (retopo_corners.size() >= 4) retopo_corners.clear();
        retopo_corners.push_back(*nearest);
        if (retopo_corners.size() == 4) {
            const bool done = retopo_tool == RetopoTool::grid ?
                request("retopo.grid_patch", {{"corners", retopo_corners}, {"columns", retopo_columns}, {"rows", retopo_rows}},
                        "Quad patch created", stamp) :
                request("retopo.face_add", {{"points", retopo_corners}}, "Quad created", stamp);
            if (done) retopo_corners.clear();
        }
        return true;
    }
