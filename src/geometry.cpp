// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/geometry.hpp"

#include <glm/geometric.hpp>
#include <glm/common.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <unordered_map>

namespace meshshade {
namespace {

using glm::vec3;
constexpr float tau = 2.0f * std::numbers::pi_v<float>;

class BrushGrid {
    using Cell = std::array<std::int64_t, 3>;
    struct CellHash {
        std::size_t operator()(const Cell& cell) const {
            std::size_t result = 0;
            for (auto value : cell)
                result ^= std::hash<std::int64_t>{}(value) + 0x9e3779b9u + (result << 6) + (result >> 2);
            return result;
        }
    };
    struct Location { Cell cell; std::size_t slot; };
    const double size_;
    std::unordered_map<Cell, std::vector<std::uint32_t>, CellHash> cells_;
    std::vector<Location> locations_;

    Cell key(vec3 point) const {
        return {static_cast<std::int64_t>(std::floor(point.x / size_)),
                static_cast<std::int64_t>(std::floor(point.y / size_)),
                static_cast<std::int64_t>(std::floor(point.z / size_))};
    }

public:
    BrushGrid(const Mesh& mesh, float radius) : size_(radius), locations_(mesh.vertices.size()) {
        for (std::uint32_t i = 0; i < mesh.vertices.size(); ++i) {
            const auto cell = key(mesh.vertices[i].position);
            auto& bin = cells_[cell];
            locations_[i] = {cell, bin.size()};
            bin.push_back(i);
        }
    }

    void candidates(vec3 center, std::vector<std::uint32_t>& output) const {
        output.clear();
        const auto origin = key(center);
        for (auto x = origin[0] - 1; x <= origin[0] + 1; ++x)
            for (auto y = origin[1] - 1; y <= origin[1] + 1; ++y)
                for (auto z = origin[2] - 1; z <= origin[2] + 1; ++z) {
                    const auto bin = cells_.find({x, y, z});
                    if (bin != cells_.end()) output.insert(output.end(), bin->second.begin(), bin->second.end());
                }
    }

