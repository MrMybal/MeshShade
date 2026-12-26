// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cymcp/core.hpp>
#include <algorithm>
#include <charconv>

namespace meshshade {
// Bounds of a value read as a float. Written in decimal, .001f is below the float nearest to it and 0.99999f above.
// Accept both, so that the documented bound is itself valid and so is the float stored in a project.
inline cymcp::Json number_schema(float low, float high) {
    const auto written = [](float value) {
        char text[32];
        double result{};
        std::from_chars(text, std::to_chars(text, text + sizeof text, value).ptr, result);
        return result;
    };
    return {{"type", "number"}, {"minimum", std::min<double>(low, written(low))}, {"maximum", std::max<double>(high, written(high))}};
}
}
