// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/modifiers.hpp"
#include "meshshade/surface.hpp"
#include "graph_operators.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

namespace meshshade {
namespace {
using cymcp::Error;
using cymcp::Json;
using glm::vec3;
using Index = std::uint32_t;


const auto axis_schema = Json{{"enum", {"x", "y", "z"}}};
const auto boolean = Json{{"type", "boolean"}};
const auto number = [](float low, float high) { return Json{{"type", "number"}, {"minimum", low}, {"maximum", high}}; };
const auto integer = [](int low, int high) { return Json{{"type", "integer"}, {"minimum", low}, {"maximum", high}}; };
const auto xyz = Json{{"type", "array"}, {"items", number(-10000.f, 10000.f)}, {"minItems", 3}, {"maxItems", 3}};
const auto kind = [](std::string_view code, std::string_view label, Json defaults, Json properties) {
    return ModifierKind{code, label, std::move(defaults),
                        {{"type", "object"}, {"properties", std::move(properties)}, {"additionalProperties", false}}};
};
const std::array kinds{
    kind("array", "Linear array", {{"count", 3}, {"step", {1.3f, 0.f, 0.f}}},
         {{"count", integer(1, 128)}, {"step", xyz}}),
    kind("radial_array", "Radial array", {{"count", 8}, {"radius", 2.f}, {"sweep_degrees", 360.f}, {"rotate_copies", true}},
         {{"count", integer(1, 128)}, {"radius", number(0, 10000)}, {"sweep_degrees", number(-360, 360)}, {"rotate_copies", boolean}}),
    kind("mirror", "Mirror", {{"axis", "x"}, {"offset", 0.f}, {"side", "positive"}, {"merge", true}},
         {{"axis", axis_schema}, {"offset", number(-10000, 10000)}, {"side", {{"enum", {"positive", "negative", "duplicate"}}}},
          {"merge", boolean}}),
    kind("subdivision", "Catmull-Clark", {{"levels", 1}}, {{"levels", integer(1, 4)}}),
    kind("solidify", "Shell", {{"thickness", .08f}, {"rim", true}},
         {{"thickness", number(-100, 100)}, {"rim", boolean}}),
    kind("weld", "Weld by distance", {{"distance", .001f}, {"preserve_uv", true}},
         {{"distance", number(.000001f, 1)}, {"preserve_uv", boolean}}),
    kind("smooth", "Smooth", {{"iterations", 3}, {"strength", .45f}, {"keep_boundary", true}},
         {{"iterations", integer(1, 24)}, {"strength", number(0, 1)}, {"keep_boundary", boolean}}),
    kind("twist", "Twist", {{"axis", "z"}, {"degrees_per_metre", 35.f}},
         {{"axis", axis_schema}, {"degrees_per_metre", number(-3600, 3600)}}),
    kind("taper", "Taper", {{"axis", "z"}, {"factor", -.35f}},
         {{"axis", axis_schema}, {"factor", number(-.99f, 10)}}),
    kind("displace", "Noise displacement", {{"amplitude", .12f}, {"frequency", 2.f}, {"seed", 1}, {"octaves", 2}},
         {{"amplitude", number(-100, 100)}, {"frequency", number(.00001f, 1000)}, {"seed", integer(0, 2147483647)}, {"octaves", integer(1, 6)}}),
    kind("bevel", "Bevel", {{"radius",.02f},{"segments",4},{"angle",30.f},{"clamp",true},{"smooth",true}},
         {{"radius",number(.000001f,10000)},{"segments",integer(1,32)},{"angle",number(0,180)},
          {"clamp",boolean},{"smooth",boolean}}),
    kind("triangulate", "Triangulate", Json::object(), Json::object()),
};

std::uint64_t edge_key(Index a, Index b) {
    return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
}

struct Edge {
    Index a, b;
    vec3 centers{};
    unsigned count{};
};

using Edges = std::unordered_map<std::uint64_t, Edge>;

Vertex average(const Mesh& mesh, const MeshFace& face) {
    Vertex value{};
    for (unsigned i = 0; i < face.size; ++i) {
        const auto& point = mesh.vertices[face.vertices[i]];
        value.position += point.position;
        value.uv += point.uv;
        value.mask += point.mask;
    }
    const auto divisor = static_cast<float>(face.size);
    value.position /= divisor;
    value.uv /= divisor;
    value.mask /= divisor;
    return value;
}

Edges mesh_edges(const Mesh& mesh, const std::vector<MeshFace>& faces) {
    Edges result;
    result.reserve(mesh.indices.size() / 2);
    for (const auto& face : faces) {
        const auto center = average(mesh, face).position;
        for (unsigned i = 0; i < face.size; ++i) {
            const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size];
            auto& edge = result.try_emplace(edge_key(a, b), Edge{a, b}).first->second;
            edge.centers += center;
            ++edge.count;
        }
    }
    return result;
}

Mesh catmull_clark(const Mesh& mesh) {
    const auto faces = mesh_faces(mesh);
    std::size_t corners = 0;
    for (const auto& face : faces) corners += face.size;
    if (!fits_generation(mesh.vertices.size() + faces.size(), corners * 6)) throw Error("ModifierLimit", "Subdivision exceeds the triangle limit");
    const auto edges = mesh_edges(mesh, faces);
    if (!fits_generation(mesh.vertices.size() + faces.size() + edges.size(), corners * 6))
        throw Error("ModifierLimit", "Subdivision exceeds the vertex limit");
    // A UV seam splits indices without making a geometric boundary.
    std::map<std::array<float, 3>, Index> coincident;
    std::vector<Index> alias;
    alias.reserve(mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto p = mesh.vertices[i].position;
        alias.push_back(coincident.try_emplace({p.x, p.y, p.z}, static_cast<Index>(i)).first->second);
    }
    Edges surface_edges;
    for (const auto& face : faces) {
        const auto center = average(mesh, face).position;
        for (unsigned i = 0; i < face.size; ++i) {
            const auto a = alias[face.vertices[i]], b = alias[face.vertices[(i + 1) % face.size]];
            auto& edge = surface_edges.try_emplace(edge_key(a, b), Edge{a, b}).first->second;
            edge.centers += center;
            ++edge.count;
        }
    }
    struct Sums { vec3 faces{}, rings{}, border{}; unsigned face_count{}, edge_count{}, border_count{}; };
    std::vector<Sums> sums(mesh.vertices.size());
    Mesh output;
    output.vertices = mesh.vertices;
    output.colors = mesh.colors;
    output.uv1 = mesh.uv1;
    output.uv_present = mesh.uv_present;
    output.vertices.reserve(mesh.vertices.size() + edges.size() + faces.size());
    output.indices.reserve(corners * 6);
    output.face_sizes.reserve(corners);
    std::unordered_map<std::uint64_t, Index> split;
    split.reserve(edges.size());
    for (const auto& face : faces) {
        const auto center = average(mesh, face);
        output.vertices.push_back(center);
        const auto mean = [&face](const auto& source, auto& dest) {
            if (source.empty()) return;
            auto value = source[face.vertices[0]];
            for (unsigned i = 1; i < face.size; ++i) value += source[face.vertices[i]];
            dest.push_back(value / float(face.size));
        };
        mean(mesh.colors, output.colors);
        mean(mesh.uv1, output.uv1);
        for (unsigned i = 0; i < face.size; ++i) {
            auto& sum = sums[alias[face.vertices[i]]];
            sum.faces += center.position;
            ++sum.face_count;
        }
    }
    // Assign edge-point indices in face order, independent of hash table iteration order.
    for (const auto& face : faces) for (unsigned i = 0; i < face.size; ++i) {
        const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size];
        const auto key = edge_key(a, b);
        if (split.contains(key)) continue;
        const auto& edge = surface_edges.at(edge_key(alias[a], alias[b]));
        const auto& va = mesh.vertices[a];
        const auto& vb = mesh.vertices[b];
        const auto midpoint = (va.position + vb.position) * .5f;
        split.emplace(key, static_cast<Index>(output.vertices.size()));
        output.mix_channels(mesh, a, b, .5f);
        output.vertices.push_back({edge.count == 2 ? (midpoint * 2.f + edge.centers) * .25f : midpoint,
                                  {}, (va.uv + vb.uv) * .5f, (va.mask + vb.mask) * .5f});
    }
    for (const auto& [key, edge] : surface_edges) {
        const auto pa = mesh.vertices[edge.a].position, pb = mesh.vertices[edge.b].position;
        const auto midpoint = (pa + pb) * .5f;
        for (int side = 0; side < 2; ++side) {
            auto& sum = sums[side == 0 ? edge.a : edge.b];
            sum.rings += midpoint;
            ++sum.edge_count;
            if (edge.count != 2) {
                sum.border += side == 0 ? pb : pa;
                ++sum.border_count;
            }
        }
    }
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto& sum = sums[alias[i]];
        auto& position = output.vertices[i].position;
        if (sum.border_count == 2) position = (position * 6.f + sum.border) * .125f;
        else if (sum.border_count == 0 && sum.face_count && sum.edge_count) {
            const auto count = static_cast<float>(sum.edge_count);
            position = (sum.faces / static_cast<float>(sum.face_count) + 2.f * sum.rings / count +
                        (count - 3.f) * position) / count;
        }
    }
    for (std::size_t k = 0; k < faces.size(); ++k) {
        const auto& face = faces[k];
        for (unsigned i = 0; i < face.size; ++i) {
            const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size],
                prev = face.vertices[(i + face.size - 1) % face.size];
            append_face(output, {{a, split.at(edge_key(a, b)), static_cast<Index>(mesh.vertices.size() + k),
                                 split.at(edge_key(prev, a))}, 4, face.material});
        }
    }
    calculate_normals(output);
    std::map<std::array<float, 3>, vec3> averaged;
    for (const auto& vertex : output.vertices) {
        const auto p = vertex.position;
        averaged.try_emplace({p.x, p.y, p.z}, vec3(0)).first->second += vertex.normal;
    }
    for (auto& vertex : output.vertices) {
        const auto p = vertex.position;
        const auto normal = averaged.at({p.x, p.y, p.z});
        if (glm::dot(normal, normal) > 1e-10f) vertex.normal = glm::normalize(normal);
    }
    return output;
}

