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

bool same_topology(const Mesh& reference, const Mesh& mesh);
MorphTarget extract_delta(const Mesh& neutral, const Mesh& shape, std::string name, float weight = 0);
Mesh apply_morphs(const Mesh& neutral, std::span<const MorphTarget> morphs, std::string_view solo = {});

struct CanonicalReport {
    bool vertex_count{}, vertex_order{}, uv_count{};
    std::size_t uv_mismatches{}, broken_seams{}, asymmetric_vertices{}, asymmetric_faces{};
    std::size_t inverted_faces{}, inverted_normals{}, degenerate_faces{};
    bool valid() const {
        return vertex_count && vertex_order && uv_count && !uv_mismatches && !broken_seams &&
               !asymmetric_vertices && !asymmetric_faces && !inverted_faces && !inverted_normals && !degenerate_faces;
    }
};

// The neutral supplies the mirror correspondence. An asymmetric expression is allowed.
CanonicalReport verify_canonical(const Mesh& reference, const Mesh& mesh, float tolerance = 1e-5f,
                                 float plane = 0, bool symmetry = true, unsigned mirror_axis = 0);

} // namespace meshshade
