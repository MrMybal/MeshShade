// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>

#include <string>
#include <string_view>

namespace meshshade {
// Null when neither the tool nor the shared vocabulary documents this parameter.
const char* parameter_description(std::string_view tool, std::string_view name);
// Adds the missing descriptions of the first level of an input schema.
void describe_parameters(std::string_view tool, cymcp::Json& schema);
// Completes a validation message with the limit, the accepted values and the value received.
std::string explain_rejection(const std::string& message, const cymcp::Json& arguments, const cymcp::Json& schema);
} // namespace meshshade