using Cell = std::array<std::int64_t, 3>;
struct CellHash {
    std::size_t operator()(const Cell& cell) const {
        std::size_t value = 0;
        for (auto coordinate : cell)
            value ^= std::hash<std::int64_t>{}(coordinate) + 0x9e3779b9u + (value << 6) + (value >> 2);
        return value;
    }
};

Cell cell_at(vec3 position, float size) {
    return {static_cast<std::int64_t>(std::floor(static_cast<double>(position.x) / size)),
            static_cast<std::int64_t>(std::floor(static_cast<double>(position.y) / size)),
            static_cast<std::int64_t>(std::floor(static_cast<double>(position.z) / size))};
}

Mesh weld(const Mesh& mesh, float distance, bool preserve_uv) {
    Mesh output;
    output.vertices.reserve(mesh.vertices.size());
    output.indices.reserve(mesh.indices.size());
    std::unordered_map<Cell, std::vector<Index>, CellHash> cells;
    std::vector<Index> remap;
    remap.reserve(mesh.vertices.size());
    for (auto vertex : mesh.vertices) {
        const auto center = cell_at(vertex.position, distance);
        Index match = std::numeric_limits<Index>::max();
        float nearest = distance * distance;
        for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) for (int z = -1; z <= 1; ++z) {
            const auto found = cells.find({center[0] + x, center[1] + y, center[2] + z});
            if (found == cells.end()) continue;
            for (const auto index : found->second) {
                const auto& current = output.vertices[index];
                const auto n = vertex.position - current.position;
                const auto squared = glm::dot(n, n);
                if (squared > nearest || (squared == nearest && index >= match)) continue;
                if (preserve_uv && glm::length(vertex.uv - current.uv) > 1e-6f) continue;
                if (preserve_uv && !mesh.uv1.empty() && mesh.uv1[remap.size()] != output.uv1[index]) continue;
                if (!mesh.colors.empty() && mesh.colors[remap.size()] != output.colors[index]) continue;
                if (mesh.custom_normals && glm::length(vertex.normal - current.normal) > 1e-5f) continue;
                nearest = squared;
                match = index;
            }
        }
        if (match == std::numeric_limits<Index>::max()) {
            match = static_cast<Index>(output.vertices.size());
            cells[center].push_back(match);
            output.copy_channels(mesh, remap.size());
            output.vertices.push_back(vertex);
        } else output.vertices[match].mask = std::max(vertex.mask, output.vertices[match].mask);
        remap.push_back(match);
    }
    std::set<std::array<Index, 4>> used;
    for (auto face : mesh_faces(mesh)) {
        MeshFace dedup{{}, 0, face.material};
        for (unsigned i = 0; i < face.size; ++i) {
            const auto index = remap[face.vertices[i]];
            if (std::find(dedup.vertices.begin(), dedup.vertices.begin() + dedup.size, index) ==
                dedup.vertices.begin() + dedup.size) dedup.vertices[dedup.size++] = index;
        }
        if (dedup.size < 3) continue;
        auto key = dedup.vertices;
        std::sort(key.begin(), key.begin() + dedup.size);
        if (dedup.size == 3) key[3] = std::numeric_limits<Index>::max();
        if (used.insert(key).second) append_face(output, dedup);
    }
    if (mesh.custom_normals) output.custom_normals = true;
    else calculate_normals(output);
    return output;
}