    void move(std::uint32_t index, vec3 point) {
        const auto cell = key(point);
        auto& location = locations_[index];
        if (location.cell == cell) return;
        const auto previous = cells_.find(location.cell);
        auto& bin = previous->second;
        bin[location.slot] = bin.back();
        locations_[bin.back()].slot = location.slot;
        bin.pop_back();
        if (bin.empty()) cells_.erase(previous);
        auto& destination = cells_[cell];
        location = {cell, destination.size()};
        destination.push_back(index);
    }
};

auto vertex_neighbors(const Mesh& mesh) {
    std::vector<std::vector<std::uint32_t>> neighbors(mesh.vertices.size());
    for (std::size_t n = 0; n < mesh.indices.size(); n += 3) {
        for (std::size_t side = 0; side < 3; ++side) {
            const auto a = mesh.indices[n + side];
            const auto b = mesh.indices[n + (side + 1) % 3];
            neighbors[a].push_back(b);
            neighbors[b].push_back(a);
        }
    }
    for (auto& adjacent : neighbors) {
        std::ranges::sort(adjacent);
        adjacent.erase(std::unique(adjacent.begin(), adjacent.end()), adjacent.end());
    }
    return neighbors;
}

Mesh box(vec3 dimensions) {
    Mesh mesh;
    struct Face { vec3 normal, u, v; };
    constexpr std::array<Face, 6> faces{{
        {{ 1, 0, 0}, {0, 1, 0}, { 0, 0, 1}},
        {{-1, 0, 0}, {0, 1, 0}, { 0, 0,-1}},
        {{ 0, 1, 0}, {0, 0, 1}, { 1, 0, 0}},
        {{ 0,-1, 0}, {0, 0, 1}, {-1, 0, 0}},
        {{ 0, 0, 1}, {1, 0, 0}, { 0, 1, 0}},
        {{ 0, 0,-1}, {1, 0, 0}, { 0,-1, 0}},
    }};
    for (const Face& face : faces) {
        const auto start = static_cast<std::uint32_t>(mesh.vertices.size());
        const std::array corners{face.normal - face.u - face.v, face.normal + face.u - face.v,
                                 face.normal + face.u + face.v, face.normal - face.u + face.v};
        constexpr std::array<glm::vec2, 4> uv{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            mesh.vertices.push_back({corners[i] * dimensions * 0.5f, face.normal, uv[i]});
        }
        mesh.indices.insert(mesh.indices.end(),
                            {start, start + 1, start + 2, start, start + 2, start + 3});
        mesh.face_sizes.push_back(4);
    }
    return mesh;
}

Mesh plane(vec3 dimensions) {
    constexpr std::uint32_t points = 33;
    Mesh mesh;
    mesh.vertices.reserve(points * points);
    for (std::uint32_t y = 0; y < points; ++y) for (std::uint32_t x = 0; x < points; ++x) {
        const glm::vec2 uv{float(x) / (points - 1), float(y) / (points - 1)};
        const vec3 position{(uv.x - .5f) * dimensions.x, (uv.y - .5f) * dimensions.y, 0};
        mesh.vertices.push_back({position, {0, 0, 1}, uv});
        if (x + 1 == points || y + 1 == points) continue;
        const auto a = y * points + x;
        mesh.indices.insert(mesh.indices.end(), {a, a + 1, a + points + 1, a, a + points + 1, a + points});
        mesh.face_sizes.push_back(4);
    }
    return mesh;
}

Mesh sphere(vec3 dimensions) {
    constexpr std::uint32_t rings = 48, sides = 96;
    Mesh mesh;
    mesh.vertices.push_back({{0, 0, dimensions.z * 0.5f}, {0, 0, 1}});
    for (std::uint32_t ring = 1; ring < rings; ++ring) {
        const float phi = 0.5f * tau * static_cast<float>(ring) / rings;
        for (std::uint32_t side = 0; side < sides; ++side) {
            const float theta = tau * static_cast<float>(side) / sides;
            const vec3 direction{std::sin(phi) * std::cos(theta),
                                 std::sin(phi) * std::sin(theta), std::cos(phi)};
            mesh.vertices.push_back({direction * dimensions * 0.5f,
                                     glm::normalize(direction / dimensions),
                                     {static_cast<float>(side) / sides, static_cast<float>(ring) / rings}});
        }
    }
    const auto bottom = static_cast<std::uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({{0, 0, -dimensions.z * 0.5f}, {0, 0, -1}});
    for (std::uint32_t side = 0; side < sides; ++side) {
        const auto next = (side + 1) % sides;
        mesh.indices.insert(mesh.indices.end(), {0, 1 + side, 1 + next});
        for (std::uint32_t ring = 0; ring < rings - 2; ++ring) {
            const auto a = 1 + ring * sides + side, b = 1 + ring * sides + next;
            mesh.indices.insert(mesh.indices.end(), {a, a + sides, b, b, a + sides, b + sides});
        }
        mesh.indices.insert(mesh.indices.end(), {bottom, bottom - sides + next, bottom - sides + side});
    }
    return mesh;
}

vec3 knot_center(float t) {
    const float ring = 0.88f + 0.38f * std::cos(3 * t);
    return {ring * std::cos(2 * t), ring * std::sin(2 * t), 0.58f * std::sin(3 * t)};
}

Mesh knot(vec3 dimensions) {
    constexpr std::uint32_t segments = 240, sides = 56;
    Mesh mesh;
    mesh.vertices.reserve(segments * sides);
    mesh.indices.reserve(segments * sides * 6);
    vec3 low(std::numeric_limits<float>::infinity()), high = -low;
    for (std::uint32_t segment = 0; segment < segments; ++segment) {
        const float t = tau * static_cast<float>(segment) / segments;
        const vec3 center = knot_center(t);
        const vec3 tangent = glm::normalize(knot_center(t + 0.001f) - knot_center(t - 0.001f));
        const vec3 axis = glm::normalize(glm::cross(tangent, vec3{0, 0, 1}));
        const vec3 binormal = glm::cross(tangent, axis);
        for (std::uint32_t side = 0; side < sides; ++side) {
            const float a = tau * static_cast<float>(side) / sides;
            const vec3 normal = std::cos(a) * axis + std::sin(a) * binormal;
            const float ridges = 0.025f * std::cos(11 * a + 6 * t);
            const auto position = center + normal * (0.28f + ridges);
            low = glm::min(low, position);
            high = glm::max(high, position);
            mesh.vertices.push_back({position, vec3{},
                {static_cast<float>(segment) / segments, static_cast<float>(side) / sides}});
            const auto base = segment * sides, next = ((segment + 1) % segments) * sides;
            const auto right = (side + 1) % sides;
            mesh.indices.insert(mesh.indices.end(),
                                {base + side, base + right, next + side,
                                 base + right, next + right, next + side});
        }
    }
    const auto middle = (low + high) * 0.5f;
    const auto scale = dimensions / (high - low);
    for (auto& vertex : mesh.vertices) vertex.position = (vertex.position - middle) * scale;
    calculate_normals(mesh);
    return mesh;
}

} // namespace

Mesh round_primitive(Primitive primitive) {
    constexpr std::uint32_t sections = 64, tube = 24;
    const auto size = primitive.dimensions;
    const bool cone = primitive.type == "cone";
    Mesh mesh;
    if (primitive.type == "torus") {
        for (std::uint32_t row = 0; row <= tube; ++row) {
            const float v = static_cast<float>(row) / tube;
            const float phi = row == tube ? 0.f : v * tau;
            const float c = std::cos(phi), s = std::sin(phi);
            for (std::uint32_t column = 0; column <= sections; ++column) {
                const float u = static_cast<float>(column) / sections;
                const float theta = column == sections ? 0.f : u * tau;
                const float x = std::cos(theta), y = std::sin(theta);
                const float ring = .35f + .15f * c;
                mesh.vertices.push_back({vec3{ring * x, ring * y, .5f * s} * size,
                    glm::normalize(vec3{x * c, y * c, .3f * s} / size), {u, v}});
                if (row == tube || column == sections) continue;
                const auto a = row * (sections + 1) + column, b = a + sections + 1;
                mesh.indices.insert(mesh.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
            }
        }
        return mesh;
    }
    for (std::uint32_t i = 0; i <= sections; ++i) {
        const float u = static_cast<float>(i) / sections;
        const float theta = i == sections ? 0.f : u * tau;
        const float x = std::cos(theta), y = std::sin(theta);
        const auto normal = glm::normalize(vec3{x, y, cone ? .5f : 0.f} / size);
        const vec3 bottom{x * .5f, y * .5f, -.5f};
        const vec3 top{cone ? 0.f : bottom.x, cone ? 0.f : bottom.y, .5f};
        mesh.vertices.push_back({bottom * size, normal, {u, .35f}});
        mesh.vertices.push_back({top * size, normal, {u, 1}});
        if (i == sections) continue;
        const auto a = i * 2;
        mesh.indices.insert(mesh.indices.end(), {a, a + 2, a + 1});
        if (!cone) mesh.indices.insert(mesh.indices.end(), {a + 1, a + 2, a + 3});
    }
    for (int cap = 0; cap < (cone ? 1 : 2); ++cap) {
        const float sign = cap == 0 ? -1.f : 1.f;
        const glm::vec2 center{cap == 0 ? .25f : .75f, .17f};
        const auto origin = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({{0, 0, size.z * sign * .5f}, {0, 0, sign}, center});
        for (std::uint32_t i = 0; i < sections; ++i) {
            const float theta = tau * static_cast<float>(i) / sections;
            const glm::vec2 rim{std::cos(theta), std::sin(theta)};
            mesh.vertices.push_back({vec3{rim.x, rim.y, sign} * size * .5f, {0, 0, sign}, center + rim * .15f});
            const auto a = origin + 1 + i, b = origin + 1 + (i + 1) % sections;
            mesh.indices.insert(mesh.indices.end(), {origin, cap == 0 ? b : a, cap == 0 ? a : b});
        }
    }
    return mesh;
}

Mesh make_primitive(Primitive primitive) {
    if (primitive.type == "box") return box(primitive.dimensions);
    if (primitive.type == "sphere") return sphere(primitive.dimensions);
    if (primitive.type == "knot") return knot(primitive.dimensions);
    if (primitive.type == "plane") return plane(primitive.dimensions);
    if (primitive.type == "cylinder" || primitive.type == "cone" || primitive.type == "torus")
        return round_primitive(primitive);
    throw std::invalid_argument("Unknown primitive");
}

Mesh make_frame(vec3 dimensions, float thickness, float chamfer) {
    // The four strips wrap from the front lip through the opening and around the back.
    const auto ring = [&](float inset, float y) {
        const float x = dimensions.x * .5f - inset, z = dimensions.z * .5f - inset;
        const float c = chamfer;
        if (c == 0) return std::vector<vec3>{{-x,y,-z}, {x,y,-z}, {x,y,z}, {-x,y,z}};
        return std::vector<vec3>{{-x+c,y,-z}, {x-c,y,-z}, {x,y,-z+c}, {x,y,z-c},
                                  {x-c,y,z}, {-x+c,y,z}, {-x,y,z-c}, {-x,y,-z+c}};
    };
    const float depth = dimensions.y * .5f;
    const std::array rings{ring(0, -depth), ring(thickness, -depth), ring(thickness, depth), ring(0, depth)};
    const auto count = rings.front().size();
    Mesh mesh;
    for (std::size_t row = 0; row < rings.size(); ++row) {
        const auto& a = rings[row];
        const auto& b = rings[(row + 1) % rings.size()];
        const float v = float(row) / 4.f;
        for (std::size_t i = 0; i < count; ++i) {
            const auto next = (i + 1) % count;
            const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
            const float u = float(i) / float(count), end = float(i + 1) / float(count);
            mesh.vertices.push_back({a[i], {}, {u, v}});
            mesh.vertices.push_back({a[next], {}, {end, v}});
            mesh.vertices.push_back({b[next], {}, {end, v + .25f}});
            mesh.vertices.push_back({b[i], {}, {u, v + .25f}});
            append_face(mesh, {{first, first + 1, first + 2, first + 3}, 4});
        }
    }
    calculate_normals(mesh);
    return mesh;
}

Mesh make_cable(float length, float sag, float radius, unsigned segments, unsigned sides) {
    Mesh mesh;
    const auto stride = sides + 1;
    for (unsigned j = 0; j <= segments; ++j) {
        const float t = float(j) / float(segments);
        const vec3 center{length * (t - .5f), 0, -4.f * sag * t * (1.f - t)};
        const auto tangent = glm::normalize(vec3(length, 0, 4.f * sag * (2.f * t - 1.f)));
        const vec3 axis{0, 1, 0};
        const auto up = glm::cross(tangent, axis);
        for (unsigned i = 0; i <= sides; ++i) {
            const float u = float(i) / float(sides);
            const float angle = i == sides ? 0.f : tau * u;
            const auto normal = axis * std::cos(angle) + up * std::sin(angle);
            mesh.vertices.push_back({center + radius * normal, normal, {u, .25f + .75f * t}});
            if (i == sides || j == segments) continue;
            const auto a = j * stride + i;
            append_face(mesh, {{a, a + 1, a + 1 + stride, a + stride}, 4});
        }
    }
    for (unsigned cap = 0; cap < 2; ++cap) {
        const auto start = cap ? segments * stride : 0u;
        const auto first = static_cast<unsigned>(mesh.vertices.size());
        const glm::vec2 uv{cap ? .75f : .25f, .125f};
        mesh.vertices.push_back({{cap ? length * .5f : -length * .5f, 0, 0}, {}, uv});
        for (unsigned i = 0; i < sides; ++i) {
            const float angle = tau * float(i) / float(sides);
            const auto tex = uv + .12f * glm::vec2(std::cos(angle), std::sin(angle));
            mesh.vertices.push_back({mesh.vertices[start + i].position, {}, tex});
            const auto a = first + 1 + i, b = first + 1 + (i + 1) % sides;
            append_face(mesh, {{first, cap ? a : b, cap ? b : a, 0}, 3});
        }
    }
    calculate_normals(mesh);
    return mesh;
}

void calculate_normals(Mesh& mesh) {
    mesh.custom_normals = false;
    for (auto& vertex : mesh.vertices) vertex.normal = vec3{};
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        auto& a = mesh.vertices[mesh.indices[i]];
        auto& b = mesh.vertices[mesh.indices[i + 1]];
        auto& c = mesh.vertices[mesh.indices[i + 2]];
        const vec3 normal = glm::cross(b.position - a.position, c.position - a.position);
        a.normal += normal;
        b.normal += normal;
        c.normal += normal;
    }
    for (auto& vertex : mesh.vertices) {
        const float squared = glm::dot(vertex.normal, vertex.normal);
        vertex.normal = squared > 0 ? vertex.normal / std::sqrt(squared) : vec3{0, 0, 1};
    }
}

std::vector<MeshFace> mesh_faces(const Mesh& mesh) {
    std::vector<MeshFace> faces;
    faces.reserve(mesh.face_sizes.empty() ? mesh.indices.size() / 3 : mesh.face_sizes.size());
    std::size_t first = 0;
    while (first < mesh.indices.size()) {
        const auto size = mesh.face_sizes.empty() ? std::uint8_t{3} : mesh.face_sizes[faces.size()];
        const auto* corners = mesh.indices.data() + first;
        faces.push_back({{corners[0], corners[1], corners[2], size == 4 ? corners[5] : 0}, size, mesh.slot(faces.size())});
        first += size == 4 ? 6 : 3;
    }
    return faces;
}

void append_face(Mesh& mesh, const MeshFace& face) {
    if (mesh.face_sizes.empty() && !mesh.indices.empty()) mesh.face_sizes.resize(mesh.indices.size() / 3, 3);
    const auto& v = face.vertices;
    mesh.indices.insert(mesh.indices.end(), {v[0], v[1], v[2]});
    if (face.size == 4) mesh.indices.insert(mesh.indices.end(), {v[0], v[2], v[3]});
    if (face.material && mesh.face_materials.empty()) mesh.face_materials.resize(mesh.face_sizes.size());
    if (face.material || !mesh.face_materials.empty()) mesh.face_materials.push_back(face.material);
    mesh.face_sizes.push_back(face.size);
}

std::vector<std::array<std::uint32_t, 2>> quad_edge_selection(const Mesh& mesh,
    std::span<const std::array<std::uint32_t, 2>> seeds, bool ring) {
    using Edge = std::array<std::uint32_t, 2>;
    const auto key = [](Edge edge) {
        std::ranges::sort(edge);
        return (static_cast<std::uint64_t>(edge[0]) << 32) | edge[1];
    };
    const auto split = [](std::uint64_t edge) {
        return Edge{static_cast<std::uint32_t>(edge >> 32), static_cast<std::uint32_t>(edge)};
    };
    if (mesh.face_sizes.empty()) return {};
    const auto faces = mesh_faces(mesh);
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> linked;
    std::vector<std::vector<std::uint64_t>> incident(ring ? 0 : mesh.vertices.size());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto& face = faces[i];
        for (unsigned n = 0; n < face.size; ++n) {
            const auto a = face.vertices[n], b = face.vertices[(n + 1) % face.size];
            const auto edge = key({a, b});
            auto& list = linked[edge];
            if (!ring && list.empty()) {
                incident[a].push_back(edge);
                incident[b].push_back(edge);
            }
            list.push_back(i);
        }
    }
    std::unordered_map<std::uint64_t, bool> visited;
    std::vector<std::uint64_t> pending;
    const auto add = [&](std::uint64_t edge) {
        if (linked.contains(edge) && visited.emplace(edge, true).second) pending.push_back(edge);
    };
    for (const auto& edge : seeds) add(key(edge));
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const auto edge = pending[i];
        const auto& near = linked.at(edge);
        if (near.size() > 2) continue;
        if (ring) {
            for (const auto index : near) {
                const auto& face = faces[index];
                if (face.size != 4) continue;
                for (unsigned n = 0; n < 4; ++n) {
                    if (key({face.vertices[n], face.vertices[(n + 1) % 4]}) == edge)
                        add(key({face.vertices[(n + 2) % 4], face.vertices[(n + 3) % 4]}));
                }
            }
        } else {
            if (std::ranges::any_of(near, [&](auto index) { return faces[index].size != 4; })) continue;
            for (const auto vertex : split(edge)) {
                if (incident[vertex].size() != 4) continue;
                std::optional<std::uint64_t> opposite;
                for (const auto candidate : incident[vertex]) {
                    if (candidate == edge) continue;
                    const auto& adjacent = linked.at(candidate);
                    if (adjacent.empty() || adjacent.size() > 2 ||
                        std::ranges::any_of(adjacent, [&](auto index) {
                            return faces[index].size != 4 || std::ranges::find(near, index) != near.end();
                        })) continue;
                    if (opposite) { opposite.reset(); break; }
                    opposite = candidate;
                }
                if (opposite) add(*opposite);
            }
        }
    }
    std::ranges::sort(pending);
    std::vector<Edge> result;
    result.reserve(pending.size());
    for (const auto edge : pending) result.push_back(split(edge));
    return result;
}

