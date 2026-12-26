// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/exchange.hpp"
#include "xatlas.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <cmath>

namespace meshshade {
using cymcp::Error;
using cymcp::Json;

Json unwrap_mesh(Mesh& mesh, const UnwrapOptions& options, const cymcp::Cancellation& cancellation) {
    if (mesh.indices.empty()) throw Error("Unwrap", "The mesh has no triangles");
    // Standard output belongs to the MCP transport.
    xatlas::SetPrint(nullptr, false);
    const std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> atlas(xatlas::Create(), xatlas::Destroy);
    xatlas::SetProgressCallback(atlas.get(), [](xatlas::ProgressCategory, int, void* data) {
        return !static_cast<const cymcp::Cancellation*>(data)->cancelled();
    }, const_cast<cymcp::Cancellation*>(&cancellation));
    std::vector<std::uint32_t> slots;
    slots.reserve(mesh.indices.size() / 3);
    for (std::size_t face = 0; face < mesh.face_count(); ++face)
        slots.insert(slots.end(), mesh.face_width(face) / 3, mesh.slot(face));
    // xatlas compares absolute areas. A metre-sized copy keeps millimetre and kilometre parts equivalent.
    auto low = mesh.vertices[mesh.indices[0]].position * options.scale, high = low;
    for (const auto index : mesh.indices) {
        low = glm::min(low, mesh.vertices[index].position * options.scale);
        high = glm::max(high, mesh.vertices[index].position * options.scale);
    }
    const auto size = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
    if (!(size > 0)) throw Error("Unwrap", "The mesh has no extent");
    std::vector<glm::vec3> positions, normals;
    positions.reserve(mesh.vertices.size());
    normals.reserve(mesh.vertices.size());
    for (const auto& vertex : mesh.vertices) {
        positions.push_back((vertex.position * options.scale - low) * (10.f / size));
        const auto normal = vertex.normal / options.scale;
        normals.push_back(glm::dot(normal, normal) > 0 ? glm::normalize(normal) : vertex.normal);
    }
    xatlas::MeshDecl input;
    input.vertexPositionData = positions.data();
    input.vertexPositionStride = sizeof(glm::vec3);
    input.vertexNormalData = normals.data();
    input.vertexNormalStride = sizeof(glm::vec3);
    input.vertexCount = static_cast<std::uint32_t>(positions.size());
    input.indexData = mesh.indices.data();
    input.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
    input.indexFormat = xatlas::IndexFormat::UInt32;
    input.faceMaterialData = slots.data();
    const auto added = xatlas::AddMesh(atlas.get(), input);
    if (added != xatlas::AddMeshError::Success)
        throw Error("Unwrap", xatlas::StringForEnum(added));
    xatlas::ChartOptions charts;
    charts.maxIterations = 2;
    if (options.seam_angle > 0) {
        // The growth cost of a hinge is weight * (1 - cos). Reaching maxCost at this angle starts a new chart.
        const auto limit = 1.f - std::cos(glm::radians(std::min(options.seam_angle, 89.f)));
        charts.normalDeviationWeight = charts.maxCost / std::max(limit, 1e-3f);
    }
    xatlas::PackOptions pack;
    pack.resolution = static_cast<std::uint32_t>(options.resolution);
    pack.padding = static_cast<std::uint32_t>(options.padding);
    pack.bilinear = true;
    xatlas::Generate(atlas.get(), charts, pack);
    cancellation.check();
    if (atlas->meshCount != 1 || !atlas->width || !atlas->height || atlas->meshes[0].indexCount != mesh.indices.size())
        throw Error("Unwrap", "No usable UV layout was produced");
    // The packer may round up beyond the requested tile, so normalize by the page it used.
    const auto& output = atlas->meshes[0];
    const float width = static_cast<float>(atlas->width), height = static_cast<float>(atlas->height);
    const auto page = std::max(width, height);
    Mesh result;
    result.face_sizes = mesh.face_sizes;
    result.face_materials = mesh.face_materials;
    result.custom_normals = mesh.custom_normals;
    result.vertices.reserve(output.vertexCount);
    std::size_t skipped = 0;
    for (std::uint32_t i = 0; i < output.vertexCount; ++i) {
        const auto& source = output.vertexArray[i];
        auto vertex = mesh.vertices[source.xref];
        const glm::vec2 uv{std::clamp(source.uv[0] / page, 0.f, 1.f), std::clamp(source.uv[1] / page, 0.f, 1.f)};
        skipped += source.chartIndex < 0;
        if (!options.second_channel) vertex.uv = uv;
        result.vertices.push_back(vertex);
        if (!mesh.colors.empty()) result.colors.push_back(mesh.colors[source.xref]);
        for (const auto layer : Mesh::extra_uvs()) {
            if (options.second_channel && layer == &Mesh::uv1) result.uv1.push_back(uv);
            else if (!(mesh.*layer).empty()) (result.*layer).push_back((mesh.*layer)[source.xref]);
        }
    }
    result.uv_present = true;
    result.indices.assign(output.indexArray, output.indexArray + output.indexCount);
    double used = 0;
    for (std::size_t i = 0; i < result.indices.size(); i += 3) {
        const auto at = [&](std::size_t k) {
            return options.second_channel ? result.uv1[result.indices[i + k]] : result.vertices[result.indices[i + k]].uv;
        };
        const auto a = at(0), u = at(1) - a, v = at(2) - a;
        used += std::abs(double(u.x) * v.y - double(u.y) * v.x) / 2;
    }
    const auto before = mesh.vertices.size();
    // Charts grow by triangle, so a seam may follow the diagonal of a quad.
    const auto cut = split_cut_quads(result);
    mesh = std::move(result);
    return {{"charts", output.chartCount}, {"channel", options.second_channel ? "uv1" : "uv"},
            {"coverage", used}, {"resolution", page}, {"padding", options.padding},
            {"split_vertices", mesh.vertices.size() > before ? mesh.vertices.size() - before : 0},
            {"split_quads", cut}, {"unmapped_vertices", skipped}};
}

} // namespace meshshade