Mesh mirror(const Mesh& mesh, const Json& params) {
    const auto axis = static_cast<int>(std::string_view("xyz").find(params.at("axis").get_ref<const std::string&>()));
    const float offset = params.at("offset").get<float>();
    const auto side = params.at("side").get_ref<const std::string&>();
    Mesh clipped;
    if (side != "duplicate") {
        const float direction = side == "positive" ? 1.f : -1.f;
        const auto signed_distance = [&](Index v) { return direction * (mesh.vertices[v].position[axis] - offset); };
        std::unordered_map<std::uint64_t, Index> intersections;
        std::vector<Index> point_map(mesh.vertices.size(), std::numeric_limits<Index>::max());
        const auto retained = [&](Index v) {
            if (point_map[v] == std::numeric_limits<Index>::max()) {
                point_map[v] = static_cast<Index>(clipped.vertices.size());
                clipped.copy_channels(mesh, v);
                clipped.vertices.push_back(mesh.vertices[v]);
            }
            return point_map[v];
        };
        const auto crossing = [&](Index a, Index b, float x, float y) {
            if (x == 0.f) return retained(a);
            if (y == 0.f) return retained(b);
            const auto [it, inserted] = intersections.emplace(edge_key(a, b), static_cast<Index>(clipped.vertices.size()));
            if (inserted) {
                const auto& first = mesh.vertices[a];
                const auto& second = mesh.vertices[b];
                const float t = x / (x - y);
                auto point = glm::mix(first.position, second.position, t);
                point[axis] = offset;
                clipped.mix_channels(mesh, a, b, t);
                clipped.vertices.push_back({point, glm::mix(first.normal, second.normal, t),
                    glm::mix(first.uv, second.uv, t), glm::mix(first.mask, second.mask, t)});
            }
            return it->second;
        };
        for (const auto& face : mesh_faces(mesh)) {
            std::array<Index, 8> polygon{};
            unsigned count = 0;
            for (unsigned i = 0; i < face.size; ++i) {
                const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size];
                const auto x = signed_distance(a), y = signed_distance(b);
                if (x >= 0.f) polygon[count++] = retained(a);
                if ((x > 0.f && y < 0.f) || (x < 0.f && y > 0.f)) polygon[count++] = crossing(a, b, x, y);
            }
            if (count == 4) append_face(clipped, {{polygon[0], polygon[1], polygon[2], polygon[3]}, 4, face.material});
            else for (unsigned i = 2; i < count; ++i)
                append_face(clipped, {{polygon[0], polygon[i - 1], polygon[i], 0}, 3, face.material});
        }
    }
    Mesh output;
    const auto& input = side == "duplicate" ? mesh : clipped;
    procedural::mirror(output, input, {{"axis", params.at("axis")}, {"offset", offset}, {"keep_original", true}});
    if (params.at("merge").get<bool>()) return weld(output, 1e-6f, true);
    return output;
}

