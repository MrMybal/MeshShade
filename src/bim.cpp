// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/bim.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace meshshade {
namespace {
struct Opening { float left, right, bottom, top; };

float coordinate(const cymcp::Json& entry, const char* name) {
    const auto value = entry.at(name).get<float>();
    if (!std::isfinite(value)) throw cymcp::Error("InvalidOpening", "Opening coordinates must be finite");
    return value;
}

void quad(Mesh& mesh, const std::array<glm::vec3, 4>& points, glm::vec3 normal) {
    constexpr std::array<glm::vec2, 4> uv{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    for (std::size_t i = 0; i < points.size(); ++i) mesh.vertices.push_back({points[i], normal, uv[i]});
    mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
}
} // namespace

std::shared_ptr<const Mesh> wall_mesh(glm::vec3 dimensions, const cymcp::Json& entries, bool along_y) {
    constexpr float tolerance = 1e-6f;
    if (!entries.is_array() || entries.size() > 32)
        throw cymcp::Error("InvalidOpening", "A wall accepts up to 32 rectangular openings");
    if (along_y) std::swap(dimensions.x, dimensions.y);
    std::vector<Opening> openings;
    std::vector<float> xs{0, dimensions.x}, zs{0, dimensions.z};
    std::set<unsigned> ids;
    for (const auto& entry : entries) {
        const auto id = entry.at("id").get<unsigned>();
        if (!id || !ids.insert(id).second)
            throw cymcp::Error("InvalidOpening", "Opening IDs must be unique and nonzero");
        const float offset = coordinate(entry, "offset"), sill = coordinate(entry, "sill");
        const float width = coordinate(entry, "width"), height = coordinate(entry, "height");
        if (offset < 0 || sill < 0 || width < 0.001f || height < 0.001f ||
            offset + width > dimensions.x + tolerance || sill + height > dimensions.z + tolerance)
            throw cymcp::Error("InvalidOpening", "Opening must fit entirely inside the wall");
        const Opening next{offset, std::min(offset + width, dimensions.x), sill, std::min(sill + height, dimensions.z)};
        for (const auto& value : openings) {
            if (std::min(next.right, value.right) - std::max(next.left, value.left) > tolerance &&
                std::min(next.top, value.top) - std::max(next.bottom, value.bottom) > tolerance)
                throw cymcp::Error("InvalidOpening", "Wall openings overlap");
        }
        openings.push_back(next);
        xs.insert(xs.end(), {next.left, next.right});
        zs.insert(zs.end(), {next.bottom, next.top});
    }
    for (auto* cuts : {&xs, &zs}) {
        std::ranges::sort(*cuts);
        cuts->erase(std::unique(cuts->begin(), cuts->end()), cuts->end());
    }
    const auto columns = xs.size() - 1, rows = zs.size() - 1;
    std::vector<bool> solid(columns * rows, true);
    for (std::size_t z = 0; z < rows; ++z) {
        for (std::size_t x = 0; x < columns; ++x) {
            const float u = (xs[x] + xs[x + 1]) * 0.5f, v = (zs[z] + zs[z + 1]) * 0.5f;
            solid[z * columns + x] = std::ranges::none_of(openings, [=](const Opening& hole) {
                return u > hole.left && u < hole.right && v > hole.bottom && v < hole.top;
            });
        }
    }
    auto mesh = std::make_shared<Mesh>();
    const float y0 = -dimensions.y * 0.5f, y1 = -y0;
    for (std::size_t z = 0; z < rows; ++z) {
        for (std::size_t x = 0; x < columns; ++x) {
            const auto cell = z * columns + x;
            if (!solid[cell]) continue;
            const float a = xs[x] - dimensions.x * 0.5f, b = xs[x + 1] - dimensions.x * 0.5f;
            const float c = zs[z] - dimensions.z * 0.5f, d = zs[z + 1] - dimensions.z * 0.5f;
            quad(*mesh, {{{a,y0,c}, {b,y0,c}, {b,y0,d}, {a,y0,d}}}, {0,-1,0});
            quad(*mesh, {{{a,y1,c}, {a,y1,d}, {b,y1,d}, {b,y1,c}}}, {0,1,0});
            if (!x || !solid[cell - 1]) quad(*mesh, {{{a,y0,c}, {a,y0,d}, {a,y1,d}, {a,y1,c}}}, {-1,0,0});
            if (x + 1 == columns || !solid[cell + 1]) quad(*mesh, {{{b,y0,c}, {b,y1,c}, {b,y1,d}, {b,y0,d}}}, {1,0,0});
            if (!z || !solid[cell - columns]) quad(*mesh, {{{a,y0,c}, {a,y1,c}, {b,y1,c}, {b,y0,c}}}, {0,0,-1});
            if (z + 1 == rows || !solid[cell + columns]) quad(*mesh, {{{a,y0,d}, {b,y0,d}, {b,y1,d}, {a,y1,d}}}, {0,0,1});
        }
    }
    if (mesh->indices.empty()) throw cymcp::Error("InvalidOpening", "Openings remove the entire wall");
    if (along_y) {
        for (auto& vertex : mesh->vertices) {
            vertex.position = {-vertex.position.y, vertex.position.x, vertex.position.z};
            vertex.normal = {-vertex.normal.y, vertex.normal.x, vertex.normal.z};
        }
    }
    return mesh;
}
} // namespace meshshade
