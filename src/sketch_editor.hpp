// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <glm/vec2.hpp>
#include <functional>
#include <optional>
#include <vector>

namespace meshshade {

using UiCommand = std::function<bool(const char*, cymcp::Json, const char*)>;

class SketchEditor {
public:
    void open(cymcp::Json recipe);
    std::optional<cymcp::Json> modal(bool busy, const UiCommand& start);
    void solved(const cymcp::Json& response);

private:
    cymcp::Json recipe_;
    cymcp::Json requested_sketch_, solved_sketch_, solved_result_;
    std::vector<int> selected_;
    std::optional<glm::vec2> circle_center_;
    glm::vec2 center_{};
    float pixels_per_metre_ = 100;
    float constraint_value_ = 1;
    int tool_{}, dragging_ = -1, constraint_{}, selected_constraint_ = -1;
    bool snap_ = true;
};

} // namespace meshshade