Mesh solidify(const Mesh& mesh, float thickness, bool rim) {
    if (thickness == 0.f) return mesh;
    if (!fits_generation(mesh.vertices.size() * 2, mesh.indices.size() * 2))
        throw Error("ModifierLimit", "Shell exceeds the procedural memory budget");
    const auto faces = mesh_faces(mesh);
    std::unordered_map<Cell, Index, CellHash> positions;
    std::vector<Index> canonical;
    std::vector<vec3> normals(mesh.vertices.size(), vec3(0));
    canonical.reserve(mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto& vertex = mesh.vertices[i];
        const auto key = cell_at(vertex.position, 1e-6f);
        const auto entry = positions.try_emplace(key, static_cast<Index>(i)).first->second;
        canonical.push_back(entry);
        normals[entry] += vertex.normal;
    }
    auto out = mesh;
    out.vertices.reserve(mesh.vertices.size() * 2);
    const auto shift = static_cast<Index>(mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        auto vertex = mesh.vertices[i];
        const auto normal = normals[canonical[i]];
        const auto offset = glm::dot(normal, normal) > 1e-12f ? glm::normalize(normal) : vertex.normal;
        vertex.position -= offset * thickness;
        out.copy_channels(mesh, i);
        out.vertices.push_back(vertex);
    }
    std::unordered_map<std::uint64_t, Edge> boundaries;
    for (auto face : faces) {
        if (rim) for (unsigned i = 0; i < face.size; ++i) {
            const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size];
            ++boundaries.try_emplace(edge_key(canonical[a], canonical[b]), Edge{a, b}).first->second.count;
        }
        std::reverse(face.vertices.begin() + 1, face.vertices.begin() + face.size);
        for (unsigned i = 0; i < face.size; ++i) face.vertices[i] += shift;
        append_face(out, face);
    }
    for (const auto& [key, edge] : boundaries) if (edge.count == 1) {
        if (!fits_generation(out.vertices.size(), out.indices.size() + 6))
            throw Error("ModifierLimit", "Shell exceeds the procedural memory budget");
        append_face(out, {{edge.b, edge.a, edge.a + shift, edge.b + shift}, 4});
    }
    if (thickness < 0.f) {
        auto polygons = mesh_faces(out);
        out.face_sizes.clear();
        out.face_materials.clear();
        out.indices.clear();
        for (auto face : polygons) {
            std::reverse(face.vertices.begin() + 1, face.vertices.begin() + face.size);
            append_face(out, face);
        }
    }
    calculate_normals(out);
    return out;
}

