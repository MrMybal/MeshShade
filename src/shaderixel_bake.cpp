// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/textures.hpp"
#include "meshshade/geometry.hpp"
#include "mesh/MeshBake.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <atomic>
#include <cmath>
#include <fstream>
#include <thread>

namespace meshshade {

void bake_shaderixel_maps(const Mesh& mesh, const std::filesystem::path& output, int resolution, int rays,
                          const cymcp::Cancellation& cancellation) {
    if (output.extension() != ".png") throw cymcp::Error("ImageFormat", "Choose a .png mesh-map output");
    cancellation.check();
    if (mesh.vertices.empty() || mesh.indices.empty())
        throw cymcp::Error("MeshBake", "Select a mesh with UV coordinates");
    const auto point = [](glm::vec3 v) { return sx::float3{v.x, v.z, -v.y}; };
    auto low = mesh.vertices.front().position, high = low;
    for (const auto& vertex : mesh.vertices) {
        low = glm::min(low, vertex.position);
        high = glm::max(high, vertex.position);
        if (glm::any(glm::lessThan(vertex.uv, glm::vec2(0))) || glm::any(glm::greaterThan(vertex.uv, glm::vec2(1))))
            throw cymcp::Error("MeshBake", "Use a non-overlapping UV layout inside the 0–1 tile");
    }
    const auto center = (low + high) * 0.5f;
    float radius = 0;
    for (const auto& vertex : mesh.vertices) radius = std::max(radius, glm::length(vertex.position - center));
    if (radius < 1e-8f) throw cymcp::Error("MeshBake", "The mesh has no surface");
    sx::MeshData source;
    source.indices = mesh.indices;
    source.vertices.reserve(mesh.vertices.size());
    const auto a = point((low - center) / radius), b = point((high - center) / radius);
    source.boundsMin = {a.x, a.y, b.z};
    source.boundsMax = {b.x, b.y, a.z};
    for (const auto& vertex : mesh.vertices) {
        source.vertices.push_back({point((vertex.position - center) / radius), point(vertex.normal),
                                   {vertex.uv.x, 1.f - vertex.uv.y}});
    }
    sx::MeshMapsOptions options;
    options.size = resolution;
    options.aoRays = rays;
    std::atomic_bool cancelled{};
    std::jthread watch([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            if (cancellation.cancelled() || cymcp::Clock::now() >= cancellation.deadline) {
                cancelled.store(true);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    });
    const auto maps = sx::BakeMeshMaps(source, options, nullptr, &cancelled);
    watch.request_stop();
    cancellation.check();
    if (!maps.ok) throw cymcp::Error("MeshBake", maps.error);
    std::vector<std::uint8_t> pixels;
    pixels.reserve(maps.rgba.size());
    for (const auto value : maps.rgba)
        pixels.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f)));
    auto temporary = output;
    temporary += "." + cymcp::random_token(16) + ".tmp";
    try {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        const auto write = [](void* context, void* data, int count) {
            static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), count);
        };
        const bool written = stbi_write_png_to_func(write, &file, maps.size, maps.size, 4, pixels.data(), maps.size * 4);
        file.close();
        if (!written || !file) throw cymcp::Error("MeshBake", "Could not write the mesh-map PNG");
        cancellation.check();
        std::filesystem::rename(temporary, output);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}

} // namespace meshshade