bool sculpt_inflate(Mesh& mesh, vec3 center, float radius, float amount) {
    bool changed = false;
    const float radius2 = radius * radius;
    for (auto& vertex : mesh.vertices) {
        const vec3 offset = vertex.position - center;
        const float distance2 = glm::dot(offset, offset);
        if (distance2 >= radius2 || amount == 0) continue;
        const float weight = 1.0f - distance2 / radius2;
        vertex.position += vertex.normal * (amount * weight * weight);
        changed = true;
    }
    if (changed) calculate_normals(mesh);
    return changed;
}

bool sculpt_stroke(Mesh& mesh, std::span<const BrushDab> dabs, std::string_view brush,
                   float radius, float strength, unsigned symmetry) {
    if (radius <= 0 || strength == 0 || dabs.empty()) return false;
    const bool smooth = brush == "smooth" || brush == "polish";
    const bool plane_brush = brush == "clay" || brush == "clay_buildup" || brush == "flatten" ||
        brush == "scrape" || brush == "pinch" || brush == "crease" || brush == "polish" || brush == "draw_sharp";
    const auto neighbors = smooth ? vertex_neighbors(mesh) : decltype(vertex_neighbors(mesh)){};
    std::vector<std::pair<std::uint32_t, vec3>> smoothed;
    std::vector<std::uint32_t> candidates;
    std::optional<BrushGrid> grid;
    if (mesh.vertices.size() >= 4096 && (dabs.size() >= 4 || (symmetry && dabs.size() >= 2))) {
        grid.emplace(mesh, radius);
    } else {
        candidates.reserve(mesh.vertices.size());
        for (std::uint32_t i = 0; i < mesh.vertices.size(); ++i) candidates.push_back(i);
    }
    const float radius2 = radius * radius;
    bool changed = false;
    for (const auto& dab : dabs) {
        if (dab.pressure <= 0) continue;
        for (unsigned mask = 0; mask <= symmetry; ++mask) {
            if ((mask & symmetry) != mask) continue;
            vec3 center = dab.center;
            vec3 motion = dab.motion;
            bool duplicate = false;
            for (int axis = 0; axis < 3; ++axis) {
                if (mask & (1u << axis)) {
                    duplicate |= std::abs(center[axis]) < 0.000001f;
                    center[axis] = -center[axis];
                    motion[axis] = -motion[axis];
                }
            }
            if (duplicate) continue;
            if (grid) grid->candidates(center, candidates);
            vec3 local_normal{0, 0, 1};
            if (plane_brush) {
                float nearest = radius2;
                auto nearest_index = std::numeric_limits<std::uint32_t>::max();
                for (const auto i : candidates) {
                    const auto& vertex = mesh.vertices[i];
                    const auto delta = vertex.position - center;
                    const float distance = glm::dot(delta, delta);
                    if (distance < nearest || (distance == nearest && distance < radius2 && i < nearest_index)) {
                        local_normal = vertex.normal;
                        nearest = distance;
                        nearest_index = i;
                    }
                }
            }
            for (const auto i : candidates) {
                auto& vertex = mesh.vertices[i];
                const auto delta = vertex.position - center;
                const float distance = glm::dot(delta, delta);
                if (distance >= radius2) continue;
                float weight = 1 - distance / radius2;
                weight = brush == "clay_buildup" ? std::min(1.f, weight * 3.f) :
                    brush == "draw_sharp" ? weight * weight * weight * weight : weight * weight;
                weight *= strength * dab.pressure;
                if (brush != "mask") weight *= 1 - vertex.mask;
                if (weight == 0) continue;
                if (brush == "mask") {
                    const auto updated = std::clamp(vertex.mask + weight, 0.0f, 1.0f);
                    changed |= updated != vertex.mask;
                    vertex.mask = updated;
                    continue;
                }
                const auto original = vertex.position;
                if (brush == "grab")
                    vertex.position += motion * std::clamp(weight * 12.f, -1.f, 1.f);
                else if (brush == "scrape") {
                    const auto height = glm::dot(delta, local_normal);
                    if (height * weight > 0)
                        vertex.position -= local_normal * height * std::clamp(std::abs(weight) * 4.f, 0.f, 1.f);
                } else if (brush == "flatten")
                    vertex.position -= local_normal * glm::dot(delta, local_normal) * std::clamp(weight, -1.0f, 1.0f);
                else if (smooth) {
                    if (neighbors[i].empty()) continue;
                    vec3 sum{};
                    for (const auto index : neighbors[i]) sum += mesh.vertices[index].position;
                    auto target = sum / static_cast<float>(neighbors[i].size());
                    if (brush == "polish") {
                        const auto offset = target - original;
                        target = original + local_normal * glm::dot(local_normal, offset);
                    }
                    const auto next = glm::mix(vertex.position, target, std::clamp(std::abs(weight), 0.0f, 1.0f));
                    if (next != original) smoothed.emplace_back(i, next);
                    continue;
                } else if (brush == "pinch" || brush == "crease") {
                    const auto tangent = delta - local_normal * glm::dot(delta, local_normal);
                    vertex.position -= tangent * std::clamp(weight, -1.0f, 1.0f);
                    if (brush == "crease") vertex.position -= local_normal * (radius * weight * 0.4f);
                } else {
                    const float amount = brush == "clay_buildup" ? weight * .45f : weight;
                    vertex.position += (plane_brush ? local_normal : vertex.normal) * amount;
                }
                if (vertex.position == original) continue;
                changed = true;
                if (grid) grid->move(i, vertex.position);
            }
            for (const auto& [index, position] : smoothed) {
                changed = true;
                mesh.vertices[index].position = position;
                if (grid) grid->move(index, position);
            }
            smoothed.clear();
        }
    }
    if (changed && brush != "mask") calculate_normals(mesh);
    return changed;
}