void smooth(Mesh& mesh, const Json& params) {
    const auto edges = mesh_edges(mesh, mesh_faces(mesh));
    std::vector<std::vector<Index>> neighbors(mesh.vertices.size());
    std::vector<unsigned char> border(mesh.vertices.size());
    for (const auto& [key, edge] : edges) {
        neighbors[edge.a].push_back(edge.b);
        neighbors[edge.b].push_back(edge.a);
        if (edge.count != 2) border[edge.a] = border[edge.b] = 1;
    }
    for (auto& list : neighbors) std::ranges::sort(list);
    const auto count = params.at("iterations").get<unsigned>();
    const auto strength = params.at("strength").get<float>();
    const bool keep = params.at("keep_boundary").get<bool>();
    std::vector<vec3> target(mesh.vertices.size());
    for (unsigned iteration = 0; iteration < count; ++iteration) {
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            target[i] = mesh.vertices[i].position;
            if (neighbors[i].empty() || (keep && border[i])) continue;
            vec3 center{};
            for (auto n : neighbors[i]) center += mesh.vertices[n].position;
            target[i] = glm::mix(target[i], center / static_cast<float>(neighbors[i].size()), strength);
        }
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) mesh.vertices[i].position = target[i];
    }
    calculate_normals(mesh);
}

