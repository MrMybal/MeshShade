// SPDX-License-Identifier: GPL-3.0-or-later

    static constexpr VkDeviceSize geometry_block_size = 16 * 1024 * 1024;

    void free_geometry(std::size_t block, VkDeviceSize offset, VkDeviceSize size) {
        auto& target = geometry[block];
        auto [entry, inserted] = target.free.emplace(offset, size);
        if (const auto next = std::next(entry); next != target.free.end() && entry->first + entry->second == next->first) {
            entry->second += next->second;
            target.free.erase(next);
        }
        if (entry != target.free.begin()) {
            const auto previous = std::prev(entry);
            if (previous->first + previous->second == entry->first) {
                previous->second += entry->second;
                target.free.erase(entry);
            }
        }
        // Blocks sized for one large mesh would otherwise accumulate while it is edited.
        if (target.free.size() == 1 && target.free.begin()->second == target.size &&
            std::ranges::count_if(geometry, [](const auto& b) { return b.size != 0; }) > 1) {
            release(target.buffer);
            target = {};
        }
    }

    std::pair<std::size_t, VkDeviceSize> allocate_geometry(VkDeviceSize size) {
        const auto take = [&](std::size_t index) -> std::optional<VkDeviceSize> {
            auto& free = geometry[index].free;
            const auto found = std::ranges::find_if(free, [&](const auto& range) { return range.second >= size; });
            if (found == free.end()) return {};
            const auto [offset, available] = *found;
            free.erase(found);
            if (available > size) free.emplace(offset + size, available - size);
            return offset;
        };
        for (std::size_t i = 0; i < geometry.size(); ++i) if (const auto offset = take(i)) return {i, *offset};
        auto slot = std::ranges::find_if(geometry, [](const auto& block) { return block.size == 0; }) - geometry.begin();
        if (static_cast<std::size_t>(slot) == geometry.size()) geometry.emplace_back();
        auto& block = geometry[slot];
        const auto bytes = std::max(size, geometry_block_size / sizeof(Vertex) * sizeof(Vertex));
        reserve(block.buffer, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT, Residency::device, true);
        block.size = bytes;
        block.free.emplace(0, bytes);
        return {static_cast<std::size_t>(slot), *take(slot)};
    }

    void write_mesh(GpuMesh& target, const Mesh& mesh, std::byte* output) const {
        std::memcpy(output, mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex));
        auto* index_data = output + mesh.vertices.size() * sizeof(Vertex);
        const auto base = static_cast<std::uint32_t>((target.offset + mesh.vertices.size() * sizeof(Vertex)) /
                                                     sizeof(std::uint32_t));
        const auto vertex = static_cast<std::int32_t>(target.offset / sizeof(Vertex));
        auto& ranges = target.ranges;
        // Group polygon indices by material without changing the editable mesh or vertex order.
        if (mesh.face_materials.empty()) {
            std::memcpy(index_data, mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
            ranges.push_back({base, static_cast<std::uint32_t>(mesh.indices.size()), vertex});
            return;
        }
        ranges.resize(*std::ranges::max_element(mesh.face_materials) + 1);
        for (std::size_t f = 0; f < mesh.face_count(); ++f)
            ranges[mesh.slot(f)].count += static_cast<std::uint32_t>(mesh.face_width(f));
        std::uint32_t first = base;
        for (auto& range : ranges) {
            range.first = first;
            range.vertex = vertex;
            first += range.count;
            range.count = 0;
        }
        std::size_t source = 0;
        for (std::size_t f = 0; f < mesh.face_count(); ++f) {
            auto& range = ranges[mesh.slot(f)];
            const auto width = mesh.face_width(f);
            std::memcpy(index_data + (range.first - base + range.count) * sizeof(std::uint32_t),
                        mesh.indices.data() + source, width * sizeof(std::uint32_t));
            range.count += static_cast<std::uint32_t>(width);
            source += width;
        }
    }

    // Upload the meshes this frame draws and does not find on the GPU yet.
    void prepare_geometry(VkCommandBuffer command, Frame& frame, const Scene& scene, glm::vec3 eye) {
        ++geometry_tick;
        if (!ground_mesh) ground_mesh = std::make_shared<Mesh>(Mesh{
            .vertices = {ground.begin(), ground.end()}, .indices = {ground_indices.begin(), ground_indices.end()}});
        std::unordered_map<std::uint64_t, std::vector<const Object*>> levels;
        for (const auto& object : scene.objects)
            if (object.lod_of && !object.visible) levels[object.lod_of].push_back(&object);
        std::vector<GpuMesh*> fresh;
        VkDeviceSize bytes = 0;
        const auto resident = [&](const std::shared_ptr<const Mesh>& mesh) -> const GpuMesh* {
            if (!mesh || mesh->indices.empty()) return nullptr;
            auto [entry, inserted] = meshes.try_emplace(mesh.get());
            auto& target = entry->second;
            target.used = geometry_tick;
            if (inserted) {
                target.source = mesh;
                target.size = mesh->vertices.size() * sizeof(Vertex) + mesh->indices.size() * sizeof(std::uint32_t);
                bytes += (target.size + 15) / 16 * 16;
                fresh.push_back(&target);
            }
            return &target;
        };
        drawn.assign(1, resident(ground_mesh));
        for (const auto& object : scene.objects) {
            if (!object.visible) { drawn.push_back(nullptr); continue; }
            const bool local = render_mesh(object) == effective_mesh(object);
            const auto* mesh = local ? &local_mesh(object) : &render_mesh(object);
            // Only raster rendering substitutes hidden distance levels. Never change the editable scene.
            if (local && !object.decal && !object.rig && !object.lod_of && !levels.empty()) {
                const auto distance = glm::distance(object.position, eye);
                float best = 0;
                const auto consider = [&](std::uint64_t base) {
                    const auto found = levels.find(base);
                    if (!base || found == levels.end()) return;
                    for (const auto* level : found->second) {
                        if (level->lod_distance > distance || level->lod_distance <= best ||
                            level->material_count() > object.material_count()) continue;
                        mesh = &modified_mesh(*level);
                        best = level->lod_distance;
                    }
                };
                consider(object.id);
                if (object.instance_of != object.id) consider(object.instance_of);
            }
            drawn.push_back(resident(*mesh));
        }
        // Keep recent meshes for a few frames, so that crossing a level distance does not upload them again.
        std::erase_if(meshes, [&](auto& entry) {
            auto& mesh = entry.second;
            if (mesh.used + 4 > geometry_tick) return false;
            Retired unused{.submission = submissions + 1};
            unused.block = mesh.block;
            unused.offset = mesh.offset;
            unused.size = (mesh.size + sizeof(Vertex) - 1) / sizeof(Vertex) * sizeof(Vertex);
            retired.push_back(unused);
            return true;
        });
        if (fresh.empty()) return;
        begin_staging(frame, bytes);
        std::vector<StagedCopy> copies;
        for (auto* target : fresh) {
            const auto aligned = (target->size + sizeof(Vertex) - 1) / sizeof(Vertex) * sizeof(Vertex);
            std::tie(target->block, target->offset) = allocate_geometry(aligned);
            if (target->offset / sizeof(Vertex) > INT32_MAX ||
                (target->offset + target->size) / sizeof(std::uint32_t) > UINT32_MAX)
                throw std::runtime_error("Raster index capacity exceeded");
            write_mesh(*target, *target->source,
                       stage(frame, copies, geometry[target->block].buffer.handle, target->offset, target->size));
        }
        record_copies(command, frame, copies);
        const VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                                    VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                             0, 1, &ready, 0, nullptr, 0, nullptr);
    }

