// SPDX-License-Identifier: GPL-3.0-or-later
#include "sketch_editor.hpp"

#include <cyui/Core.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace meshshade {
namespace {
using cymcp::Json;
using glm::vec2;

constexpr int point_limit = 128;
constexpr char title[] = "Sketch editor";
struct Constraint {
    const char* label;
    const char* key;
    int points;
    enum Value { none, point, length, angle } value = none;
};
constexpr Constraint constraints[]{
    {"Fix point", "fixed", 1, Constraint::point}, {"Coincident", "coincident", 2},
    {"Horizontal", "horizontal", 2}, {"Vertical", "vertical", 2},
    {"Distance", "distance", 2, Constraint::length}, {"Radius", "radius", 2, Constraint::length},
    {"Midpoint", "midpoint", 3}, {"Parallel", "parallel", 4},
    {"Perpendicular", "perpendicular", 4}, {"Equal length", "equal_length", 4},
    {"Signed angle", "angle", 4, Constraint::angle},
    {"Point on line", "on_line", 3}, {"Point on circle", "on_circle", 3},
    {"Line–circle tangent", "tangent_line_circle", 4},
};

vec2 xy(const Json& entry) {
    if (!entry.is_array() || entry.size() != 2 || !entry[0].is_number() || !entry[1].is_number())
        throw cymcp::Error("SketchPoint", "A sketch point must contain two coordinates");
    const vec2 point{entry[0].get<float>(), entry[1].get<float>()};
    if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
        std::max(std::abs(point.x), std::abs(point.y)) > 100000)
        throw cymcp::Error("SketchPoint", "Sketch coordinates must be within 100,000 metres");
    return point;
}

void remove_point(Json& sketch, int point) {
    auto& outline = sketch.at("outline");
    const auto reindex = [&](Json& indices) {
        for (auto& index : indices) if (index.get<int>() > point) index = index.get<int>() - 1;
    };
    outline.erase(std::remove(outline.begin(), outline.end(), point), outline.end());
    reindex(outline);
    auto& holes = sketch.at("holes");
    holes.erase(std::remove_if(holes.begin(), holes.end(), [&](const Json& hole) {
        if (hole.is_array()) return std::ranges::find(hole, Json(point)) != hole.end();
        return hole.at("center") == point || hole.at("rim") == point;
    }), holes.end());
    for (auto& hole : holes) {
        if (hole.is_array()) reindex(hole);
        else for (const auto key : {"center", "rim"}) if (hole.at(key).get<int>() > point)
            hole[key] = hole.at(key).get<int>() - 1;
    }
    auto& records = sketch.at("constraints");
    records.erase(std::remove_if(records.begin(), records.end(), [&](const Json& record) {
        const auto& indices = record.at("points");
        return std::ranges::find(indices, Json(point)) != indices.end();
    }), records.end());
    for (auto& record : records) reindex(record.at("points"));
    sketch.at("points").erase(point);
}

} // namespace

void SketchEditor::open(Json recipe) {
    auto& sketch = recipe.at("sketch");
    if (!sketch.is_object() || recipe.at("kind") != "sketch_extrude")
        throw cymcp::Error("SketchRecipe", "The sketch editor requires an extrusion sketch");
    // The window reads these on every frame, where a wrong type could not be corrected any more.
    (void)recipe.value("height", 0.f);
    (void)recipe.value("require_fully_constrained", false);
    for (const auto key : {"points", "outline", "holes", "constraints"}) {
        if (!sketch.contains(key)) sketch[key] = Json::array();
        if (!sketch.at(key).is_array()) throw cymcp::Error("SketchRecipe", "Sketch lists must be arrays");
    }
    const auto& points = sketch.at("points");
    const bool empty = points.empty();
    if (points.size() > point_limit || sketch.at("holes").size() > 32 || sketch.at("constraints").size() > 256)
        throw cymcp::Error("SketchRecipe", "Sketch exceeds the editor capacity");
    const auto check_index = [&](const Json& value) {
        if (!value.is_number_integer() || value.get<std::size_t>() >= points.size())
            throw cymcp::Error("SketchRecipe", "A sketch references an unknown point");
    };
    for (const auto& point : sketch.at("outline")) check_index(point);
    for (const auto& hole : sketch.at("holes")) {
        if (hole.is_array()) for (const auto& index : hole) check_index(index);
        else { check_index(hole.at("center")); check_index(hole.at("rim")); }
    }
    for (const auto& record : sketch.at("constraints")) {
        record.at("type").get<std::string>();
        if (!record.at("points").is_array()) throw cymcp::Error("SketchRecipe", "Missing constraint point list");
        for (const auto& point : record.at("points")) check_index(point);
    }
    vec2 low = points.empty() ? vec2(-1) : xy(points.front());
    vec2 high = low;
    for (const auto& point : points) { low = glm::min(low, xy(point)); high = glm::max(high, xy(point)); }
    center_ = (low + high) * 0.5f;
    pixels_per_metre_ = 250.f / std::max({2.f, (high - low).x, (high - low).y});
    recipe_ = std::move(recipe);
    selected_.clear();
    selected_constraint_ = dragging_ = -1;
    circle_center_.reset();
    solved_result_ = nullptr;
    solved_sketch_ = nullptr;
    requested_sketch_ = nullptr;
    tool_ = empty ? 1 : 0;
    ImGui::OpenPopup(title);
}

