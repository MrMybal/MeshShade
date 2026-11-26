// SPDX-License-Identifier: GPL-3.0-or-later

enum class Icon { brand, cursor, vertex, edge, face, cube, sphere, graph, sketch, building,
                  add, search, frame, move, panels, spark, image, down, solid, path, orbit,
                  inflate, clay, flatten, smooth, mask, pinch, crease,
                  brush, eraser, up, eye, eye_off, lock, copy, trash };

void draw_icon(ImDrawList& draw, Icon icon, ImVec2 center, ImU32 ink, float size = 18) {
    const float scale = size / 20;
    const auto point = [&](float x, float y) { return ImVec2{center.x + x * scale, center.y + y * scale}; };
    const float weight = std::max(1.05f, 1.55f * scale);
    const auto line = [&](float a, float b, float x, float y) { draw.AddLine(point(a, b), point(x, y), ink, weight); };
    const auto circle = [&](float x, float y, float r) { draw.AddCircle(point(x, y), r * scale, ink, 24, weight); };
    const auto dot = [&](float x, float y, float r = 1.7f) { draw.AddCircleFilled(point(x, y), r * scale, ink, 12); };
    const auto box = [&](float a, float b, float x, float y, float r = 1.5f) {
        draw.AddRect(point(a, b), point(x, y), ink, r * scale, 0, weight);
    };
    const auto shape = [&](std::initializer_list<ImVec2> points, bool close = false) {
        ImVec2 pixels[12];
        int i = 0;
        for (auto p : points) pixels[i++] = point(p.x, p.y);
        draw.AddPolyline(pixels, i, ink, close ? ImDrawFlags_Closed : ImDrawFlags_None, weight);
    };
    switch (icon) {
    case Icon::brush:
        shape({{-6, 4}, {4, -7}, {7, -7}, {7, -4}, {-3, 6}});
        draw.AddTriangleFilled(point(-5, 3), point(-8, 8), point(-1, 6), ink);
        break;
    case Icon::eraser:
        shape({{-8, 2}, {-1, -7}, {7, -1}, {1, 6}, {-3, 6}}, true);
        line(-4, -3, 3, 3); line(1, 6, 8, 6);
        break;
    case Icon::up:
        shape({{-5, 2}, {0, -3}, {5, 2}});
        break;
    case Icon::eye:
    case Icon::eye_off:
        shape({{-8, 0}, {-4, -4}, {0, -5}, {4, -4}, {8, 0}, {4, 4}, {0, 5}, {-4, 4}}, true);
        if (icon == Icon::eye) dot(0, 0, 2); else line(-7, 6, 7, -6);
        break;
    case Icon::lock:
        box(-5, -1, 5, 7); shape({{-3, -1}, {-3, -5}, {0, -7}, {3, -5}, {3, -1}}); dot(0, 3);
        break;
    case Icon::copy:
        shape({{-2, -7}, {-7, -7}, {-7, 3}, {-3, 3}}); box(-3, -3, 7, 7);
        break;
    case Icon::trash:
        shape({{-5, -3}, {-4, 7}, {4, 7}, {5, -3}}); line(-7, -4, 7, -4);
        shape({{-2, -4}, {-2, -7}, {2, -7}, {2, -4}});
        break;
    case Icon::brand:
        shape({{-7, 6}, {-7, -5}, {0, 0}, {7, -5}, {7, 6}});
        shape({{-7, -5}, {0, -9}, {7, -5}});
        line(0, 0, 0, 8);
        line(-7, 6, 0, 9);
        line(7, 6, 0, 9);
        break;
    case Icon::cursor:
        shape({{-6, -8}, {-6, 6}, {-1, 2}, {3, 8}, {5, 6}, {2, 1}, {7, 1}}, true);
        break;
    case Icon::vertex:
        shape({{-7, 6}, {1, -7}, {7, 6}}, true);
        for (auto p : {ImVec2{-7, 6}, ImVec2{1, -7}, ImVec2{7, 6}}) dot(p.x, p.y, 2);
        break;
    case Icon::edge:
        shape({{-7, 6}, {1, -7}, {7, 6}}, true);
        draw.AddLine(point(-7, 6), point(7, 6), ink, weight * 2);
        break;
    case Icon::face:
        draw.AddTriangleFilled(point(-7, 6), point(1, -7), point(7, 6), cyui::alpha(ink, 0.28f));
        shape({{-7, 6}, {1, -7}, {7, 6}}, true);
        break;
    case Icon::cube:
        shape({{0, -8}, {7, -4}, {7, 4}, {0, 8}, {-7, 4}, {-7, -4}}, true);
        shape({{-7, -4}, {0, 0}, {7, -4}});
        line(0, 0, 0, 8);
        break;
    case Icon::sphere:
        circle(0, 0, 7);
        line(-6, 3, 6, -3);
        break;
    case Icon::graph:
        shape({{-6, -5}, {-1, -5}, {3, 5}, {6, 5}});
        dot(-6, -5, 2.8f);
        dot(6, 5, 2.8f);
        break;
    case Icon::sketch:
        shape({{-7, -6}, {7, -6}, {7, 5}, {-7, 5}}, true);
        circle(0, -.5f, 3);
        break;
    case Icon::building:
        shape({{-7, 7}, {-7, -6}, {4, -6}, {4, 1}, {8, 1}, {8, 7}}, true);
        line(-3, -2, .5f, -2);
        line(-3, 2, .5f, 2);
        break;
    case Icon::add: line(-6, 0, 6, 0); line(0, -6, 0, 6); break;
    case Icon::search: circle(-2, -2, 4.8f); line(1.4f, 1.4f, 6.5f, 6.5f); break;
    case Icon::frame:
        shape({{-7, -3}, {-7, -7}, {-3, -7}});
        shape({{3, -7}, {7, -7}, {7, -3}});
        shape({{-7, 3}, {-7, 7}, {-3, 7}});
        shape({{3, 7}, {7, 7}, {7, 3}});
        circle(0, 0, 2.6f);
        break;
    case Icon::move:
        line(-8, 0, 8, 0);
        line(0, -8, 0, 8);
        shape({{-5, -3}, {-8, 0}, {-5, 3}});
        shape({{5, -3}, {8, 0}, {5, 3}});
        shape({{-3, -5}, {0, -8}, {3, -5}});
        shape({{-3, 5}, {0, 8}, {3, 5}});
        break;
    case Icon::panels: box(-8, -6, 8, 6); line(2, -6, 2, 6); break;
    case Icon::spark:
        shape({{0, -8}, {2, -2}, {8, 0}, {2, 2}, {0, 8}, {-2, 2}, {-8, 0}, {-2, -2}}, true);
        break;
    case Icon::image:
        box(-8, -6, 8, 6);
        shape({{-7, 4}, {-2, -.5f}, {1, 2}, {4, -2}, {8, 2}});
        dot(-4, -3, 1);
        break;
    case Icon::down: shape({{-4, -2}, {0, 2}, {4, -2}}); break;
    case Icon::solid:
        draw.AddCircleFilled(point(0, 0), 6.6f * scale, cyui::alpha(ink, 0.32f), 24);
        circle(0, 0, 6.6f);
        break;
    case Icon::path:
        circle(0, 0, 5);
        for (auto p : {ImVec2{0, -1}, ImVec2{0, 1}, ImVec2{-1, 0}, ImVec2{1, 0}})
            line(p.x * 7, p.y * 7, p.x * 9, p.y * 9);
        break;
    case Icon::orbit:
        circle(0, 0, 6);
        shape({{-8, 2}, {-4, 3}, {2, 1}, {7, -2}, {8, -4}});
        break;
    case Icon::inflate:
        shape({{-8, 5}, {-5, 4}, {-3, .5f}, {0, -2}, {3, .5f}, {5, 4}, {8, 5}});
        line(0, -4, 0, -8);
        break;
    case Icon::clay:
        shape({{-8, 6}, {-5, -1}, {0, -6}, {5, -1}, {8, 6}}, true);
        shape({{-5, 3}, {0, -2}, {5, 3}});
        break;
    case Icon::flatten: shape({{-8, 4}, {-4, -2}, {4, -2}, {8, 4}}); line(-7, -6, 7, -6); break;
    case Icon::smooth:
        draw.AddBezierCubic(point(-8, 3), point(-3, -12), point(2, 12), point(8, -3), ink, weight, 16);
        break;
    case Icon::mask:
        circle(0, 0, 7);
        draw.PathArcTo(point(0, 0), 6.9f * scale, -1.5708f, 1.5708f, 16);
        draw.PathFillConvex(cyui::alpha(ink, 0.65f));
        break;
    case Icon::pinch: shape({{-8, -5}, {-3, 0}, {-8, 5}}); shape({{8, -5}, {3, 0}, {8, 5}}); break;
    case Icon::crease: shape({{-8, -3}, {-3, -3}, {0, 6}, {3, -3}, {8, -3}}); break;
    }
}

bool icon_button(const char* id, Icon icon, const char* tooltip, bool active = false, ImVec2 size = {34, 34},
                 bool raised = false) {
    const auto& p = cyui::palette();
    ImGui::PushStyleColor(ImGuiCol_Button, cyui::vec(active ? p.selection : raised ? p.bg3 : cyui::alpha(p.bg2, 0)));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, cyui::vec(p.bg4));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, cyui::vec(p.accentDim));
    const bool pressed = ImGui::Button(id, size);
    ImGui::PopStyleColor(3);
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    auto& draw = *ImGui::GetWindowDrawList();
    draw_icon(draw, icon, {(a.x + b.x) * .5f, (a.y + b.y) * .5f},
              ImGui::GetColorU32(cyui::vec(active ? p.accent : p.textDim)));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tooltip);
    return pressed;
}
