// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/session.hpp"
#include <glm/mat4x4.hpp>
#include <filesystem>
#include <memory>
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
};

struct RenderRequest {
    std::filesystem::path path;
    int width = 1280, height = 720, samples = 16;
    bool path_trace = true;
    bool software = false;
    bool denoise = false;
};

class VulkanViewport {
public:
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
