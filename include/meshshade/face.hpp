// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/geometry.hpp"
#include <cymcp/core.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace meshshade {

// Eyelids over the eyeballs, lips and folded faces of a head, measured in any expression.
// The positions of an expression keep the vertex order of the head at rest.
class Face {
public:
    // Triangles over their own vertices.
    struct Patch {
        std::vector<std::uint32_t> vertices, indices;
        bool empty() const { return indices.empty(); }
    };
    struct Eye {
        glm::dvec3 centre;
        double radius{};                // Metres.
        glm::dvec3 forward, right, up;
        Patch ball, zone;                   // Every face of the zone around this eye.
        Patch lids;                         // Outer side of the lids, up to their edge.
        Patch cover;                        // The same with the lining.
        glm::dvec3 front;                   // Where a camera facing the head stands.
        std::vector<unsigned char> open;    // Pixels of the map where the eyeball shows at rest.
        std::vector<unsigned char> judged;  // Pixels of the map between the corners of the eye, where the lids follow the eyeball.
        std::vector<std::uint32_t> edge;    // Vertices of the edge.
        std::vector<std::uint32_t> lining;  // Vertices of the zone behind the edge.
    };
    // Millimetres, between the corners of the eye. The gap is negative where the eyeball comes out of the lid.
    struct Lids {
        double edge{};                  // Usual gap between the edge of the lids and the eyeball.
        double lowest{};                // Smallest gap kept over one millimetre of lid, across the edge.
        double sunk_edge{};             // The same along the edge. Only for the rest: the rim turns in the expressions.
        double opening{};               // Tallest visible part of the eyeball, seen from the front.
    };
    struct Lips {
        double opening{};               // Tallest slit seen from the front.
        double crossing{};              // Depth of one lip in the other.
    };
    struct Options {
        std::span<const float> lids, lips;   // One weight a vertex, or empty without the zone.
        std::optional<std::uint32_t> eyes;   // Material slot of the eyeballs. Default the separate round parts behind the lids.
    };

    Face(const Mesh& rest, const Options& options, const cymcp::Cancellation& cancellation);

    const std::vector<Eye>& eyes() const { return eyes_; }
    // Finds the edge of the lids again after they moved.
    void search(std::span<const glm::vec3> positions, const cymcp::Cancellation& cancellation);
    bool has_lips() const { return !lips_.empty(); }
    // A place on the skin.
    struct Spot {
        std::array<std::uint32_t, 3> vertices{};
        glm::dvec3 weights{};
    };
    // Where the lids fail.
    struct LidFaults {
        struct Place {
            Spot spot;
            glm::dvec3 out{};           // From the centre of the eyeball.
            double gap{};
            int x{}, y{};               // On the map.
        };
        double low = 0;                 // Smallest gap wanted.
        bool along = false;             // Look along the edge as well.
        std::vector<Place> edge, sunk;  // Whole edge, then the lid under that gap.
    };
    Lids lids(std::size_t eye, std::span<const glm::vec3> positions, const cymcp::Cancellation& cancellation, LidFaults* faults = nullptr) const;
    // Where the lips fail, in millimetres.
    struct LipFaults {
        struct Slit { Spot upper, lower; double height{}; };
        struct Crossing { std::uint32_t vertex{}; glm::dvec3 normal{}; double depth{}; };
        std::vector<Slit> slits;
        std::vector<Crossing> crossings;
    };
    Lips lips(std::span<const glm::vec3> positions, const cymcp::Cancellation& cancellation, LipFaults* faults = nullptr) const;
    // Skin faces turned back on their neighbour.
    std::size_t folds(std::span<const glm::vec3> positions) const;

    // What the lids are asked for.
    struct Seat {
        double low = .1, high = 1.4;    // Millimetres wanted between the edge of the lids and the eyeball.
        double dive = 1;                // Depth of the lining under the eyeball.
        bool rest = false;                // Bring back an edge that is too far, too.
        std::vector<unsigned char> close; // One an eye. Empty closes none.
        bool lining = true;               // Take the lining under the eyeball.
    };
    class Seating;

private:
    std::vector<Eye> eyes_;
    double side_ = 1;                        // Minus one when the faces turn their front inside, as in raw Unreal data.
    Patch lips_, mouth_;                     // The zone, then the skin around it that tells inside from outside.
    std::vector<std::uint32_t> inner_;       // Teeth and tongue.
    std::vector<unsigned char> lip_;         // Vertices of the mouth patch inside the zone.
    glm::dvec3 lips_forward_{}, lips_right_{}, lips_up_{};
    std::vector<std::uint32_t> skin_;        // Corners of the skin faces.
    std::vector<std::array<std::uint32_t, 2>> hinges_;
};

// The movable skin of the eyelids and lips. It keeps references to its arguments.
class Face::Seating {
public:
    Seating(const Mesh& rest, const Face& face, std::span<const float> zone, const cymcp::Cancellation& cancellation);
    ~Seating();
    // Displacement that seats the lids of an expression on the eyeballs. One a vertex, in metres.
    std::vector<glm::vec3> lids(std::span<const glm::vec3> positions, const Seat& seat) const;
    // Closes the slit between the lips and brings back crossings deeper than the limit, in millimetres.
    // An expression keeps the opening it asks for.
    std::vector<glm::vec3> lips(std::span<const glm::vec3> positions, double crossing, bool close = true) const;

private:
    struct Field;
    const Face& face_;
    const cymcp::Cancellation& cancellation_;
    std::unique_ptr<Field> field_;
};

std::vector<glm::vec3> positions_of(const Mesh& mesh);

} // namespace meshshade
