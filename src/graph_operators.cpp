// SPDX-License-Identifier: GPL-3.0-or-later
#include "graph_operators.hpp"
#include "weld.hpp"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/noise.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

namespace meshshade::procedural {
namespace {
using cymcp::Error;
using cymcp::Json;

float scalar(const Json& params, const char* key, float fallback, float low, float high) {
    if (!params.contains(key)) return fallback;
    const auto& value = params.at(key);
    if (!value.is_number()) throw Error("InvalidGraph", std::string(key) + " must be numeric");
    const auto number = value.get<double>();
    if (!std::isfinite(number) || number < low || number > high)
        throw Error("InvalidGraph", std::string(key) + " is outside the supported range");
    return static_cast<float>(number);
}

std::uint32_t integer(const Json& params, const char* key, std::uint32_t fallback,
                      std::uint32_t minimum, std::uint32_t maximum) {
    if (!params.contains(key)) return fallback;
    const auto& value = params.at(key);
    if (!value.is_number_integer() || value.get<std::uint64_t>() < minimum || value.get<std::uint64_t>() > maximum)
        throw Error("InvalidGraph", std::string(key) + " is outside the supported integer range");
    return value.get<std::uint32_t>();
}

std::mt19937 generator(const Json& params) {
    return std::mt19937(integer(params, "seed", 1, 0, std::numeric_limits<std::uint32_t>::max()));
}

float unit_random(std::mt19937& rng) { return static_cast<float>(rng() >> 8) / 16777216.f; }

int axis_of(const Json& params) {
    const auto value = params.value("axis", std::string("z"));
    if (value == "x") return 0;
    if (value == "y") return 1;
    if (value == "z") return 2;
    throw Error("InvalidGraph", "Axis must be x, y or z");
}
} // namespace

void reserve_copies(Mesh& out, const Mesh& source, std::size_t count) {
    if (source.vertices.size() > mesh_vertex_limit / count || source.indices.size() > mesh_index_limit / count ||
        !fits_generation(source.vertices.size() * count, source.indices.size() * count))
        throw Error("GraphLimit", "Procedural result exceeds the mesh capacity");
    out.vertices.reserve(source.vertices.size() * count);
    out.indices.reserve(source.indices.size() * count);
}

void append(Mesh& destination, const Mesh& mesh, glm::vec3 offset, glm::mat3 basis, bool reflected) {
    if (!fits_generation(destination.vertices.size() + mesh.vertices.size(), destination.indices.size() + mesh.indices.size()))
        throw Error("GraphLimit", "Procedural result exceeds the mesh capacity");
    destination.custom_normals |= mesh.custom_normals;
    destination.uv_present |= mesh.uv_present;
    const auto append_layer = [&](const auto& source, auto& dest, auto fallback) {
        if (source.empty() && dest.empty()) return;
        dest.resize(destination.vertices.size(), fallback);
        if (source.empty()) dest.resize(dest.size() + mesh.vertices.size(), fallback);
        else dest.insert(dest.end(), source.begin(), source.end());
    };
    append_layer(mesh.colors, destination.colors, glm::vec4(1));
    for (const auto layer : Mesh::extra_uvs()) append_layer(mesh.*layer, destination.*layer, glm::vec2(0));
    const auto start = static_cast<std::uint32_t>(destination.vertices.size());
    for (auto vertex : mesh.vertices) {
        vertex.position = basis * vertex.position + offset;
        vertex.normal = glm::normalize(basis * vertex.normal);
        destination.vertices.push_back(vertex);
    }
    if (!mesh.face_sizes.empty() || !destination.face_sizes.empty() ||
        !mesh.face_materials.empty() || !destination.face_materials.empty()) {
        for (auto face : mesh_faces(mesh)) {
            if (reflected) std::reverse(face.vertices.begin() + 1, face.vertices.begin() + face.size);
            for (unsigned i = 0; i < face.size; ++i) face.vertices[i] += start;
            append_face(destination, face);
        }
        return;
    }
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        destination.indices.push_back(mesh.indices[i] + start);
        destination.indices.push_back(mesh.indices[i + (reflected ? 2 : 1)] + start);
        destination.indices.push_back(mesh.indices[i + (reflected ? 1 : 2)] + start);
    }
}