void sculpt_mask_filter(Mesh& mesh, std::string_view method) {
    if (method == "smooth") {
        const auto neighbors = vertex_neighbors(mesh);
        std::vector<float> values;
        values.reserve(mesh.vertices.size());
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            float sum = mesh.vertices[i].mask;
            for (const auto neighbor : neighbors[i]) sum += mesh.vertices[neighbor].mask;
            values.push_back(sum / static_cast<float>(neighbors[i].size() + 1));
        }
        for (std::size_t i = 0; i < values.size(); ++i) mesh.vertices[i].mask = values[i];
        return;
    }
    for (auto& vertex : mesh.vertices) {
        if (method == "invert") vertex.mask = 1.f - vertex.mask;
        else if (method == "fill") vertex.mask = 1.f;
        else vertex.mask = std::clamp((vertex.mask - .5f) * 2.f + .5f, 0.f, 1.f);
    }
}

Mesh extract_sculpt_mask(const Mesh& mesh, float threshold, float thickness) {
    Mesh out;
    constexpr auto unassigned = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> indices(mesh.vertices.size(), unassigned);
    std::unordered_map<std::uint64_t, std::uint32_t> crossings;
    const auto key = [](std::uint32_t a, std::uint32_t b) {
        return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
    };
    const auto append = [&](Vertex vertex) {
        if (out.vertices.size() >= mesh_vertex_limit) throw std::length_error("Mask extraction exceeds the vertex limit");
        const auto index = static_cast<std::uint32_t>(out.vertices.size());
        vertex.mask = 0;
        out.vertices.push_back(vertex);
        return index;
    };
    const auto retained = [&](std::uint32_t index) {
        if (indices[index] == unassigned) indices[index] = append(mesh.vertices[index]);
        return indices[index];
    };
    const auto crossing = [&](std::uint32_t a, std::uint32_t b) {
        const auto& from = mesh.vertices[a];
        const auto& to = mesh.vertices[b];
        if (from.mask == threshold) return retained(a);
        if (to.mask == threshold) return retained(b);
        const auto [entry, added] = crossings.emplace(key(a, b), 0);
        if (added) {
            const float t = (threshold - from.mask) / (to.mask - from.mask);
            const auto normal = glm::mix(from.normal, to.normal, t);
            entry->second = append({glm::mix(from.position, to.position, t),
                glm::dot(normal, normal) > 1e-12f ? glm::normalize(normal) : from.normal, glm::mix(from.uv, to.uv, t)});
        }
        return entry->second;
    };
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        if (a == b || a == c || b == c) return;
        if (out.indices.size() >= mesh_index_limit) throw std::length_error("Mask extraction exceeds the triangle limit");
        out.indices.insert(out.indices.end(), {a, b, c});
    };
    for (std::size_t offset = 0; offset < mesh.indices.size(); offset += 3) {
        std::array<std::uint32_t, 6> polygon{};
        int count = 0;
        for (int edge = 0; edge < 3; ++edge) {
            const auto a = mesh.indices[offset + edge], b = mesh.indices[offset + (edge + 1) % 3];
            const bool inside_a = mesh.vertices[a].mask >= threshold;
            const bool inside_b = mesh.vertices[b].mask >= threshold;
            if (inside_a) polygon[count++] = retained(a);
            if (inside_a != inside_b) polygon[count++] = crossing(a, b);
        }
        for (int i = 2; i < count; ++i) triangle(polygon[0], polygon[i - 1], polygon[i]);
    }
    if (thickness > 0 && !out.indices.empty()) {
        const auto top = static_cast<std::uint32_t>(out.vertices.size());
        const auto faces = out.indices.size();
        if (top > 250000) throw std::length_error("Mask extraction exceeds the vertex limit");
        for (std::uint32_t i = 0; i < top; ++i) {
            auto inner = out.vertices[i];
            inner.position -= inner.normal * thickness;
            append(inner);
        }
        struct Boundary { std::uint32_t a, b; int count; };
        std::unordered_map<std::uint64_t, Boundary> boundaries;
        for (std::size_t i = 0; i < faces; i += 3) {
            const auto a = out.indices[i], b = out.indices[i + 1], c = out.indices[i + 2];
            triangle(c + top, b + top, a + top);
            for (const auto& [from, to] : std::array{std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
                auto [edge, added] = boundaries.try_emplace(key(from, to), Boundary{from, to, 0});
                ++edge->second.count;
            }
        }
        for (const auto& [id, edge] : boundaries) if (edge.count == 1) {
            triangle(edge.b, edge.a, edge.a + top);
            triangle(edge.b, edge.a + top, edge.b + top);
        }
    }
    calculate_normals(out);
    return out;
}

