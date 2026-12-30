// SPDX-License-Identifier: GPL-3.0-or-later
// Inside Editor. The only persisted geometry is the BIM wall. Guides and
// the horizontal section are derived from exactly the same candidate as the mesh.
    struct DoorDrag {
        std::uint64_t revision;
        int handle; // -1 / +1 for the jambs, 0 for translation
        double start;
    };
    std::optional<DoorDrag> door_drag;
    std::optional<Scene> door_preview;
    std::uint64_t door_serial{};
    bool door_locked = true, door_guides = true, door_section = false, door_tools = true, door_fault = false;
    static constexpr ImU32 lane_ink = IM_COL32(255, 190, 75, 255);
    static constexpr ImU32 fault_ink = IM_COL32(255, 110, 93, 255);
    static constexpr ImU32 clear_ink = IM_COL32(103, 226, 182, 255);
    static constexpr ImU32 paper_ink = IM_COL32(235, 239, 245, 255);
    static constexpr ImU32 panel_ink = IM_COL32(22, 30, 42, 244);

    void apply_door(const Scene& scene, double width, double centre) {
        const auto& p = active_bay(scene,freight.destination);
        if (width == p.width && centre == p.centre) return;
        invoke("plan.apply", {{"expected_revision", scene.revision},
            {"changes", Json::array({{{"id", p.opening}, {"width", width}, {"center_from_start", centre}}})}},
            "Passage recalculé");
    }

    static float passage_distance(const Plan& p) {
        return static_cast<float>(std::max(p.width * 2.3, p.head * 3.1));
    }

    void reset_door_drag() {
        door_drag.reset();
        door_preview.reset();
    }

    void door_inspector(const Scene& scene, const Object* object, const UiCommand& direct) {
        if (!scene.plan) {
            workspaces.bim(object, direct);
            return;
        }
        if (scene.plan->facility && facility_inspector(scene)) return;
        const float w = (ImGui::GetContentRegionAvail().x - 6) * .5f;
        if (underline_tab("Préconception", door_tools, {w, 28})) door_tools = true;
        ImGui::SameLine(0, 6);
        if (underline_tab("BIM", !door_tools, {w, 28})) door_tools = false;
        ImGui::Spacing();
        if (!door_tools) {
            workspaces.bim(object, direct);
            return;
        }
        const auto& p = active_bay(door_preview ? *door_preview : scene,freight.destination);
        const bool selected = scene.selected == p.object;
        const auto focus = [&] {
            if (!selected) invoke("object.select", {{"id", p.object}});
            door_guides = true;
        };
        ImGui::Text("%s   /   %s   /   %s", p.frame.c_str(), p.level.c_str(), p.opening.c_str());
        ImGui::TextDisabled("Mur %s    |    Z %.2f m    |    %.0f°", p.wall.c_str(), p.start.z, p.yaw);
        ImGui::Spacing();
        if (tab_button("Face", false, {w, 28})) {
            focus();
            door_section = false;
            orbit.yaw = glm::radians(static_cast<float>(p.yaw - 90));
            orbit.pitch = 0;
            orbit.target = p.world(p.length * .5, 0, p.height * .5);
            orbit.distance = std::clamp(static_cast<float>(std::max(1.375 * p.length, 2. * p.height)), closest_view, farthest_view);
            if (scene.plan->facility) {
                orbit.target=p.world(p.centre,0,(p.head+p.sill)*.5);
                orbit.distance=passage_distance(p);
            }
            save_camera({}, true);
        }
        ImGui::SameLine(0, 6);
        if (tab_button("Coupe du seuil", door_section, {w, 28})) {
            focus();
            door_section = !door_section;
        }
        ImGui::Checkbox("Afficher les repères", &door_guides);
        if (!door_guides) door_section = false;
        ImGui::Separator();
        ImGui::Spacing();
        section_title("Porte de livraison");
        ImGui::Checkbox("Verrouiller le centre", &door_locked);
        const auto dimension = [&](const char* title, double value, bool width) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(title);
            ImGui::SameLine(w + 6);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputDouble(width ? "##door-width" : "##door-centre", &value, 0, 0, "%.3f",
                                   ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll))
                apply_door(scene, width ? value : p.width, width ? p.centre : value);
        };
        dimension("Largeur (m)", p.width, true);
        ImGui::BeginDisabled(door_locked);
        dimension("Centre (m)", p.centre, false);
        ImGui::EndDisabled();
        ImGui::TextDisabled("Entrée pour appliquer");
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        section_title("Contrôle du seuil");
        ImGui::Text("Voie %s    /    Charge %s", p.route.c_str(), p.load.c_str());
        ImGui::Text("Passage utile     %.2f × %.2f m", p.width, p.head - p.sill);
        ImGui::Text("Gabarit requis    %.2f × %.2f m", 2 * p.half_width, p.top - p.bottom);
        ImGui::Spacing();
        if (!door_is_open(p)) ImGui::TextColored(cyui::vec(fault_ink), "Porte fermée");
        else if (p.clear()) ImGui::TextColored(cyui::vec(clear_ink), "Passage libre");
        else {
            ImGui::PushStyleColor(ImGuiCol_Text, cyui::vec(fault_ink));
            if (ImGui::Selectable("Conflit au seuil", door_fault)) {
                focus();
                door_fault = !door_fault;
            }
            ImGui::PopStyleColor();
        }
        ImGui::Text("Gauche %+.3f m    Droite %+.3f m", p.left_gap(), p.right_gap());
        ImGui::Text("Bas %+.2f m    Haut %+.2f m", p.bottom - p.sill, p.head - p.top);
        if (!p.clear()) {
            const double deficit = p.missing_width();
            if (deficit > 0) ImGui::Text("Manque latéral    %.2f m", deficit);
            if (cyui::ghostButton("Voir le conflit en coupe")) { focus(); door_section = door_fault = true; }
        }
        ImGui::Spacing();
        ImGui::TextDisabled("%s",scene.plan->facility?"Trajet complet dans Desserte.":"Seul le mur lié est contrôlé.");
    }

    static bool door_is_open(const Plan& p) {
        return p.definition.at("openings").at(0).value("open",true);
    }

    static void door_tag(ImDrawList& draw, ImVec2 centre, ImU32 ink, const char* text, float size = 16) {
        auto* font = cyui::boldFont();
        const auto extent = font->CalcTextSizeA(size, 10000, 0, text);
        const ImVec2 origin{centre.x - extent.x * .5f, centre.y - extent.y * .5f};
        draw.AddRectFilled({origin.x - 9, origin.y - 5}, {origin.x + extent.x + 9, origin.y + extent.y + 5}, panel_ink, 5);
        draw.AddText(font, size, origin, ink, text);
    }

    static void door_measure(ImDrawList& draw, ImVec2 a, ImVec2 b, double span, ImU32 ink) {
        draw.AddLine(a, b, ink, 1.6f);
        for (auto v : {a, b}) draw.AddLine({v.x, v.y - 7}, {v.x, v.y + 7}, ink, 2);
        char caption[64];
        std::snprintf(caption, sizeof caption, "%.2f m", span);
        door_tag(draw, {(a.x + b.x) * .5f, (a.y + b.y) * .5f}, ink, caption);
    }

    static void door_status(ImDrawList& draw, const ViewRect& rect, const Plan& p) {
        char status[160];
        const double missing = p.missing_width();
        if (!door_is_open(p)) std::snprintf(status,sizeof status,"Conflit     /     Porte fermée");
        else if (p.clear()) std::snprintf(status, sizeof status, "Passage libre     /     Jeu minimal sur les côtés   %+.2f m",
                                     std::min(p.left_gap(), p.right_gap()));
        else if (missing > 0) std::snprintf(status, sizeof status, "Conflit     /     Il manque %.2f m au total", missing);
        else std::snprintf(status, sizeof status, "Conflit     /     Contact avec le bâti");
        door_tag(draw, {rect.x + rect.width * .5f, rect.y + rect.height - 44}, p.clear() && door_is_open(p) ? clear_ink : fault_ink, status, 18);
    }

    // Horizontal section halfway up the envelope. Trim the drawing to the
    // vicinity of the threshold, keeping the same scale along X and Y.
    static void draw_door_section(ImDrawList& draw, const ViewRect& rect, const Plan& p) {
        const float cx = rect.x + rect.width * .5f, cy = rect.y + rect.height * .51f;
        const double extent=std::min(p.length,std::max(16.,p.width+2*std::abs(p.track-p.centre)+4));
        const double scale = std::min(rect.width * .84 / extent, rect.height * .50 / (2 * p.half_depth + p.thickness));
        const auto x = [&](double value) { return cx + static_cast<float>((value - p.track) * scale); };
        const auto y = [&](double value) { return cy - static_cast<float>(value * scale); };
        const double cut = (p.bottom + p.top) * .5;
        draw.AddRectFilled({rect.x, rect.y}, {rect.x + rect.width, rect.y + rect.height}, IM_COL32(30, 39, 51, 255));
        const double interval = std::pow(10., std::ceil(std::log10(26 / scale)));
        const auto grid = IM_COL32(58, 69, 82, 155);
        for (float dx = 0; dx < rect.width * .5f; dx += static_cast<float>(interval * scale))
            for (float s : {-1.f, 1.f}) draw.AddLine({cx + s * dx, rect.y}, {cx + s * dx, rect.y + rect.height}, grid);
        for (float dy = 0; dy < rect.height * .55f; dy += static_cast<float>(interval * scale))
            for (float s : {-1.f, 1.f}) draw.AddLine({rect.x, cy + s * dy}, {rect.x + rect.width, cy + s * dy}, grid);
        char title[128];
        std::snprintf(title, sizeof title, "COUPE HORIZONTALE     /     Z %.3f m     /     Grille %.2g m", p.start.z + cut, interval);
        const float l = x(p.track - p.half_width), r = x(p.track + p.half_width);
        const float near_y = y(-p.thickness * .5), far_y = y(p.thickness * .5);
        const float ya = y(std::max(p.from, p.to)), yb = y(std::min(p.from, p.to));
        draw.AddRectFilled({l, ya}, {r, yb}, IM_COL32(255, 186, 69, 18));
        for (float edge : {l, r, x(p.track)}) {
            for (float t = std::max(ya, rect.y); t < std::min(yb, rect.y + rect.height); t += 16)
                draw.AddLine({edge, t}, {edge, t + 9}, lane_ink, 1.6f);
        }
        door_tag(draw, {cx, rect.y + 85}, paper_ink, title);
        const auto solid = [&](float a, float b) {
            if (a >= b) return;
            draw.AddRectFilled({a, far_y}, {b, near_y}, IM_COL32(211, 207, 193, 255));
            draw.PushClipRect({a, far_y}, {b, near_y}, true);
            for (float t = a - (near_y - far_y); t < b; t += 9)
                draw.AddLine({t, near_y}, {t + near_y - far_y, far_y}, IM_COL32(109, 110, 110, 255), 1.4f);
            draw.PopClipRect();
            const auto u = std::max(a, l), v = std::min(b, r);
            if (u <= v) draw.AddRectFilled({u - 1, far_y}, {v + 1, near_y}, fault_ink);
        };
        if (cut < p.height) {
            if (cut <= p.sill || cut >= p.head) solid(x(0), x(p.length));
            else { solid(x(0), x(p.left())); solid(x(p.right()), x(p.length)); }
        }
        if (!door_is_open(p)) draw.AddRectFilled({x(p.left()),y(p.thickness*.5+.19)},
            {x(p.right()),y(p.thickness*.5+.11)},fault_ink);
        const auto ink = p.clear() && door_is_open(p) ? clear_ink : fault_ink;
        draw.AddRect({l, y(p.half_depth)}, {r, y(-p.half_depth)}, lane_ink, 2.f, 2.f);
        const float direction = p.to > p.from ? -1.f : 1.f;
        const float mid = x(p.track);
        draw.AddTriangleFilled({mid - 10, cy - direction * 6}, {mid + 10, cy - direction * 6}, {mid, cy + direction * 11}, lane_ink);
        door_measure(draw, {l, y(p.half_depth) - 30}, {r, y(p.half_depth) - 30}, 2 * p.half_width, lane_ink);
        door_measure(draw, {x(p.left()), y(-p.half_depth) + 32}, {x(p.right()), y(-p.half_depth) + 32}, p.width, paper_ink);
        for (bool right : {false, true}) {
            char gap[48];
            std::snprintf(gap, sizeof gap, "%+.3f m", right ? p.right_gap() : p.left_gap());
            const float edge = right ? r : l;
            draw.AddLine({edge, cy}, {edge + (right ? 38 : -38), cy - 48}, ink, 1.5f);
            door_tag(draw, {edge + (right ? 65 : -65), cy - 48}, ink, gap);
        }
        door_status(draw, rect, p);
    }
    bool door_overlay(const ViewRect& rect, const ViewCamera& view, const Scene& scene, bool over) {
        const auto& io = ImGui::GetIO();
        if (mode==Mode::architecture && scene.plan && scene.plan->facility && freight.panel!=2) {
            reset_door_drag();
            return facility_overlay(rect,view,scene);
        }
        if (mode != Mode::architecture || !scene.plan || !door_tools || !door_guides) {
            reset_door_drag();
            return false;
        }
        const auto& base = active_bay(scene,freight.destination);
        if (base.clear() || scene.selected != base.object) door_fault = false;
        const auto wall = std::ranges::find(scene.objects, base.object, &Object::id);
        if (wall == scene.objects.end() || !wall->visible) {
            reset_door_drag();
            return false;
        }
        auto& draw = *ImGui::GetWindowDrawList();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || io.AppFocusLost ||
            (door_drag && door_drag->revision != scene.revision)) {
            reset_door_drag();
            door_section = false;
        }
        if (door_section) {
            draw_door_section(draw, rect, base);
            return true;
        }
        // Intersect the mouse ray with the wall's centre plane in the frame
        // of the host. This works from either face and with non-zero yaw.
        const auto axis = base.world(1, 0, 0) - base.start;
        const auto normal = base.world(0, 1, 0) - base.start;
        const glm::dvec3 eye = glm::dvec3(view.eye) - base.start;
        const glm::dvec3 ray = pointer_ray(rect, view, io.MousePos);
        const double denom = glm::dot(normal, ray);
        const double t = std::abs(denom) > 1e-6 ? -glm::dot(normal, eye) / denom : -1;
        const auto hit = eye + ray * t;
        const auto u = glm::dot(hit, axis);
        const bool selected = scene.selected == base.object;
        bool used = door_drag.has_value();
        if (door_drag && t > 0) {
            const auto handle = door_drag->handle;
            const double delta = u - door_drag->start;
            const auto snap = [&](double n) {
                const double factor = io.KeyShift ? 10. : 100.;
                return std::abs(delta) < 1e-6 ? n : std::round(n * factor) / factor;
            };
            const auto width = handle ? std::clamp(snap(base.width + 2 * handle * delta), .001,
                2 * std::min(base.centre, base.length - base.centre)) : base.width;
            const auto centre = handle ? base.centre : std::clamp(snap(base.centre + delta),
                base.width * .5, base.length - base.width * .5);
            if (!door_preview || width != active_bay(*door_preview,freight.destination).width ||
                centre != active_bay(*door_preview,freight.destination).centre) {
                try {
                    Scene next = scene;
                    edit_plan(next, Json::array({{{"id", base.opening}, {"width", width}, {"center_from_start", centre}}}));
                    update_pose_mesh(*std::ranges::find(next.objects, base.object, &Object::id));
                    next.display_revision = (1ULL << 59) | ++door_serial;
                    door_preview = std::move(next);
                } catch (const std::exception& e) {
                    reset_door_drag();
                    error = to_utf8(e.what());
                }
            }
        }
        if (door_drag && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (door_preview && t > 0) {
                const auto& preview=active_bay(*door_preview,freight.destination);
                apply_door(scene,preview.width,preview.centre);
            }
            reset_door_drag();
        }
        const auto& p = door_preview ? active_bay(*door_preview,freight.destination) : base;
        const auto project = [&](double x, double y, double z) {
            return view_point(rect, view, glm::vec3(p.world(x, y, z)));
        };
        const auto line = [&](auto a, auto b, ImU32 color, float weight = 1.5f) {
            if (a && b) draw.AddLine(*a, *b, color, weight);
        };
        const double l = p.track - p.half_width, r = p.track + p.half_width;
        for (double x : {l, p.track, r}) {
            const auto a = project(x, p.from, 0), b = project(x, p.to, 0);
            line(a, b, lane_ink, x == p.track ? 2.5f : 1.f);
        }
        const auto rectangle = [&](double a, double b, double y, double low, double high, ImU32 color, float weight) {
            const auto ll = project(a, y, low), lr = project(b, y, low);
            const auto ul = project(a, y, high), ur = project(b, y, high);
            line(ll, lr, color, weight);
            line(ll, ul, color, weight);
            line(ul, ur, color, weight);
            line(lr, ur, color, weight);
        };
        const auto jamb = selected ? paper_ink : IM_COL32(220, 228, 230, 160);
        rectangle(p.left(), p.right(), 0, p.sill, p.head, jamb, 2.3f);
        for (double d : {-p.half_depth, p.half_depth})
            rectangle(l, r, d, p.bottom, p.top, IM_COL32(255, 190, 75, 135), 1.4f);
        for (double x : {l, r}) for (double z : {p.bottom, p.top})
            line(project(x, -p.half_depth, z), project(x, p.half_depth, z), lane_ink);
        const auto hatch = [&](double a, double b, double low, double high) {
            if (a > b + Plan::tolerance || low > high) return;
            const auto ll = project(a, 0, low), lr = project(b, 0, low);
            const auto ul = project(a, 0, high), ur = project(b, 0, high);
            if (!ll || !lr || !ul || !ur) return;
            draw.AddQuadFilled(*ll, *lr, *ur, *ul, IM_COL32(255, 86, 74, door_fault ? 190 : 110));
            rectangle(a, b, 0, low, high, fault_ink, 2);
            const double pitch = std::max((b - a + high - low) / 48, .16);
            for (double s = pitch; s < b - a + high - low; s += pitch) {
                const double i = std::max(0., s - high + low), j = std::min(s, b - a);
                line(project(a + i, 0, low + s - i), project(a + j, 0, low + s - j), fault_ink);
            }
        };
        rectangle(l, r, 0, p.bottom, p.top, lane_ink, 2);
        if (!p.clear()) {
            if (door_fault) {
                const auto hit_point = p.first_contact();
                char caption[160];
                std::snprintf(caption, sizeof caption, "Premier contact     /     X %.2f     Y %.2f     Z %.2f m",
                    hit_point.x, hit_point.y, hit_point.z);
                door_tag(draw, {rect.x + rect.width * .5f, rect.y + 88}, fault_ink, caption);
            }
            hatch(l, std::min(r, p.left()), p.bottom, std::min(p.height, p.top));
            hatch(std::max(l, p.right()), r, p.bottom, std::min(p.height, p.top));
            if (p.bottom <= p.sill + Plan::tolerance) hatch(l, r, p.bottom, std::min(p.sill, p.top));
            if (p.top >= p.head - Plan::tolerance) hatch(l, r, std::max(p.head, p.bottom), std::min(p.top, p.height));
        }
        const auto a = project(p.left(), 0, p.head + p.height * .18);
        const auto b = project(p.right(), 0, p.head + p.height * .18);
        if (a && b) {
            line(a, project(p.left(), 0, p.head), jamb);
            line(b, project(p.right(), 0, p.head), jamb);
            door_measure(draw, *a, *b, p.width, paper_ink);
        }
        const auto ga = project(l, 0, -p.height * .15), gb = project(r, 0, -p.height * .15);
        if (ga && gb) door_measure(draw, *ga, *gb, 2 * p.half_width, lane_ink);
        if (auto centre = project(p.track, 0, (p.top + p.bottom) * .5))
            door_tag(draw, *centre, lane_ink, "GABARIT DE PASSAGE");
        int hovered = 2;
        for (int h : {-1, 1, 0}) {
            if (!selected || (h == 0 && door_locked)) continue;
            const auto pt = project(p.centre + h * p.width * .5, 0, p.sill + .81 * (p.head - p.sill));
            if (!pt) continue;
            const bool hot = over && std::hypot(pt->x - io.MousePos.x, pt->y - io.MousePos.y) < 14;
            if (hot) hovered = h;
            draw.AddCircleFilled(*pt, 10, panel_ink);
            draw.AddCircle(*pt, 10, hot ? lane_ink : paper_ink, 24, 2);
            draw.AddLine({pt->x - 5, pt->y}, {pt->x + 5, pt->y}, paper_ink, 2);
            if (!h) draw.AddLine({pt->x, pt->y - 5}, {pt->x, pt->y + 5}, paper_ink, 2);
        }
        if (selected) {
            for (bool right : {false, true}) {
                const auto edge = project(right ? r : l, 0, (p.bottom + p.top) * .5);
                if (!edge) continue;
                char caption[48];
                const auto gap = right ? p.right_gap() : p.left_gap();
                std::snprintf(caption, sizeof caption, "%+.3f m", gap);
                const auto color = gap <= Plan::tolerance ? fault_ink : clear_ink;
                const float side = (glm::dot(normal, eye) < 0) == right ? 1.f : -1.f;
                const ImVec2 tip{edge->x + 57 * side, edge->y - 26};
                draw.AddLine(*edge, tip, color, 1.7f);
                draw.AddCircleFilled(*edge, 3, color);
                door_tag(draw, {tip.x + 37 * side, tip.y}, color, caption);
            }
        }
        door_status(draw, rect, p);
        if (door_drag || hovered != 2) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (!door_drag && hovered != 2)
            ImGui::SetTooltip("%s   /   Maj pour un pas de 10 cm", hovered ? "Redimensionner" : "Déplacer");
        if (!used && over && t > 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (hovered != 2) {
                door_drag = DoorDrag{scene.revision, hovered, u};
                return true;
            }
            if (!p.clear() && u >= l && u <= r && hit.z >= p.bottom && hit.z <= p.top &&
                (u <= p.left() || u >= p.right() || hit.z <= p.sill || hit.z >= p.head)) {
                invoke("object.select", {{"id", p.object}});
                inspector_tab = 0;
                door_fault = true;
                return true;
            }
            if (u >= p.left() && u <= p.right() && hit.z >= p.sill && hit.z <= p.head) {
                invoke("object.select", {{"id", p.object}});
                inspector_tab = 0;
                return true;
            }
        }
        return used;
    }
