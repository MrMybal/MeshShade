// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <cymcp/core.hpp>
#include <memory>
#include <string>

namespace meshshade {

inline constexpr std::size_t modifier_limit = 32;

struct Modifier {
    std::uint32_t id{};
    std::string type;
    bool enabled{true};
    cymcp::Json parameters;
};

struct ModifierKind {
    std::string_view type, label;
    cymcp::Json defaults, schema;
};

std::span<const ModifierKind> modifier_kinds();
cymcp::Json modifier_parameters(std::string_view type, const cymcp::Json& parameters);
// Optional origins map each result vertex to its rest position (xyz), with w = 1 on reflected copies and .5 on the mirror plane.
std::shared_ptr<const Mesh> evaluate_modifiers(std::shared_ptr<const Mesh> base, std::span<const Modifier> stack,
                                               std::vector<glm::vec4>* origins = nullptr);

} // namespace meshshade
