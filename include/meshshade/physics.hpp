// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <vector>

namespace meshshade {

struct Scene;
struct Object;
inline constexpr int physics_max_frames = 240;
inline constexpr std::size_t physics_max_samples = 500'000;

struct PhysicsSample {
    glm::vec3 position{};
    glm::quat rotation{1, 0, 0, 0};
    std::vector<glm::vec3> vertices;
    std::vector<std::uint32_t> triangles;
};

struct PhysicsTrack {
    std::uint64_t id{};
    std::string kind;
    std::vector<PhysicsSample> samples;
};

struct PhysicsCache {
    int fps{}, frames{};
    cymcp::Json settings;
    std::vector<PhysicsTrack> tracks;
};

bool same_physics_inputs(const Scene& a, const Scene& b);
cymcp::Json physics_body_schema();
std::shared_ptr<const PhysicsCache> read_physics_cache(const Scene& scene, const cymcp::Json& data);
cymcp::Json describe_physics_cache(const PhysicsCache& cache, bool include_samples = false);
bool apply_physics_sample(Object& object, const PhysicsTrack& track, int frame);
Scene sample_physics(Scene scene, int frame);

} // namespace meshshade
