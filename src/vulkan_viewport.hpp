// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/session.hpp"
#include <glm/mat4x4.hpp>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

struct GLFWwindow;
struct ImDrawData;

namespace meshshade {

struct ViewRect {
    float x, y, width, height;
};

struct ViewCamera {
    glm::vec3 eye;
    glm::mat4 clip;
    bool grid = true;
    std::span<const glm::vec4> walk_lighting{};
};

struct RenderRequest {
    std::filesystem::path path;
    int width = 1280, height = 720, samples = 16;
    bool path_trace = true;
    bool software = false;
    bool denoise = false;
    bool grid = true;
};

struct VulkanError : std::runtime_error {
    explicit VulkanError(int result) : std::runtime_error("Vulkan error " + std::to_string(result)), result(result) {}
    bool device_lost() const { return result == -4; }
    int result;
};

class VulkanViewport {
public:
    static constexpr int preview_sample_limit = 64;
    VulkanViewport(GLFWwindow* window, const std::filesystem::path& resources, bool capture = false);
    ~VulkanViewport();
    bool render(ImDrawData* ui, const Scene& scene, const ViewRect& view,
                const ViewCamera& camera, bool path_preview, const std::filesystem::path& capture = {});
    const std::string& device_name() const;
    bool hardware_ray_query() const;
    std::size_t path_capacity() const;
    int preview_samples() const;
    static cymcp::Json render_file(const std::filesystem::path& resources, const Scene& scene,
                                   const ViewCamera& camera, const RenderRequest& request);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace meshshade
