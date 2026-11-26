// SPDX-License-Identifier: GPL-3.0-or-later

    VkDeviceAddress address(const Buffer& buffer) const {
        VkBufferDeviceAddressInfo query{};
        query.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        query.buffer = buffer.handle;
        return vkGetBufferDeviceAddress(device, &query);
    }

    void clear_acceleration() {
        if (top_level) vkDestroyAccelerationStructureKHR(device, top_level, nullptr);
        if (bottom_level) vkDestroyAccelerationStructureKHR(device, bottom_level, nullptr);
        top_level = bottom_level = VK_NULL_HANDLE;
        release(top_storage);
        release(bottom_storage);
        release(ray_vertices);
        release(ray_instances);
        release(ray_scratch);
    }

    VkAccelerationStructureKHR create_acceleration(Buffer& storage, VkAccelerationStructureTypeKHR type,
                                                     VkDeviceSize bytes) {
        reserve(storage, bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
        VkAccelerationStructureCreateInfoKHR info{};
        info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        info.buffer = storage.handle;
        info.type = type;
        info.size = bytes;
        VkAccelerationStructureKHR result{};
        check(vkCreateAccelerationStructureKHR(device, &info, nullptr, &result));
        return result;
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
        if (ray_revision != path_revision) {
            check(vkDeviceWaitIdle(device));
            clear_acceleration();
            const auto primitives = static_cast<std::uint32_t>(path.triangles.size());
            constexpr auto input = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                   VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
            reserve(ray_vertices, static_cast<VkDeviceSize>(primitives) * 3 * sizeof(glm::vec4), input);
            for (std::size_t i = 0; i < path.triangles.size(); ++i) {
                const auto& triangle = path.triangles[i];
                const std::array vertices{triangle.a, triangle.b, triangle.c};
                std::memcpy(ray_vertices.mapped + i * sizeof(vertices), vertices.data(), sizeof(vertices));
            }
            VkAccelerationStructureGeometryKHR geometry{};
            geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& triangles = geometry.geometry.triangles;
            triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            triangles.vertexData.deviceAddress = address(ray_vertices);
            triangles.vertexStride = sizeof(glm::vec4);
            triangles.maxVertex = 3 * primitives - 1;
            triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
            VkAccelerationStructureBuildGeometryInfoKHR bottom{};
            bottom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
            bottom.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            bottom.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
            bottom.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
            bottom.geometryCount = 1;
            bottom.pGeometries = &geometry;
            const auto bottom_sizes = build_sizes(bottom, primitives);
            bottom_level = create_acceleration(bottom_storage, bottom.type, bottom_sizes.accelerationStructureSize);
            bottom.dstAccelerationStructure = bottom_level;
            VkAccelerationStructureDeviceAddressInfoKHR bottom_address{};
            bottom_address.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
            bottom_address.accelerationStructure = bottom_level;

            VkAccelerationStructureInstanceKHR object{};
            object.transform = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
            object.mask = 255;
            object.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
            object.accelerationStructureReference = vkGetAccelerationStructureDeviceAddressKHR(device, &bottom_address);
            reserve(ray_instances, sizeof(object), input);
            std::memcpy(ray_instances.mapped, &object, sizeof(object));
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
            top_level = create_acceleration(top_storage, top.type, top_sizes.accelerationStructureSize);
            top.dstAccelerationStructure = top_level;

            const auto bytes = std::max(bottom_sizes.buildScratchSize, top_sizes.buildScratchSize);
            reserve(ray_scratch, bytes + ray_scratch_alignment,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
            const auto scratch = address(ray_scratch);
            bottom.scratchData.deviceAddress = top.scratchData.deviceAddress =
                (scratch + ray_scratch_alignment - 1) & ~(ray_scratch_alignment - 1);
            const VkAccelerationStructureBuildRangeInfoKHR bottom_range{primitives, 0, 0, 0};
            const VkAccelerationStructureBuildRangeInfoKHR top_range{1, 0, 0, 0};
            const auto* bottom_ranges = &bottom_range;
            const auto* top_ranges = &top_range;
            constexpr auto stage = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            vkCmdBuildAccelerationStructuresKHR(command, 1, &bottom, &bottom_ranges);
            VkMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                                    VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            vkCmdPipelineBarrier(command, stage, stage, 0, 1, &barrier, 0, nullptr, 0, nullptr);
            vkCmdBuildAccelerationStructuresKHR(command, 1, &top, &top_ranges);
            barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
            vkCmdPipelineBarrier(command, stage, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 0, 1, &barrier, 0, nullptr, 0, nullptr);
            ray_revision = path_revision;
        }
        if (frame.ray_revision == ray_revision) return;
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
        frame.ray_revision = ray_revision;
    }
