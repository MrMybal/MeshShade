// SPDX-License-Identifier: GPL-3.0-or-later

    void denoise_image(const std::filesystem::path& resources, VkCommandBuffer command,
                       VkExtent2D size, VkDeviceSize bytes) {
        constexpr std::array bindings{
            VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        };
        const VkDescriptorSetLayoutCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            nullptr, 0, static_cast<std::uint32_t>(bindings.size()), bindings.data()};
        check(vkCreateDescriptorSetLayout(device, &descriptors, nullptr, &denoise_descriptors));
        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 2 * sizeof(std::uint32_t)};
        const VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            nullptr, 0, 1, &denoise_descriptors, 1, &push};
        check(vkCreatePipelineLayout(device, &layout_info, nullptr, &denoise_layout));
        const auto module = shader(resources / "denoise-compute.spv");
        const VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "computeMain", nullptr};
        const VkComputePipelineCreateInfo pipeline_info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            nullptr, 0, stage, denoise_layout, VK_NULL_HANDLE, -1};
        const auto result = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
                                                      &denoise_pipeline);
        vkDestroyShaderModule(device, module, nullptr);
        check(result);

        constexpr std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1},
                                   VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
        const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            nullptr, 0, 1, static_cast<std::uint32_t>(sizes.size()), sizes.data()};
        check(vkCreateDescriptorPool(device, &pool, nullptr, &denoise_pool));
        const VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            nullptr, denoise_pool, 1, &denoise_descriptors};
        VkDescriptorSet set{};
        check(vkAllocateDescriptorSets(device, &allocation, &set));
        const VkDescriptorImageInfo image{VK_NULL_HANDLE, render_target.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorBufferInfo buffer{readback.handle, 0, bytes};
        const std::array writes{
            VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1,
                                 VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &image, nullptr, nullptr},
            VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1,
                                 VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffer, nullptr},
        };
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, denoise_pipeline);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, denoise_layout, 0, 1, &set, 0, nullptr);
        const std::array extent{size.width, size.height};
        vkCmdPushConstants(command, denoise_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, push.size, extent.data());
        vkCmdDispatch(command, (size.width + 7) / 8, (size.height + 7) / 8, 1);
    }