void SketchEditor::solved(const Json& response) {
    solved_sketch_ = std::move(requested_sketch_);
    solved_result_ = response;
}

std::optional<Json> SketchEditor::modal(bool busy, const UiCommand& start) {
    const auto workspace = ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize({std::min(860.f, workspace.x - 44), std::min(650.f, workspace.y - 30)}, ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoSavedSettings)) return {};
    auto& sketch = recipe_.at("sketch");
    auto& points = sketch.at("points");
    auto& outline = sketch.at("outline");
    auto& holes = sketch.at("holes");
    auto& records = sketch.at("constraints");
    constexpr const char* tools[]{"Select points", "Draw outline", "Construction point", "Draw circular hole"};
    ImGui::SetNextItemWidth(168);
    if (ImGui::Combo("##tool", &tool_, tools, IM_ARRAYSIZE(tools))) circle_center_.reset();
    ImGui::SameLine();
    ImGui::Checkbox("Snap to grid", &snap_);
    ImGui::SameLine();
    ImGui::TextDisabled("Wheel zoom • Right drag pan");
    ImGui::SameLine();
    if (cyui::ghostButton("Clear sketch")) {
        points.clear(); outline.clear(); holes.clear(); records.clear();
        selected_.clear();
        dragging_ = selected_constraint_ = -1;
        circle_center_.reset();
        tool_ = 1;
    }

    const auto canvas = ImGui::GetCursorScreenPos();
    const auto width = ImGui::GetContentRegionAvail().x;
    const ImVec2 extent{width, std::clamp(ImGui::GetWindowHeight() * .45f, 178.f, 276.f)};
    ImGui::InvisibleButton("##drawing", extent, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const auto& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    const auto center_px = vec2{canvas.x + extent.x * 0.5f, canvas.y + extent.y * 0.5f};
    const auto from_screen = [&](ImVec2 pixel) {
        return center_ + vec2{pixel.x - center_px.x, center_px.y - pixel.y} / pixels_per_metre_;
    };
    const auto to_screen = [&](vec2 point) {
        const auto offset = (point - center_) * pixels_per_metre_;
        return ImVec2{center_px.x + offset.x, center_px.y - offset.y};
    };
    if (hovered && io.MouseWheel != 0) {
        const auto anchor = from_screen(io.MousePos);
        pixels_per_metre_ = std::clamp(pixels_per_metre_ * std::pow(1.2f, io.MouseWheel), 0.003f, 1e6f);
        center_ += anchor - from_screen(io.MousePos);
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Right))
        center_ -= vec2{io.MouseDelta.x, -io.MouseDelta.y} / pixels_per_metre_;
    center_ = glm::clamp(center_, vec2(-100000), vec2(100000));
    const float step = std::pow(10.f, std::ceil(std::log10(12.f / pixels_per_metre_)));
    auto target = from_screen(io.MousePos);
    if (snap_) target = glm::round(target / step) * step;
    target = glm::clamp(target, vec2(-100000), vec2(100000));
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (!tool_) {
            int nearest = -1;
            float distance = 9.f;
            for (int i = 0; i < static_cast<int>(points.size()); ++i) {
                const auto pixel = to_screen(xy(points[i]));
                const float d = std::hypot(io.MousePos.x - pixel.x, io.MousePos.y - pixel.y);
                if (d <= distance) { distance = d; nearest = i; }
            }
            if (!io.KeyShift) selected_.clear();
            if (nearest >= 0) {
                const auto found = std::ranges::find(selected_, nearest);
                if (found == selected_.end()) selected_.push_back(nearest);
                else selected_.erase(found);
                if (!io.KeyShift) dragging_ = nearest;
            }
        } else if (tool_ < 3 && points.size() < point_limit) {
            if (tool_ == 1) outline.push_back(points.size());
            points.push_back({target.x, target.y});
        } else if (tool_ == 3 && points.size() + 2 <= point_limit && holes.size() < 32) {
            if (!circle_center_) circle_center_ = target;
            else if (glm::distance(*circle_center_, target) >= 0.00001f) {
                holes.push_back({{"center", points.size()}, {"rim", points.size() + 1}});
                points.push_back({circle_center_->x, circle_center_->y});
                points.push_back({target.x, target.y});
                circle_center_.reset();
            }
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragging_ = -1;
    if (dragging_ >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) points[dragging_] = {target.x, target.y};

    auto* draw = ImGui::GetWindowDrawList();
    const auto& palette = cyui::palette();
    const ImVec2 bottom{canvas.x + extent.x, canvas.y + extent.y};
    draw->AddRectFilled(canvas, bottom, IM_COL32(18, 26, 32, 255), 5);
    draw->PushClipRect(canvas, bottom, true);
    const auto low = from_screen({canvas.x, bottom.y});
    const auto high = from_screen({bottom.x, canvas.y});
    const auto grid = [&](bool vertical, float coordinate) {
        const auto a = to_screen(vertical ? vec2{coordinate, low.y} : vec2{low.x, coordinate});
        const auto b = to_screen(vertical ? vec2{coordinate, high.y} : vec2{high.x, coordinate});
        draw->AddLine(a, b, std::abs(coordinate) < step * 0.01f ? IM_COL32(88, 127, 147, 255) :
                                                               IM_COL32(43, 60, 70, 255));
    };
    // Step by integer multiples to keep the grid stable when panning far from the origin.
    for (int axis = 0; axis < 2; ++axis) {
        const auto first = static_cast<std::int64_t>(std::ceil(static_cast<double>(low[axis]) / step));
        const auto last = static_cast<std::int64_t>(std::floor(static_cast<double>(high[axis]) / step));
        for (auto line = first; line <= last && line - first < 320; ++line) grid(axis == 0, static_cast<float>(line * double(step)));
    }
    const auto ring = [&](const Json& indices, const Json& coordinates, ImU32 color) {
        for (std::size_t i = 0; i < indices.size() && indices.size() >= 2; ++i) {
            const auto a = indices[i].get<std::size_t>(), b = indices[(i + 1) % indices.size()].get<std::size_t>();
            draw->AddLine(to_screen(xy(coordinates[a])), to_screen(xy(coordinates[b])), color, 1.6f);
        }
    };
    const auto draw_profile = [&](const Json& coordinates, ImU32 color) {
        ring(outline, coordinates, color);
        for (const auto& hole : holes) {
            if (hole.is_array()) ring(hole, coordinates, color);
            else {
                const auto center = xy(coordinates.at(hole.at("center").get<std::size_t>()));
                const auto rim = xy(coordinates.at(hole.at("rim").get<std::size_t>()));
                draw->AddCircle(to_screen(center), glm::distance(center, rim) * pixels_per_metre_, color, 64, 1.6f);
            }
        }
    };
    const bool preview = solved_sketch_ == sketch && solved_result_.is_object();
    const bool converged = preview && solved_result_.value("converged", false);
    draw_profile(points, palette.textDim);
    if (converged) draw_profile(solved_result_.at("points"), palette.accent);
    if (circle_center_ && hovered)
        draw->AddCircle(to_screen(*circle_center_), glm::distance(*circle_center_, target) * pixels_per_metre_,
                        palette.accent, 64);
    for (int i = 0; i < static_cast<int>(points.size()); ++i) {
        const auto pixel = to_screen(xy(points[i]));
        const auto order = std::ranges::find(selected_, i);
        const bool chosen = order != selected_.end();
        draw->AddCircleFilled(pixel, chosen ? 4.5f : 3.f, chosen ? palette.accent : palette.text);
        if (chosen) {
            const auto number = std::to_string(order - selected_.begin() + 1);
            draw->AddText({pixel.x + 6, pixel.y - 14}, palette.accent, number.c_str());
        }
    }
    draw->PopClipRect();

    if (!selected_.empty()) {
        const int point = selected_.back();
        auto value = xy(points[point]);
        ImGui::SetNextItemWidth(154);
        if (ImGui::DragFloat2("Point / m", &value.x, 0.01f, -100000, 100000, "%.4f", ImGuiSliderFlags_AlwaysClamp))
            points[point] = {value.x, value.y};
        ImGui::SameLine();
        if (cyui::ghostButton("Delete point")) {
            remove_point(sketch, point);
            selected_.clear();
            selected_constraint_ = dragging_ = -1;
        }
    } else ImGui::TextDisabled("Shift-click to select the points for a constraint in order.");
    ImGui::SetNextItemWidth(154);
    if (ImGui::BeginCombo("##constraint", constraints[constraint_].label)) {
        for (int i = 0; i < IM_ARRAYSIZE(constraints); ++i)
            if (ImGui::Selectable(constraints[i].label, i == constraint_)) {
                constraint_ = i;
                constraint_value_ = constraints[i].value == Constraint::angle ? 90.f : 1.f;
            }
        ImGui::EndCombo();
    }
    const auto& constraint = constraints[constraint_];
    if (constraint.value == Constraint::length || constraint.value == Constraint::angle) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(96);
        const bool angle = constraint.value == Constraint::angle;
        ImGui::DragFloat(angle ? "Degrees" : "Metres", &constraint_value_, 0.01f, angle ? -180.f : 0.00001f,
                         angle ? 180.f : 100000.f, "%.4f", ImGuiSliderFlags_AlwaysClamp);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(selected_.size() != static_cast<std::size_t>(constraint.points) || records.size() >= 256);
    if (cyui::ghostButton("Add constraint")) {
        Json record{{"type", constraint.key}, {"points", selected_}};
        if (constraint.value == Constraint::point) record["value"] = points[selected_.front()];
        else if (constraint.value != Constraint::none) record["value"] = constraint_value_;
        records.push_back(std::move(record));
        selected_constraint_ = static_cast<int>(records.size() - 1);
    }
    ImGui::EndDisabled();
    if (!records.empty()) {
        if (ImGui::BeginListBox("##constraints", {-1, 65})) {
            for (int i = 0; i < static_cast<int>(records.size()); ++i) {
                const auto& record = records[i];
                const auto name = record.at("type").get<std::string>() + "  " + record.at("points").dump() +
                    (record.contains("value") ? "  " + record.at("value").dump() : "") + "##" + std::to_string(i);
                if (ImGui::Selectable(name.c_str(), selected_constraint_ == i)) selected_constraint_ = i;
            }
            ImGui::EndListBox();
        }
        ImGui::BeginDisabled(selected_constraint_ < 0);
        if (cyui::ghostButton("Remove constraint")) {
            records.erase(selected_constraint_);
            selected_constraint_ = -1;
        }
        ImGui::EndDisabled();
    }
    float height = recipe_.value("height", 0.25f);
    ImGui::SetNextItemWidth(100);
    if (ImGui::DragFloat("Extrusion / m", &height, 0.01f, 0.00001f, 100000, "%.3f", ImGuiSliderFlags_AlwaysClamp))
        recipe_["height"] = height;
    ImGui::SameLine();
    auto fully = recipe_.value("require_fully_constrained", false);
    if (ImGui::Checkbox("Require fully constrained", &fully)) recipe_["require_fully_constrained"] = fully;
    if (preview) {
        ImGui::Text("%s  •  %d degrees of freedom  •  residual %.4g", converged ? "Converged" : "Inconsistent",
                    solved_result_.value("degrees_of_freedom", 0), solved_result_.value("max_normalized_error", 0.0));
    }
    ImGui::BeginDisabled(busy || points.size() < 2);
    if (cyui::ghostButton("Solve preview") && start("cad.sketch_solve", {{"sketch", sketch}}, "Sketch solve"))
        requested_sketch_ = sketch;
    ImGui::EndDisabled();
    ImGui::SameLine();
    auto result = std::optional<Json>{};
    ImGui::BeginDisabled(outline.size() < 3 || circle_center_.has_value());
    if (cyui::primaryButton("Use profile")) {
        recipe_.erase("plate_template");
        result = std::move(recipe_);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (cyui::ghostButton("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return result;
}

} // namespace meshshade