Mesh subdivide(const Mesh& mesh) {
    if (!fits_generation(mesh.vertices.size() + mesh.indices.size(), mesh.indices.size() * 4))
        throw std::length_error("Subdivision exceeds the procedural memory budget");
    Mesh out{mesh.vertices, {}, {}};
    out.indices.reserve(mesh.indices.size() * 4);
    if (!mesh.face_materials.empty()) {
        out.face_materials.reserve(mesh.indices.size() / 3 * 4);
        for (std::size_t i = 0; i < mesh.face_count(); ++i)
            out.face_materials.insert(out.face_materials.end(), mesh.face_width(i) / 3 * 4, mesh.slot(i));
    }
    std::unordered_map<std::uint64_t, std::uint32_t> midpoints;
    const auto midpoint = [&](std::uint32_t a, std::uint32_t b) {
        const auto key = (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
        const auto id = static_cast<std::uint32_t>(out.vertices.size());
        const auto [entry, inserted] = midpoints.emplace(key, id);
        if (inserted) {
            if (id >= mesh_vertex_limit) throw std::length_error("Subdivision exceeds the vertex limit");
            const auto& first = mesh.vertices[a];
            const auto& second = mesh.vertices[b];
            out.vertices.push_back({(first.position + second.position) * 0.5f, {},
                                    (first.uv + second.uv) * 0.5f, (first.mask + second.mask) * 0.5f});
        }
        return entry->second;
    };
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        const auto ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
        out.indices.insert(out.indices.end(), {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca});
    }
    calculate_normals(out);
    return out;
}

