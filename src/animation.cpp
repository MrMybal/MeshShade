// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>

namespace meshshade {

ObjectPose object_pose(const Object& object) { return {object.position, object.rotation, object.scale}; }

void set_object_pose(Object& object, const ObjectPose& pose) {
    object.position = pose.position;
    object.rotation = pose.rotation;
    object.scale = pose.scale;
}

glm::quat object_orientation(glm::vec3 degrees) { return glm::quat(glm::radians(degrees)); }

glm::vec3 local_to_object(const Object& object, glm::vec3 point) {
    return object_orientation(object.rotation) * (point * object.scale);
}

glm::vec3 object_to_local(const Object& object, glm::vec3 point) {
    return (glm::conjugate(object_orientation(object.rotation)) * point) / object.scale;
}

void update_pose_mesh(Object& object) {
    if (object.rotation == glm::vec3(0) && object.scale == glm::vec3(1)) {
        object.pose_mesh.reset();
        return;
    }
    auto mesh = std::make_shared<Mesh>(*local_mesh(object));
    const auto rotation = object_orientation(object.rotation);
    for (auto& vertex : mesh->vertices) {
        vertex.position = rotation * (vertex.position * object.scale);
        const auto normal = rotation * (vertex.normal / object.scale);
        vertex.normal = glm::dot(normal, normal) > 1e-16f ? glm::normalize(normal) : glm::vec3(0, 0, 1);
    }
    object.pose_mesh = std::move(mesh);
}

ObjectPose evaluate_animation(const Object& object, int frame) {
    return evaluate_track(object_pose(object),
        object.keys ? std::span<const TransformKey>(*object.keys) : std::span<const TransformKey>{}, frame);
}

float bezier_easing(glm::vec4 handles, float time) {
    const auto cubic = [](float a, float b, float t) {
        const auto u = 1.f - t;
        return 3.f * u * u * t * a + 3.f * u * t * t * b + t * t * t;
    };
    if (time <= 0 || time >= 1) return std::clamp(time, 0.f, 1.f);
    float low = 0, high = 1;
    for (int i = 0; i < 16; ++i) {
        const auto middle = (low + high) * .5f;
        if (cubic(handles.x, handles.z, middle) < time) low = middle;
        else high = middle;
    }
    return cubic(handles.y, handles.w, (low + high) * .5f);
}

ObjectPose evaluate_track(const ObjectPose& rest, std::span<const TransformKey> keys, int frame) {
    if (keys.empty() || frame <= 0) return rest;
    const auto following = std::ranges::lower_bound(keys, frame, {}, &TransformKey::frame);
    if (following == keys.end()) return keys.back().pose;
    if (following == keys.begin() || following->frame == frame) return following->pose;
    const auto& previous = *(following - 1);
    if (previous.interpolation == KeyInterpolation::step) return previous.pose;
    float t = static_cast<float>(frame - previous.frame) / static_cast<float>(following->frame - previous.frame);
    if (previous.interpolation == KeyInterpolation::smooth) t = t * t * (3.f - 2.f * t);
    else if (previous.interpolation == KeyInterpolation::bezier) t = bezier_easing(previous.ease, t);
    return {glm::mix(previous.pose.position, following->pose.position, t),
        glm::degrees(glm::eulerAngles(glm::slerp(object_orientation(previous.pose.rotation),
                                                 object_orientation(following->pose.rotation), t))),
        glm::mix(previous.pose.scale, following->pose.scale, t)};
}

Scene sample_animation(Scene scene, int frame, std::uint64_t rest_mesh) {
    if (frame <= 0) return scene;
    bool has_pose = false;
    for (auto& object : scene.objects) {
        if (!object.keys && !object.rig) continue;
        const auto pose = evaluate_animation(object, frame);
        const bool placement_changed = object.rotation != pose.rotation || object.scale != pose.scale;
        const auto& rig = object.modifier_rig ? object.modifier_rig : object.rig;
        if (rig && object.id != rest_mesh) object.deformed_mesh = deform_skin(*modified_mesh(object), *rig, frame);
        set_object_pose(object, pose);
        if (placement_changed || object.deformed_mesh) update_pose_mesh(object);
        has_pose = true;
    }
    if (has_pose) {
        const auto index = static_cast<std::uint64_t>(frame);
        scene.revision = (scene.revision << 12) ^ (3ULL << 62) ^ index;
        scene.content_revision = scene.revision;
    }
    return scene;
}

} // namespace meshshade
