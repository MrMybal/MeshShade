// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/animation.hpp"
#include "meshshade/geometry.hpp"
#include <glm/mat4x4.hpp>
#include <array>
#include <memory>
#include <limits>
#include <string>

namespace meshshade {

using BoneId = std::uint32_t;
inline constexpr std::size_t max_bones = 512;

struct Bone {
    BoneId id{}, parent{};
    std::string name;
    glm::vec3 head{}, tail{};
    float roll{};
    ObjectPose pose;
    std::shared_ptr<const std::vector<TransformKey>> keys;
};

struct Influence {
    BoneId bone{};
    float weight{};
};

using SkinWeights = std::array<Influence, 8>;

struct SkinTransferOptions {
    unsigned max_influences = 4;
    unsigned smoothing_iterations{};
    float smoothing_strength = .5f;
    float min_normal_dot = -1.f;
    float max_distance = std::numeric_limits<float>::infinity();
};

struct Rig {
    BoneId next_id{1};
    std::vector<Bone> bones;
    std::shared_ptr<const std::vector<SkinWeights>> skin;
    unsigned max_influences = 4;
};

struct JointTransform {
    glm::mat4 rest{1}, pose{1};
};

struct IkSolution {
    std::vector<std::pair<BoneId, ObjectPose>> poses;
    glm::vec3 tip{};
    float error{};
};

glm::mat4 bone_rest(const Bone& bone);
std::vector<JointTransform> evaluate_rig(const Rig& rig, int frame);
std::vector<SkinWeights> bind_skin(const Mesh& mesh, const Rig& rig, float falloff);
std::vector<SkinWeights> transfer_skin(const Mesh& before, const Mesh& after, std::span<const SkinWeights> skin,
                                       const SkinTransferOptions& options = {});
// Skin copies made by modifiers from their rest origins. Reflected copies follow the opposite-named bones.
std::vector<SkinWeights> transfer_skin_copies(const Mesh& before, std::span<const glm::vec4> origins, const Rig& rig);
std::shared_ptr<const Mesh> deform_skin(const Mesh& mesh, const Rig& rig, int frame);
bool paint_skin(const Mesh& mesh, std::vector<SkinWeights>& skin, BoneId bone, BoneId fallback,
                std::span<const BrushDab> dabs, float radius, float strength, unsigned max_influences = 4);
void set_skin_weight(SkinWeights& vertex, BoneId bone, float target, BoneId fallback, unsigned max_influences = 4);
float skin_weight(const SkinWeights& vertex, BoneId bone);
IkSolution solve_ik(Rig rig, BoneId tip, glm::vec3 target, int frame, int links, int iterations, float tolerance);

} // namespace meshshade