void transfer_subdivision_edit(const Mesh& before, const Mesh& edited, Mesh& finer, bool positions_changed) {
    const auto base_count = before.vertices.size();
    if (base_count > finer.vertices.size() || edited.vertices.size() != base_count ||
        finer.indices.size() != before.indices.size() * 4)
        throw std::invalid_argument("Sculpt levels have incompatible subdivision topology");

    struct Delta {
        vec3 position;
        float mask;
    };
    std::vector<Delta> deltas;
    deltas.reserve(base_count);
    for (std::size_t i = 0; i < base_count; ++i)
        deltas.push_back({edited.vertices[i].position - before.vertices[i].position,
                          edited.vertices[i].mask - before.vertices[i].mask});
    const auto apply = [&](std::size_t i, vec3 position, float mask) {
        auto& vertex = finer.vertices[i];
        if (positions_changed) vertex.position += position;
        vertex.mask = std::clamp(vertex.mask + mask, 0.0f, 1.0f);
    };
    for (std::size_t i = 0; i < base_count; ++i) apply(i, deltas[i].position, deltas[i].mask);
    std::vector<bool> applied(finer.vertices.size() - base_count);
    const auto midpoint = [&](std::uint32_t index, std::uint32_t a, std::uint32_t b) {
        if (index < base_count || index >= finer.vertices.size())
            throw std::invalid_argument("Invalid sculpt subdivision vertex");
        if (applied[index - base_count]) return;
        applied[index - base_count] = true;
        apply(index, (deltas[a].position + deltas[b].position) * 0.5f,
                     (deltas[a].mask + deltas[b].mask) * 0.5f);
    };
    for (std::size_t i = 0, j = 0; i < before.indices.size(); i += 3, j += 12) {
        const auto a = before.indices[i], b = before.indices[i + 1], c = before.indices[i + 2];
        if (finer.indices[j] != a || finer.indices[j + 4] != b || finer.indices[j + 8] != c)
            throw std::invalid_argument("Sculpt levels have incompatible subdivision faces");
        midpoint(finer.indices[j + 1], a, b);
        midpoint(finer.indices[j + 5], b, c);
        midpoint(finer.indices[j + 2], c, a);
    }
    if (positions_changed) calculate_normals(finer);
}

std::optional<float> intersect(const Mesh& mesh, vec3 origin, vec3 direction, std::uint32_t* triangle) {
    float closest = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const vec3 a = mesh.vertices[mesh.indices[i]].position;
        const vec3 u = mesh.vertices[mesh.indices[i + 1]].position - a;
        const vec3 v = mesh.vertices[mesh.indices[i + 2]].position - a;
        const vec3 p = glm::cross(direction, v);
        const float det = glm::dot(u, p);
        if (std::abs(det) < 1e-8f) continue;
        const vec3 s = origin - a;
        const float x = glm::dot(s, p) / det;
        if (x < 0 || x > 1) continue;
        const vec3 q = glm::cross(s, u);
        const float y = glm::dot(direction, q) / det;
        if (y < 0 || x + y > 1) continue;
        const float t = glm::dot(v, q) / det;
        if (t > 0 && t < closest) {
            closest = t;
            if (triangle) *triangle = static_cast<std::uint32_t>(i / 3);
        }
    }
    if (std::isfinite(closest)) return closest;
    return std::nullopt;
}

} // namespace meshshade