Mesh grid(const Json& params) {
    const auto columns = integer(params, "columns", 16, 2, 256);
    const auto rows = integer(params, "rows", 16, 2, 256);
    const glm::vec2 size{scalar(params, "width", 4, 0.001f, 10000),
                         scalar(params, "height", 4, 0.001f, 10000)};
    Mesh result;
    result.vertices.reserve(static_cast<std::size_t>(rows) * columns);
    result.indices.reserve(static_cast<std::size_t>(rows - 1) * (columns - 1) * 6);
    for (std::uint32_t y = 0; y < rows; ++y) {
        for (std::uint32_t x = 0; x < columns; ++x) {
            const glm::vec2 uv{static_cast<float>(x) / static_cast<float>(columns - 1),
                               static_cast<float>(y) / static_cast<float>(rows - 1)};
            result.vertices.push_back({glm::vec3((uv - 0.5f) * size, 0), {0, 0, 1}, uv});
            if (!y || !x) continue;
            const auto c = y * columns + x, b = c - columns;
            result.indices.insert(result.indices.end(), {b - 1, b, c, b - 1, c, c - 1});
        }
    }
    return result;
}

void radial_array(Mesh& out, const Mesh& input, const Json& params) {
    const auto count = integer(params, "count", 12, 1, 256);
    const auto radius = scalar(params, "radius", 2, 0, 10000);
    const auto sweep = scalar(params, "sweep_degrees", 360, -360, 360);
    const auto align = params.value("rotate_copies", true);
    const auto segments = std::abs(sweep) == 360.f ? count : std::max(count - 1, 1u);
    reserve_copies(out, input, count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const float angle = glm::radians(sweep * static_cast<float>(i) / static_cast<float>(segments));
        const auto rotation = glm::mat3(glm::rotate(glm::mat4(1), angle, glm::vec3{0, 0, 1}));
        append(out, input, rotation * glm::vec3(radius, 0, 0), align ? rotation : glm::mat3(1));
    }
}

std::vector<std::uint32_t> smooth_groups(const Mesh& mesh) {
    auto groups = coincident_vertices(mesh);
    // Chain the distinct normals of each position, starting at its first vertex.
    std::vector<std::uint32_t> next(groups.size(), UINT32_MAX);
    for (std::uint32_t i = 0; i < groups.size(); ++i) {
        auto current = groups[i];
        while (current != i) {
            const auto change = mesh.vertices[current].normal - mesh.vertices[i].normal;
            if (glm::dot(change, change) < 1e-6f) break;
            if (next[current] == UINT32_MAX) next[current] = i;
            current = next[current];
        }
        groups[i] = current;
    }
    return groups;
}

void calculate_normals(Mesh& mesh, std::span<const std::uint32_t> groups) {
    meshshade::calculate_normals(mesh);
    std::vector<glm::vec3> sums(groups.size(), glm::vec3(0));
    for (std::size_t i = 0; i < groups.size(); ++i) sums[groups[i]] += mesh.vertices[i].normal;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto sum = sums[groups[i]];
        if (glm::dot(sum, sum) > 1e-10f) mesh.vertices[i].normal = glm::normalize(sum);
    }
}

void displace(Mesh& out, const Json& params) {
    const auto amplitude = scalar(params, "amplitude", 0.24f, -1000, 1000);
    const auto frequency = scalar(params, "frequency", 1.5f, 0.00001f, 1000);
    const auto octaves = integer(params, "octaves", 3, 1, 6);
    auto rng = generator(params);
    const glm::vec3 origin{unit_random(rng) * 1024, unit_random(rng) * 1024, unit_random(rng) * 1024};
    // Every corner at a point takes one direction, otherwise hard edges and seams tear open.
    const auto points = coincident_vertices(out);
    const auto groups = smooth_groups(out);
    std::vector<glm::vec3> directions(points.size(), glm::vec3(0));
    for (std::size_t i = 0; i < groups.size(); ++i)
        if (groups[i] == i) directions[points[i]] += out.vertices[i].normal;
    for (std::size_t i = 0; i < points.size(); ++i) if (points[i] == i) {
        auto& direction = directions[i];
        direction = glm::dot(direction, direction) > 1e-6f ? glm::normalize(direction) : out.vertices[i].normal;
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        auto& vertex = out.vertices[i];
        auto p = vertex.position * frequency;
        float sample = 0, strength = 1, total = 0;
        for (std::uint32_t octave = 0; octave < octaves; ++octave) {
            sample += strength * glm::perlin(p + origin);
            total += strength;
            strength *= 0.5f;
            p *= 2.f;
        }
        vertex.position += directions[points[i]] * (amplitude * sample / total);
    }
    calculate_normals(out, groups);
}

