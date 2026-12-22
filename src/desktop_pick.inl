// SPDX-License-Identifier: GPL-3.0-or-later
// Large meshes are picked through a hierarchy built in the background. Until it is ready, and for
// small meshes, every triangle of the objects under the pointer is tested.
struct SurfacePicker {
    struct Entry {
        std::shared_ptr<const Mesh> mesh;
        vec3 low{}, high{};
        std::future<std::shared_ptr<const MeshSurface>> pending;
        std::shared_ptr<const MeshSurface> surface;
        std::uint64_t used{};
    };
    static constexpr std::size_t direct_indices = 12'000;
    std::unordered_map<const Mesh*, Entry> entries;
    std::uint64_t tick{};

    std::optional<float> ray(const std::shared_ptr<const Mesh>& mesh, vec3 origin, vec3 direction, std::uint32_t& triangle) {
        if (!mesh || mesh->indices.empty()) return {};
        auto& entry = entries[mesh.get()];
        entry.used = tick;
        if (!entry.mesh) {
            entry.mesh = mesh;
            entry.low = entry.high = mesh->vertices.front().position;
            for (const auto& vertex : mesh->vertices) {
                entry.low = glm::min(entry.low, vertex.position);
                entry.high = glm::max(entry.high, vertex.position);
            }
        }
        // Rounding must not hide a flat mesh seen edge-on.
        const auto margin = 1e-5f * (glm::length(entry.high - entry.low) + glm::length(origin - entry.low)) + 1e-6f;
        float enter = 0, leave = std::numeric_limits<float>::infinity();
        for (int axis = 0; axis < 3; ++axis) {
            const float low = entry.low[axis] - margin - origin[axis], high = entry.high[axis] + margin - origin[axis];
            if (direction[axis] == 0) {
                if (low > 0 || high < 0) return {};
                continue;
            }
            const float a = low / direction[axis], b = high / direction[axis];
            enter = std::max(enter, std::min(a, b));
            leave = std::min(leave, std::max(a, b));
        }
        if (enter > leave) return {};
        if (mesh->indices.size() > direct_indices && !entry.surface) {
            if (entry.pending.valid()) {
                if (entry.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) entry.surface = entry.pending.get();
            } else if (std::ranges::count_if(entries, [](const auto& item) { return item.second.pending.valid(); }) < 2)
                entry.pending = std::async(std::launch::async, [mesh] {
                    return std::shared_ptr<const MeshSurface>(std::make_shared<MeshSurface>(mesh));
                });
        }
        if (!entry.surface) return intersect(*mesh, origin, direction, &triangle);
        const auto hit = entry.surface->ray(origin, direction);
        if (!hit) return {};
        triangle = hit->triangle;
        return hit->distance;
    }

    Hit pick(const Scene& scene, const ViewRect& rect, const ViewCamera& camera, ImVec2 screen, bool receiver = false) {
        ++tick;
        const auto direction = pointer_ray(rect, camera, screen);
        float nearest = std::numeric_limits<float>::infinity();
        Hit hit{};
        for (const auto& object : scene.objects) {
            if (receiver && object.decal) continue;
            if (!object.visible) continue;
            for (std::uint32_t i = 0; i < object.array_count; ++i) {
                const auto offset = object.position + object.array_step * static_cast<float>(i);
                std::uint32_t triangle{};
                const auto t = ray(effective_mesh(object), camera.eye - offset, direction, triangle);
                if (t && *t < nearest) {
                    hit = {object.id, object_to_local(object, camera.eye + direction * *t - offset), triangle, offset};
                    nearest = *t;
                }
            }
        }
        // Edited meshes are replaced, never changed. A build still running would block its destructor.
        std::erase_if(entries, [&](const auto& item) { return item.second.used + 16 < tick && !(item.second.pending.valid() &&
            item.second.pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready); });
        return hit;
    }
};
