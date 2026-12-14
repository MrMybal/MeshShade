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

namespace {

struct BakeFrame {
    glm::vec3 center;
    float radius;
};

BakeFrame reference_frame(const Mesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty())
        throw cymcp::Error("MeshBake", "Select a mesh with UV coordinates");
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
    return {center, radius};
}

sx::MeshData convert_mesh(const Mesh& mesh, const BakeFrame& frame, glm::vec3 offset) {
    const auto& [center, radius] = frame;
    const auto point = [](glm::vec3 v) { return sx::float3{v.x, v.z, -v.y}; };
    sx::MeshData source;
    source.indices = mesh.indices;
    source.vertices.reserve(mesh.vertices.size());
    auto minimum = mesh.vertices.front().position, maximum = minimum;
    const auto transform = [&](glm::vec3 p) { return point((p + (offset - center)) / radius); };
    for (const auto& vertex : mesh.vertices) {
        minimum = glm::min(minimum, vertex.position);
        maximum = glm::max(maximum, vertex.position);
        source.vertices.push_back({transform(vertex.position), point(vertex.normal), {vertex.uv.x, 1.f - vertex.uv.y}});
    }
    const auto a = transform(minimum), b = transform(maximum);
    source.boundsMin = {a.x, a.y, b.z};
    source.boundsMax = {b.x, b.y, a.z};
    return source;
}

std::jthread watch_bake(const cymcp::Cancellation& cancellation, std::atomic_bool& cancelled) {
    return std::jthread([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            if (cancellation.cancelled() || cymcp::Clock::now() >= cancellation.deadline) {
                cancelled.store(true);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    });
}

void write_map(const std::filesystem::path& output, const std::vector<float>& values, int size, int channels,
               const cymcp::Cancellation& cancellation) {
    cancellation.check();
    std::vector<std::uint8_t> pixels;
    pixels.reserve(values.size());
    for (const auto value : values)
        pixels.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f)));
    auto temporary = output;
    temporary += "." + cymcp::random_token(16) + ".tmp";
    try {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        const auto write = [](void* context, void* data, int count) {
            static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), count);
        };
        const bool written = stbi_write_png_to_func(write, &file, size, size, channels, pixels.data(), size * channels);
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

} // namespace

void bake_shaderixel_maps(const Mesh& mesh, const std::filesystem::path& output, int resolution, int rays,
                          const cymcp::Cancellation& cancellation) {
    if (output.extension() != ".png") throw cymcp::Error("ImageFormat", "Choose a .png mesh-map output");
    cancellation.check();
    const auto source = convert_mesh(mesh, reference_frame(mesh), {});
    sx::MeshMapsOptions options;
    options.size = resolution;
    options.aoRays = rays;
    std::atomic_bool cancelled{};
    auto watch = watch_bake(cancellation, cancelled);
    const auto maps = sx::BakeMeshMaps(source, options, nullptr, &cancelled);
    watch.request_stop();
    cancellation.check();
    if (!maps.ok) throw cymcp::Error("MeshBake", maps.error);
    write_map(output, maps.rgba, maps.size, 4, cancellation);
}

// Both inputs are evaluated meshes. Use one low-poly reference frame so
// independent origins, nonuniform scales and small relief remain meaningful.
cymcp::Json bake_high_to_low(const Mesh& low, const Mesh& high, glm::vec3 offset,
                             const std::filesystem::path& directory, const cymcp::Json& params,
                             const cymcp::Cancellation& cancellation) {
    namespace fs = std::filesystem;
    using cymcp::Error;
    cancellation.check();
    if (low.indices.empty() || high.indices.empty()) throw Error("MeshBake", "Select two nonempty surfaces");
    if (fs::exists(directory) && (!fs::is_directory(directory) || !fs::is_empty(directory)))
        throw Error("MeshBake", "Choose a new or empty bake directory");
    const auto frame = reference_frame(low);
    const auto target = convert_mesh(low, frame, {});
    const auto detail = convert_mesh(high, frame, offset);
    sx::BakeOptions options;
    options.size = params.value("resolution", 1024);
    options.aoRays = params.value("rays", 16);
    options.front = params.value("front", .05f * frame.radius) / frame.radius;
    options.back = params.value("back", .05f * frame.radius) / frame.radius;
    options.padding = params.value("padding", 16);
    options.strictUV = true;
    const bool directx = params.value("directx_normal", true);
    std::atomic_bool cancelled{};
    auto watch = watch_bake(cancellation, cancelled);
    auto maps = sx::BakeMeshes(target, &detail, options, nullptr, &cancelled);
    watch.request_stop();
    cancellation.check();
    if (!maps.ok) throw Error("MeshBake", maps.error);
    if (maps.misses == maps.texels)
        throw Error("MeshBake", "All projection rays missed. Check alignment, low-poly normals and front/back distances");
    if (!directx)
        for (std::size_t i = 1; i < maps.normal.size(); i += 3) maps.normal[i] = 1.f - maps.normal[i];

    cymcp::Json files = cymcp::Json::object();
    fs::create_directories(directory);
    const auto stage = directory / (".bake-" + cymcp::random_token(16));
    if (!fs::create_directory(stage)) throw Error("MeshBake", "Cannot create bake staging directory");
    std::vector<fs::path> published;
    try {
        const auto save = [&](const char* name, const std::vector<float>& data, int channels) {
            const auto leaf = std::string(name) + ".png";
            write_map(stage / leaf, data, maps.size, channels, cancellation);
            files[name] = cymcp::path_utf8(directory / leaf);
        };
        save("normal", maps.normal, 3);
        save("curvature", maps.curvature, 1);
        save("ao", maps.ao, 1);
        save("height", maps.height, 1);
        save("thickness", maps.thickness, 1);
        save("mesh_maps", maps.maps, 4);
        for (const auto& [key, file] : files.items()) {
            cancellation.check();
            const auto leaf = key + ".png";
            // copy_file fails on collisions, including a concurrent second bake.
            fs::copy_file(stage / leaf, directory / leaf);
            published.push_back(directory / leaf);
        }
        fs::remove_all(stage);
    } catch (...) {
        std::error_code ignored;
        for (const auto& file : published) fs::remove(file, ignored);
        fs::remove_all(stage, ignored);
        throw;
    }
    return {{"maps", files}, {"resolution", maps.size}, {"texels", maps.texels}, {"misses", maps.misses},
            {"front", options.front * frame.radius}, {"back", options.back * frame.radius},
            {"directx_normal", directx}, {"attached", false}, {"low_triangles", low.indices.size() / 3},
            {"high_triangles", high.indices.size() / 3}};
}

} // namespace meshshade
