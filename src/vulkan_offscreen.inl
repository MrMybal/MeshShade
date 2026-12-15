// SPDX-License-Identifier: GPL-3.0-or-later

    cymcp::Json render_file(const std::filesystem::path& resources, const Scene& scene,
                           const ViewCamera& camera, const RenderRequest& request) {
        if (request.width <= 0 || request.height <= 0 || request.width > 4096 || request.height > 4096 ||
            request.samples < 1 || request.samples > 64)
            throw std::invalid_argument("Render resolution or sample count is outside the supported range");
        if (request.denoise && !request.path_trace)
            throw std::invalid_argument("Denoising is available for path tracing");
        create_instance();
        create_device(request.denoise);
        create_path_descriptors();
        create_descriptor_pool(1);
        swap.Width = request.width;
        swap.Height = request.height;
        swap.SurfaceFormat.format = VK_FORMAT_R8G8B8A8_UNORM;
        swap.AttachmentDesc.finalLayout = request.denoise ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL :
                                                          VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        create_pass();
        create_pipeline(resources, request.path_trace);
        if (!request.path_trace) create_pipeline(resources, false, false, false, true);
        if (ray_query && request.path_trace && !request.software)
            create_pipeline(resources, true, true);
        const VkExtent2D size{static_cast<std::uint32_t>(request.width), static_cast<std::uint32_t>(request.height)};
        create_image(render_target, size, swap.SurfaceFormat.format,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                         (request.denoise ? VK_IMAGE_USAGE_SAMPLED_BIT : VK_IMAGE_USAGE_TRANSFER_SRC_BIT),
                     1, VK_IMAGE_VIEW_TYPE_2D);
        frames.resize(1);
        auto& frame = frames.front();
        create_swap_frame(frame, render_target.view);
        const auto bytes = static_cast<VkDeviceSize>(size.width) * size.height * 4;
        reserve(readback, bytes, request.denoise ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT :
                                                   VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        VkCommandPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.queueFamilyIndex = family;
        check(vkCreateCommandPool(device, &pool, nullptr, &render_pool));
        VkCommandBufferAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocation.commandPool = render_pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        VkCommandBuffer command{};
        check(vkAllocateCommandBuffers(device, &allocation, &command));
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(command, &begin));
        prepare_atlas(scene, command, frame);
        upload_lights(frame, scene);
        if (request.path_trace) upload_path(frame, scene, ray_query && !request.software);
        else upload(frame, scene,camera.eye);
        const bool hardware = request.path_trace && ray_query && !request.software && !path.triangles.empty();
        if (hardware) prepare_acceleration(command, frame);
        std::array<VkClearValue, 2> clear{};
        clear[0].color = {{0.055f, 0.071f, 0.092f, 1}};
        clear[1].depthStencil = {1, 0};
        VkRenderPassBeginInfo render{};
        render.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render.renderPass = pass;
        render.framebuffer = frame.framebuffer;
        render.renderArea.extent = size;
        render.clearValueCount = static_cast<std::uint32_t>(clear.size());
        render.pClearValues = clear.data();
        vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
        draw_scene(command, frame, scene, {{0, 0}, size}, camera, request.path_trace, hardware, request.samples);
        vkCmdEndRenderPass(command);
        VkImageMemoryBarrier visibility{};
        visibility.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        visibility.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        visibility.dstAccessMask = request.denoise ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_TRANSFER_READ_BIT;
        visibility.oldLayout = swap.AttachmentDesc.finalLayout;
        visibility.newLayout = request.denoise ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : visibility.oldLayout;
        visibility.srcQueueFamilyIndex = visibility.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        visibility.image = render_target.handle;
        visibility.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const auto read_stage = request.denoise ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, read_stage,
                             0, 0, nullptr, 0, nullptr, 1, &visibility);
        if (request.denoise) {
            denoise_image(resources, command, size, bytes);
        } else {
            VkBufferImageCopy copy{};
            copy.imageExtent = {size.width, size.height, 1};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            vkCmdCopyImageToBuffer(command, render_target.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   readback.handle, 1, &copy);
        }
        VkMemoryBarrier host{};
        host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        host.srcAccessMask = request.denoise ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_TRANSFER_WRITE_BIT;
        host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command, read_stage, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &host, 0, nullptr, 0, nullptr);
        check(vkEndCommandBuffer(command));
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        check(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
        check(vkQueueWaitIdle(queue));

        auto temporary = request.path;
        temporary += "." + cymcp::random_token(16) + ".tmp";
        try {
            std::ofstream image_file(temporary, std::ios::binary | std::ios::trunc);
            const auto write = [](void* context, void* data, int count) {
                static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), count);
            };
            const bool written = stbi_write_png_to_func(write, &image_file, request.width, request.height, 4,
                                                       readback.mapped, request.width * 4) != 0;
            image_file.close();
            if (!written || !image_file) throw std::runtime_error("PNG could not be written");
            std::filesystem::rename(temporary, request.path);
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw;
        }
        return {{"path", cymcp::path_utf8(request.path)}, {"gpu", gpu}, {"width", request.width},
                {"height", request.height}, {"samples", request.path_trace ? request.samples : 1},
                {"denoised", request.denoise}, {"triangles", request.path_trace?count_triangles(scene):frame.raster_triangles},
                {"raster_draws",frame.raster_draws},
                {"texture_sets", atlas_contents.size()}, {"path_capacity", path_capacity(ray_query && !request.software)},
                {"backend", !request.path_trace ? "vulkan-raster" :
                    hardware ? "vulkan-ray-query" : "vulkan-software-bvh"}};
    }
