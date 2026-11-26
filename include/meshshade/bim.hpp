// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <cymcp/core.hpp>

namespace meshshade {
std::shared_ptr<const Mesh> wall_mesh(glm::vec3 dimensions, const cymcp::Json& openings, bool along_y = false);
} // namespace meshshade