void twist(Mesh& out, const Json& params) {
    const auto angle = glm::radians(scalar(params, "degrees_per_metre", 70, -3600, 3600));
    const int axis = axis_of(params), a = (axis + 1) % 3, b = (axis + 2) % 3;
    const auto groups = smooth_groups(out);
    for (auto& vertex : out.vertices) {
        auto& p = vertex.position;
        const auto sine = std::sin(p[axis] * angle), cosine = std::cos(p[axis] * angle);
        const auto x = p[a], y = p[b];
        p[a] = cosine * x - sine * y;
        p[b] = sine * x + cosine * y;
    }
    calculate_normals(out, groups);
}

void mirror(Mesh& out, const Mesh& input, const Json& params) {
    const auto axis = axis_of(params);
    const auto keep = params.value("keep_original", true);
    glm::mat3 basis(1);
    glm::vec3 offset{};
    basis[axis][axis] = -1;
    offset[axis] = 2 * scalar(params, "offset", 0, -100000, 100000);
    reserve_copies(out, input, keep ? 2 : 1);
    if (keep) append(out, input);
    append(out, input, offset, basis, true);
}

void scatter(Mesh& out, const Mesh& surface, const Mesh& instance, const Json& params,
             const cymcp::Cancellation& cancellation) {
    const auto count = integer(params, "count", 32, 1, 50000);
    const auto first_scale = scalar(params, "min_scale", 0.8f, 0.001f, 1000);
    const auto last_scale = scalar(params, "max_scale", 1.2f, first_scale, 1000);
    if (last_scale < first_scale) throw Error("InvalidGraph", "Maximum scatter scale is below the minimum");
    const bool align = params.value("align_normal", true);
    const bool spin = params.value("random_rotation", true);
    auto rng = generator(params);
    reserve_copies(out, instance, count);
    std::vector<double> cumulative;
    cumulative.reserve(surface.indices.size() / 3);
    double area = 0;
    for (std::size_t i = 0; i < surface.indices.size(); i += 3) {
        const auto a = surface.vertices[surface.indices[i]].position;
        const auto b = surface.vertices[surface.indices[i + 1]].position;
        const auto c = surface.vertices[surface.indices[i + 2]].position;
        area += glm::length(glm::cross(glm::dvec3(b - a), glm::dvec3(c - a)));
        cumulative.push_back(area);
    }
    if (!(area > 1e-12)) throw Error("InvalidGraph", "Scatter surface has no triangle area");
    for (std::uint32_t i = 0; i < count; ++i) {
        if (i % 64 == 0) cancellation.check();
        const auto triangle = std::upper_bound(cumulative.begin(), cumulative.end(), unit_random(rng) * area);
        const auto start = static_cast<std::size_t>(triangle - cumulative.begin()) * 3;
        const auto& a = surface.vertices[surface.indices[start]];
        const auto& b = surface.vertices[surface.indices[start + 1]];
        const auto& c = surface.vertices[surface.indices[start + 2]];
        const auto t = std::sqrt(unit_random(rng)), s = unit_random(rng);
        const auto u = 1.f - t, v = t * (1.f - s), w = t * s;
        const auto point = a.position * u + b.position * v + c.position * w;
        auto basis = glm::mat3(1);
        if (align) {
            auto z = a.normal * u + b.normal * v + c.normal * w;
            if (glm::dot(z, z) < 1e-8f) z = glm::cross(b.position - a.position, c.position - a.position);
            z = glm::normalize(z);
            const auto reference = std::abs(z.z) < 0.95f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
            const auto x = glm::normalize(glm::cross(reference, z));
            basis = glm::mat3(x, glm::cross(z, x), z);
        }
        if (spin)
            basis *= glm::mat3(glm::rotate(glm::mat4(1), glm::radians(360.f * unit_random(rng)), glm::vec3{0, 0, 1}));
        basis *= glm::mix(first_scale, last_scale, unit_random(rng));
        append(out, instance, point, basis);
    }
}

} // namespace meshshade::procedural
