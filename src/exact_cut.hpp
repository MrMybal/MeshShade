// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/boolean.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace meshshade {

struct ExactCut {
    struct Piece {
        std::array<std::uint32_t, 3> points;
        std::uint32_t face;
    };
    std::vector<glm::dvec3> points; // Input points first, unchanged.
    std::vector<Piece> pieces;      // Oriented like their source face, even when a difference must turn them.
    std::size_t cut_edges{};
    bool overlaps{};                // An operand crossed or touched itself, so it was resolved as well.
};

// Boolean of two closed triangle sets in exact integer arithmetic. Input points are rounded to a grid of
// about 4e-9 of the size, then every decision is exact, so the kept pieces always close. No distance is
// treated as zero: faces that should coincide must be moved apart or together by the caller.
// Overlapping parts inside one operand are merged when overlapping is set, or when the cut needs it.
ExactCut exact_cut(std::span<const glm::dvec3> points, std::span<const std::array<std::uint32_t, 3>> faces,
                   std::span<const std::uint8_t> sides, BooleanMode mode, bool overlapping,
                   const std::function<void()>& check);

// A closed set whose parts cross, touch or contain each other would leave inner faces after a cut.
bool overlaps_itself(std::span<const glm::dvec3> points, std::span<const std::array<std::uint32_t, 3>> faces,
                     const std::function<void()>& check);

} // namespace meshshade
