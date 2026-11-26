// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <cymcp/core.hpp>

namespace meshshade {
struct GraphOperator {
    const char* name;
    const char* label;
    std::size_t inputs;
    const char* defaults;
};

std::span<const GraphOperator> graph_operators();
glm::vec3 graph_vector(const cymcp::Json& value);
cymcp::Json sample_graph();
std::shared_ptr<const Mesh> evaluate_graph(const cymcp::Json& graph, std::uint32_t output = 0,
                                           const cymcp::Cancellation& cancellation = {});
} // namespace meshshade