void taper(Mesh& mesh, const Json& params) {
    const auto axis = static_cast<int>(std::string_view("xyz").find(params.at("axis").get_ref<const std::string&>()));
    auto low = mesh.vertices.front().position, high = low;
    for (const auto& vertex : mesh.vertices) {
        low = glm::min(low, vertex.position);
        high = glm::max(high, vertex.position);
    }
    const auto extent = high[axis] - low[axis];
    if (extent < 1e-8f) return;
    const auto center = (low + high) * .5f;
    for (auto& vertex : mesh.vertices) {
        const auto height = vertex.position[axis];
        const auto scale = 1 + params.at("factor").get<float>() * (height - low[axis]) / extent;
        vertex.position = center + (vertex.position - center) * scale;
        vertex.position[axis] = height;
    }
    calculate_normals(mesh);
}
} // namespace

std::span<const ModifierKind> modifier_kinds() { return kinds; }

Json modifier_parameters(std::string_view type, const Json& parameters) {
    const auto definition = std::ranges::find(kinds, type, &ModifierKind::type);
    if (definition == kinds.end()) throw Error("ModifierType", "Unknown modifier");
    cymcp::validate(parameters, definition->schema);
    auto merged = definition->defaults;
    merged.update(parameters);
    return merged;
}

std::shared_ptr<const Mesh> evaluate_modifiers(std::shared_ptr<const Mesh> base, std::span<const Modifier> stack) {
    auto result = std::move(base);
    for (const auto& modifier : stack) {
        if (!modifier.enabled) continue;
        const auto& params = modifier.parameters;
        const auto& type = modifier.type;
        Mesh next;
        if (type == "array") {
            const auto count = params.at("count").get<unsigned>();
            const auto step = params.at("step").get<std::array<float, 3>>();
            procedural::reserve_copies(next, *result, count);
            for (unsigned i = 0; i < count; ++i)
                procedural::append(next, *result, vec3(step[0], step[1], step[2]) * static_cast<float>(i));
        } else if (type == "radial_array") procedural::radial_array(next, *result, params);
        else if (type == "mirror") next = mirror(*result, params);
        else if (type == "solidify") next = solidify(*result, params.at("thickness").get<float>(), params.at("rim").get<bool>());
        else if (type == "weld") next = weld(*result, params.at("distance").get<float>(), params.at("preserve_uv").get<bool>());
        else if (type == "bevel") {
            try {
                next = bevel_mesh(*result, vec3(1), params.at("radius").get<double>(),
                                  params.at("segments").get<unsigned>(), params.at("angle").get<double>(), {},
                                  params.at("clamp").get<bool>(), params.at("smooth").get<bool>(), {}).mesh;
                project_channels(result, next);
            } catch (const std::logic_error& error) { throw Error("Bevel",error.what()); }
        }
        else if (type == "subdivision") {
            next = catmull_clark(*result);
            for (int i = 1; i < params.at("levels").get<int>(); ++i) next = catmull_clark(next);
        } else {
            next = *result;
            if (type == "smooth") smooth(next, params);
            else if (type == "twist") procedural::twist(next, params);
            else if (type == "taper") taper(next, params);
            else if (type == "displace") procedural::displace(next, params);
            else if (type == "triangulate") next.face_sizes.clear();
        }
        if (next.indices.empty()) throw Error("ModifierEmpty", type + " produced an empty mesh");
        if (!fits_generation(next.vertices.size(), next.indices.size()))
            throw Error("ModifierLimit", type + " exceeds the mesh capacity");
        for (const auto& vertex : next.vertices)
            if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) || !std::isfinite(vertex.position.z) ||
                glm::any(glm::greaterThan(glm::abs(vertex.position), vec3(100000))))
                throw Error("ModifierRange", type + " produced a point outside the document coordinate range");
        result = std::make_shared<Mesh>(std::move(next));
    }
    return result;
}
} // namespace meshshade
