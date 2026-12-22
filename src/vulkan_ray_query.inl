// SPDX-License-Identifier: GPL-3.0-or-later

    VkDeviceAddress address(const Buffer& buffer) const {
        VkBufferDeviceAddressInfo query{};
        query.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        query.buffer = buffer.handle;
        return vkGetBufferDeviceAddress(device, &query);
    }

    void clear_acceleration() {
        retire(top_level);
        retire(bottom_level);
        retire(top_storage);
        retire(bottom_storage);
        retire(ray_indices);
        retire(ray_instances);
        retire(ray_scratch);
        ray_pattern = 0;
        bottom_size = top_size = 0;
        ray_content = 0;
    }

    // Rebuild in place when the storage is large enough. Returns true when the handle changed.
    bool prepare_storage(VkAccelerationStructureKHR& result, Buffer& storage, VkDeviceSize& size,
                         VkAccelerationStructureTypeKHR type, VkDeviceSize bytes) {
        if (result && bytes <= size) return false;
        retire(result);
        retire(storage);
        reserve(storage, bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, Residency::device);
        VkAccelerationStructureCreateInfoKHR info{};
        info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        info.buffer = storage.handle;
        info.type = type;
        info.size = bytes;
        check(vkCreateAccelerationStructureKHR(device, &info, nullptr, &result));
        size = bytes;
        return true;
    }

    VkAccelerationStructureBuildSizesInfoKHR build_sizes(
            const VkAccelerationStructureBuildGeometryInfoKHR& info, std::uint32_t primitives) const {
        VkAccelerationStructureBuildSizesInfoKHR sizes{};
        sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                &info, &primitives, &sizes);
        return sizes;
    }

    void prepare_acceleration(VkCommandBuffer command, Frame& frame) {
        if (!top_level || ray_content != path_content) {
            const auto primitives = static_cast<std::uint32_t>(path.triangles.size());
            constexpr auto input = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                   VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
            constexpr auto build_stage = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            // The three positions open every path triangle, nine vectors apart. This pattern only grows.
            constexpr std::uint32_t step = sizeof(PathTriangle) / sizeof(glm::vec4);
            if (primitives > ray_pattern) {
                const auto count = primitives + std::min<std::size_t>(primitives / 2, 1 << 20);
                const auto bytes = count * 3 * sizeof(std::uint32_t);
                retire(ray_indices);
                reserve(ray_indices, bytes, input | VK_BUFFER_USAGE_TRANSFER_DST_BIT, Residency::device, true);
                begin_staging(frame, bytes);
                std::vector<StagedCopy> copies;
                auto* output = reinterpret_cast<std::uint32_t*>(stage(frame, copies, ray_indices.handle, 0, bytes));
                for (std::size_t i = 0; i < count; ++i) for (std::uint32_t corner = 0; corner < 3; ++corner)
                    *output++ = static_cast<std::uint32_t>(i) * step + corner;
                record_copies(command, frame, copies);
                const VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                                            VK_ACCESS_SHADER_READ_BIT};
                vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, build_stage,
                                     0, 1, &ready, 0, nullptr, 0, nullptr);
                ray_pattern = count;
            }
            VkAccelerationStructureGeometryKHR shape{};
            shape.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            shape.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            shape.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& triangles = shape.geometry.triangles;
            triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            triangles.vertexData.deviceAddress = address(path_triangles);
            triangles.vertexStride = sizeof(glm::vec4);
            triangles.maxVertex = step * (primitives - 1) + 2;
            triangles.indexType = VK_INDEX_TYPE_UINT32;
            triangles.indexData.deviceAddress = address(ray_indices);
            VkAccelerationStructureBuildGeometryInfoKHR bottom{};
            bottom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
            bottom.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            bottom.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
            bottom.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
            bottom.geometryCount = 1;
            bottom.pGeometries = &shape;
            const auto bottom_sizes = build_sizes(bottom, primitives);
            const bool moved = prepare_storage(bottom_level, bottom_storage, bottom_size, bottom.type,
                                               bottom_sizes.accelerationStructureSize);
            bottom.dstAccelerationStructure = bottom_level;
            VkAccelerationStructureDeviceAddressInfoKHR bottom_address{};
            bottom_address.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
            bottom_address.accelerationStructure = bottom_level;

            VkAccelerationStructureInstanceKHR object{};
            object.transform = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
            object.mask = 255;
            object.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
            object.accelerationStructureReference = vkGetAccelerationStructureDeviceAddressKHR(device, &bottom_address);
            if (moved || !ray_instances.handle) {
                retire(ray_instances);
                reserve(ray_instances, sizeof(object), input);
                std::memcpy(ray_instances.mapped, &object, sizeof(object));
            }
            VkAccelerationStructureGeometryKHR instances{};
            instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            instances.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
            instances.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
            instances.geometry.instances.data.deviceAddress = address(ray_instances);
            auto top = bottom;
            top.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
            top.pGeometries = &instances;
            top.dstAccelerationStructure = VK_NULL_HANDLE;
            const auto top_sizes = build_sizes(top, 1);
            if (prepare_storage(top_level, top_storage, top_size, top.type, top_sizes.accelerationStructureSize))
                ++ray_version;
            top.dstAccelerationStructure = top_level;

            const auto bytes = std::max(bottom_sizes.buildScratchSize, top_sizes.buildScratchSize);
            reserve(ray_scratch, bytes + ray_scratch_alignment,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, Residency::device);
            const auto scratch = address(ray_scratch);
            bottom.scratchData.deviceAddress = top.scratchData.deviceAddress =
                (scratch + ray_scratch_alignment - 1) & ~(ray_scratch_alignment - 1);
            const VkAccelerationStructureBuildRangeInfoKHR bottom_range{primitives, 0, 0, 0};
            const VkAccelerationStructureBuildRangeInfoKHR top_range{1, 0, 0, 0};
            const auto* bottom_ranges = &bottom_range;
            const auto* top_ranges = &top_range;
            // Earlier frames may still trace or build with the same storage and scratch memory.
            VkMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                                    VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | build_stage, build_stage,
                                 0, 1, &barrier, 0, nullptr, 0, nullptr);
            vkCmdBuildAccelerationStructuresKHR(command, 1, &bottom, &bottom_ranges);
            barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                                    VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            vkCmdPipelineBarrier(command, build_stage, build_stage, 0, 1, &barrier, 0, nullptr, 0, nullptr);
            vkCmdBuildAccelerationStructuresKHR(command, 1, &top, &top_ranges);
            barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
            vkCmdPipelineBarrier(command, build_stage, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 0, 1, &barrier, 0, nullptr, 0, nullptr);
            ray_content = path_content;
        }
        if (frame.ray_version == ray_version) return;
        VkWriteDescriptorSetAccelerationStructureKHR acceleration{};
        acceleration.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        acceleration.accelerationStructureCount = 1;
        acceleration.pAccelerationStructures = &top_level;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.pNext = &acceleration;
        write.dstSet = frame.path_set;
        write.dstBinding = 4;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        frame.ray_version = ray_version;
    }
