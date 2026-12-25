// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/rig.hpp"

namespace meshshade {

// All meshes use the same local rest space, in metres.
struct RbfOptions {
    unsigned controls = 96;
    double radius{}; // Zero chooses the support from the body extent and sample spacing.
    double regularization = 1e-7;
    float push_outside_margin{};
};

Mesh rbf_transfer_mesh(const Mesh& base_body, const Mesh& target_body, const Mesh& asset_mesh,
                       const RbfOptions& options = {});
Rig refit_armature(const Mesh& base_body, const Mesh& target_body, const Rig& rig,
                   const RbfOptions& options = {});

struct MorphDelta {
    std::uint32_t vertex{};
    glm::vec3 position{}, normal{};
};

inline constexpr std::array<std::string_view, 7> morph_categories{
    "Style", "BodyIdentity", "FaceIdentity", "AnatomicalSlider", "Asymmetry", "FacsExpression", "FacsCorrective"};

struct MorphTarget {
    std::string name;
    float weight{};
    std::shared_ptr<const std::vector<MorphDelta>> deltas;
    std::string category = "AnatomicalSlider";
    bool operator==(const MorphTarget&) const = default;
};

std::string encode_cydna_morphs(const Mesh& neutral, std::span<const MorphTarget> morphs,
                                std::string_view name, unsigned part = 1, bool forward_y = false);

// Change of the normals around moved vertices. Copies of a corner that look smooth stay smooth.
class MorphShading {
public:
    explicit MorphShading(const Mesh& neutral);
    // Rows of the moved vertices and of their neighbours, in ascending order.
    std::vector<MorphDelta> complete(std::span<const MorphDelta> moves, bool keep_unchanged = false) const;

private:
    const Mesh& neutral_;
    std::vector<std::uint32_t> points_, owner_;
};

bool same_topology(const Mesh& reference, const Mesh& mesh);
MorphTarget extract_delta(const Mesh& neutral, const Mesh& shape, std::string name, float weight = 0);
Mesh apply_morphs(const Mesh& neutral, std::span<const MorphTarget> morphs, std::string_view solo = {});

// Sparse weights of a named part, in ascending vertex order. Split corners share one value.
struct ZoneValue {
    std::uint32_t vertex{};
    float value{};
    bool operator==(const ZoneValue&) const = default;
};

struct Zone {
    std::string name;
    std::shared_ptr<const std::vector<ZoneValue>> values;
    bool operator==(const Zone&) const = default;
};
inline constexpr std::size_t max_zones = 256;

// Keep the painted mask, or write a zone back into it.
Zone extract_zone_mask(const Mesh& mesh, std::string name);
std::vector<float> zone_weights(const Zone& zone, std::size_t vertices);
// Sample zones on a mesh whose vertices changed.
std::vector<Zone> transfer_zones(const Mesh& before, const Mesh& after, std::span<const Zone> zones);

// Bring one part of another face onto this one. A similarity seats the donor on the skin around the zone.
struct ZoneMorphOptions {
    bool shape = true, size{}, position{}; // One target each. At full weight they add up to the zone of the donor.
    float ring_low = .02f, ring_high = .4f; // Zone values of the skin used by the fit.
    bool rigid_parts = true;                // Eyeballs, teeth and tongue move whole or not at all.
    bool mirror{};                          // Compute one side and reflect it on the other.
    unsigned mirror_axis{};
    float plane{};
    const Zone* head{};                     // Part that aligns the two faces for position. Null uses every vertex.
};
struct ZoneMorphReport {
    struct Side {
        double size{}, seam{}; // Scale applied to the donor, then mean gap left around the zone, in metres.
        std::size_t ring{};
    };
    std::vector<Side> sides;
    double max_move{};
    std::size_t points{}, faces{}, flipped_faces{}, rigid_parts{};
};
std::vector<MorphTarget> extract_zone(const Mesh& neutral, const Mesh& donor, const Zone& zone, const std::string& name,
                                      const ZoneMorphOptions& options, ZoneMorphReport& report);

// The expressions of a face whose zones come partly from donors. Every target of extract_zone moves with the pose of its
// donor, so the expressions follow the same law: at full weight a zone has those of the donor, turned and scaled like it.
struct ZoneBlend {
    const Mesh* donor{};
    std::span<const MorphTarget> expressions; // Of the donor, found by name.
    const Zone* zone{};
    ZoneMorphOptions options;                 // As given to extract_zone. A mirrored zone takes both sides from the donor.
    float shape{}, size{}, position{};        // Present weights of the three targets.
};
struct ZoneBlendReport {
    ZoneMorphReport seat;
    std::size_t expressions{};                // Found on the donor. The others keep those of the face.
};
// Positions only, one list an expression. blended marks the vertices that a zone reaches.
std::vector<std::vector<MorphDelta>> blend_expressions(const Mesh& neutral, std::span<const MorphTarget* const> expressions, std::span<const ZoneBlend> zones,
                                                       std::vector<ZoneBlendReport>& reports, std::vector<unsigned char>& blended);

struct CanonicalReport {
    bool vertex_count{}, vertex_order{}, uv_count{};
    std::size_t uv_mismatches{}, broken_seams{}, asymmetric_vertices{}, asymmetric_faces{};
    std::size_t inverted_faces{}, inverted_normals{}, degenerate_faces{};
    // Part of the counts above that the reference already has.
    struct Original {
        std::size_t asymmetric_vertices{}, asymmetric_faces{}, degenerate_faces{};
    } original;
    // Defects of the reference only refuse a strict check.
    bool valid(bool strict = false) const {
        const auto known = strict ? Original{} : original;
        return vertex_count && vertex_order && uv_count && !uv_mismatches && !broken_seams &&
               asymmetric_vertices == known.asymmetric_vertices && asymmetric_faces == known.asymmetric_faces &&
               !inverted_faces && !inverted_normals && degenerate_faces == known.degenerate_faces;
    }
};

// The neutral supplies the mirror correspondence. An asymmetric expression is allowed.
CanonicalReport verify_canonical(const Mesh& reference, const Mesh& mesh, float tolerance = 1e-5f,
                                 float plane = 0, bool symmetry = true, unsigned mirror_axis = 0);

} // namespace meshshade
