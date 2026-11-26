// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <span>
#include <vector>

namespace meshshade {

struct Object;
struct Scene;
inline constexpr int animation_limit = 2400;

struct ObjectPose {
    glm::vec3 position{};
    glm::vec3 rotation{};
    glm::vec3 scale{1};
    bool operator==(const ObjectPose&) const = default;
};

enum class KeyInterpolation { step, linear, smooth, bezier };
inline constexpr const char* interpolation_names[]{"step", "linear", "smooth", "bezier"};
inline constexpr glm::vec4 default_easing{.25f, .25f, .75f, .75f};

struct TransformKey {
    int frame{};
    ObjectPose pose;
    KeyInterpolation interpolation{KeyInterpolation::linear};
    glm::vec4 ease{default_easing};
};

struct AnimationRange {
    int first = 1, last = 120, fps = 24;
    bool operator==(const AnimationRange&) const = default;
};

ObjectPose object_pose(const Object& object);
void set_object_pose(Object& object, const ObjectPose& pose);
void update_pose_mesh(Object& object);
glm::quat object_orientation(glm::vec3 degrees);
glm::vec3 local_to_object(const Object& object, glm::vec3 point);
glm::vec3 object_to_local(const Object& object, glm::vec3 point);
ObjectPose evaluate_animation(const Object& object, int frame);
ObjectPose evaluate_track(const ObjectPose& rest, std::span<const TransformKey> keys, int frame);
float bezier_easing(glm::vec4 handles, float time);
Scene sample_animation(Scene scene, int frame, std::uint64_t rest_mesh = 0);

} // namespace meshshade
