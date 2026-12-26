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
        // Path tracing samples full resolution images.
        mipmaps = !request.path_trace;
        hide_grid = !request.grid;
        create_path_descriptors();
        create_descriptor_pool(1);
        swap.Width = request.width;
        swap.Height = request.height;
        swap.SurfaceFormat.format = VK_FORMAT_R8G8B8A8_UNORM;
        swap.AttachmentDesc.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        if (request.path_trace) {
            // Tiles add up over several render passes and cover every pixel.
            swap.AttachmentDesc.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            swap.AttachmentDesc.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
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
                                                   VK_BUFFER_USAGE_TRANSFER_DST_BIT, Residency::readback);
        VkCommandPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.queueFamilyIndex = family;
        // The path tracer records the same buffer again for every batch of samples.
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        check(vkCreateCommandPool(device, &pool, nullptr, &render_pool));
        VkCommandBufferAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocation.commandPool = render_pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        VkCommandBuffer command{};
        check(vkAllocateCommandBuffers(device, &allocation, &command));
        const auto begin_commands = [&] {
            VkCommandBufferBeginInfo begin{};
            begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            check(vkBeginCommandBuffer(command, &begin));
        };
        const auto finish_commands = [&] {
            check(vkEndCommandBuffer(command));
            VkSubmitInfo submit{};
            submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &command;
            check(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
            ++submissions;
            check(vkQueueWaitIdle(queue));
        };
        begin_commands();
        prepare_atlas(scene, command, frame);
        upload_lights(frame, scene);
        if (request.path_trace) upload_path(command, frame, scene, ray_query && !request.software);
        else prepare_geometry(command, frame, scene, camera.eye);
        const bool hardware = request.path_trace && ray_query && !request.software && !path.triangles.empty();
        if (hardware) prepare_acceleration(command, frame);
        std::array<VkClearValue, 2> clear{};
        clear[0].color = {{0.055f, 0.071f, 0.092f, 1}};
        clear[1].depthStencil = {0, 0};
        VkRenderPassBeginInfo render{};
        render.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render.renderPass = pass;
        render.framebuffer = frame.framebuffer;
        render.renderArea.extent = size;
        render.clearValueCount = static_cast<std::uint32_t>(clear.size());
        render.pClearValues = clear.data();
        const VkRect2D area{{0, 0}, size};
        std::size_t submits = 1;
        if (request.path_trace) {
            const VkImageMemoryBarrier target{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
                render_target.handle, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &target);
            finish_commands();
            // One long submission trips the driver's watchdog and freezes the desktop. Tiles keep the same
            // pixels, because seeds and rays depend only on their position in the full image.
            constexpr std::uint32_t side = 128;
            std::vector<VkRect2D> tiles;
            for (std::uint32_t y = 0; y < size.height; y += side) for (std::uint32_t x = 0; x < size.width; x += side)
                tiles.push_back({{static_cast<int>(x), static_cast<int>(y)},
                                 {std::min(side, size.width - x), std::min(side, size.height - y)}});
            std::size_t next = 0;
            double group = 1;
            while (next < tiles.size()) {
                const auto end = std::min(tiles.size(), next + static_cast<std::size_t>(group));
                const auto started = std::chrono::steady_clock::now();
                begin_commands();
                vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
                for (; next < end; ++next)
                    draw_scene(command, frame, scene, area, camera, true, hardware, request.samples, false, &tiles[next]);
                vkCmdEndRenderPass(command);
                finish_commands();
                ++submits;
                const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
                group = std::max(1.0, group * std::clamp(.1 / std::max(seconds, 1e-4), .25, 4.0));
            }
            begin_commands();
            ++submits;
        } else {
            vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
            draw_scene(command, frame, scene, area, camera, false, false);
            vkCmdEndRenderPass(command);
        }
        VkImageMemoryBarrier visibility{};
        visibility.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        visibility.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        visibility.dstAccessMask = request.denoise ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_TRANSFER_READ_BIT;
        visibility.oldLayout = swap.AttachmentDesc.finalLayout;
        visibility.newLayout = request.denoise ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL :
                                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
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
        finish_commands();
        const auto pixels = read_back(static_cast<std::size_t>(bytes));

        auto temporary = request.path;
        temporary += "." + cymcp::random_token(16) + ".tmp";
        try {
            std::ofstream image_file(temporary, std::ios::binary | std::ios::trunc);
            const auto write = [](void* context, void* data, int count) {
                static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), count);
            };
            const bool written = stbi_write_png_to_func(write, &image_file, request.width, request.height, 4,
                                                       pixels.data(), request.width * 4) != 0;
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
                {"raster_draws",frame.raster_draws}, {"submits", submits},
                {"texture_sets", atlas_contents.size()}, {"path_capacity", path_capacity(ray_query && !request.software)},
                {"backend", !request.path_trace ? "vulkan-raster" :
                    hardware ? "vulkan-ray-query" : "vulkan-software-bvh"}};
    }
