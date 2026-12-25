// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/mesh_file.hpp"
#include "binary_file.hpp"
#include "parallel.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <atomic>
#include <cmath>
#include <limits>
#include <set>

namespace meshshade {
using cymcp::Error;
using glm::vec3;

namespace {
constexpr std::array<char, 8> morph_magic{'M', 'S', 'M', 'O', 'R', 'P', 'H', '1'};
using Packed = std::array<std::int16_t, 2>;

// Octahedral map of the sphere on a square.
Packed pack_normal(vec3 n) {
    n /= std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
    glm::vec2 p(n.x, n.y);
    if (n.z < 0) p = {(1 - std::abs(n.y)) * (n.x < 0 ? -1.f : 1.f), (1 - std::abs(n.x)) * (n.y < 0 ? -1.f : 1.f)};
    const auto fixed = [](float v) { return static_cast<std::int16_t>(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f)); };
    return {fixed(p.x), fixed(p.y)};
}
vec3 unpack_normal(Packed value) {
    const glm::vec2 p(value[0] / 32767.f, value[1] / 32767.f);
    vec3 n(p.x, p.y, 1 - std::abs(p.x) - std::abs(p.y));
    if (n.z < 0) n = {(1 - std::abs(p.y)) * (p.x < 0 ? -1.f : 1.f), (1 - std::abs(p.x)) * (p.y < 0 ? -1.f : 1.f), n.z};
    return glm::normalize(n);
}

struct Point { std::uint32_t vertex; vec3 position; };
struct PackedPoint { std::uint32_t vertex; vec3 position; Packed normal; };
static_assert(sizeof(Point) == 16 && sizeof(PackedPoint) == 20 && sizeof(MorphDelta) == 28);

void check_rows(const std::vector<MorphDelta>& rows, std::size_t vertices, const std::string& name) {
    const auto finite = [](vec3 v, float limit) {
        for (int k = 0; k < 3; ++k) if (!(std::abs(v[k]) <= limit)) return false;
        return true;
    };
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].vertex >= vertices || (i && rows[i - 1].vertex >= rows[i].vertex) ||
            !finite(rows[i].position, 200000.f) || !finite(rows[i].normal, 2.f))
            throw Error("Morph", "Invalid rows in " + name);
}
}

namespace {
enum MeshChannel : std::uint32_t { has_uv = 1, authored_normals = 2, has_mask = 4, has_colors = 8, has_uv1 = 16 };

void check_numbers(BinaryReader& file, const float* values, std::size_t count, float limit) {
    std::atomic_bool valid{true};
    parallel_blocks(count, 262144, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) if (!(std::abs(values[i]) <= limit)) { valid = false; return; }
    });
    if (!valid) file.fail();
}
template<class Row>
std::vector<Row> read_numbers(BinaryReader& file, std::uint64_t count, float limit) {
    auto rows = file.rows<Row>(count);
    check_numbers(file, reinterpret_cast<const float*>(rows.data()), rows.size() * sizeof(Row) / sizeof(float), limit);
    return rows;
}
void check_indices(BinaryReader& file, const std::vector<std::uint32_t>& indices, std::size_t vertices) {
    if (std::ranges::any_of(indices, [&](auto i) { return i >= vertices; })) file.fail();
}
}

void write_mesh(BinaryWriter& file, const Mesh& mesh) {
    const auto n = mesh.vertices.size();
    const bool mask = std::ranges::any_of(mesh.vertices, [](const Vertex& v) { return v.mask != 0; });
    const bool uv = mesh.uv_present || std::ranges::any_of(mesh.vertices, [](const Vertex& v) { return v.uv != glm::vec2(0); });
    std::uint32_t channels = has_uv * uv | authored_normals * mesh.custom_normals | has_mask * mask | has_colors * !mesh.colors.empty();
    for (std::size_t i = 0; i < Mesh::extra_uvs().size(); ++i) channels |= (has_uv1 << i) * !(mesh.*Mesh::extra_uvs()[i]).empty();
    file.value(std::uint64_t(n));
    file.value(std::uint64_t(mesh.indices.size()));
    file.value(std::uint64_t(mesh.face_sizes.size()));
    file.value(std::uint64_t(mesh.face_materials.size()));
    file.value(channels);
    file.rows(n, [&](std::size_t i) { return mesh.vertices[i].position; });
    file.rows(n, [&](std::size_t i) { return mesh.vertices[i].normal; });
    if (uv) file.rows(n, [&](std::size_t i) { return mesh.vertices[i].uv; });
    if (mask) file.rows(n, [&](std::size_t i) { return mesh.vertices[i].mask; });
    if (!mesh.colors.empty()) file.bytes(mesh.colors.data(), n * sizeof(glm::vec4));
    for (const auto layer : Mesh::extra_uvs()) if (!(mesh.*layer).empty()) file.bytes((mesh.*layer).data(), n * sizeof(glm::vec2));
    file.bytes(mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
    file.bytes(mesh.face_sizes.data(), mesh.face_sizes.size());
    file.bytes(mesh.face_materials.data(), mesh.face_materials.size() * sizeof(std::uint32_t));
}

std::shared_ptr<const Mesh> read_mesh(BinaryReader& file) {
    const auto n = file.value<std::uint64_t>(), corners = file.value<std::uint64_t>();
    const auto faces = file.value<std::uint64_t>(), slots = file.value<std::uint64_t>();
    const auto channels = file.value<std::uint32_t>();
    if (!n || !corners || corners % 3 || n > mesh_vertex_limit || corners > mesh_index_limit || channels >= has_uv1 << 3 ||
        n > file.remaining() / 24) file.fail();
    auto mesh = std::make_shared<Mesh>();
    mesh->uv_present = channels & has_uv;
    mesh->custom_normals = channels & authored_normals;
    auto& vertices = mesh->vertices;
    vertices.resize(n);
    const auto positions = read_numbers<vec3>(file, n, 100000.f), normals = read_numbers<vec3>(file, n, 2.f);
    for (std::size_t i = 0; i < n; ++i) vertices[i].position = positions[i], vertices[i].normal = normals[i];
    if (channels & has_uv) {
        const auto uv = read_numbers<glm::vec2>(file, n, 100000.f);
        for (std::size_t i = 0; i < n; ++i) vertices[i].uv = uv[i];
    }
    if (channels & has_mask) {
        const auto mask = read_numbers<float>(file, n, 1.f);
        for (std::size_t i = 0; i < n; ++i) vertices[i].mask = std::max(0.f, mask[i]);
    }
    if (channels & has_colors) mesh->colors = read_numbers<glm::vec4>(file, n, 1.f);
    for (std::size_t i = 0; i < Mesh::extra_uvs().size(); ++i) if (channels & has_uv1 << i) {
        if (i ? (mesh.get()->*Mesh::extra_uvs()[i - 1]).empty() : !mesh->uv_present) file.fail();
        mesh.get()->*Mesh::extra_uvs()[i] = read_numbers<glm::vec2>(file, n, 100000.f);
    }
    mesh->indices = file.rows<std::uint32_t>(corners);
    check_indices(file, mesh->indices, n);
    mesh->face_sizes = file.rows<std::uint8_t>(faces);
    std::size_t cursor = 0;
    for (const auto size : mesh->face_sizes) {
        const auto* t = mesh->indices.data() + cursor;
        cursor += size == 4 ? 6 : 3;
        if ((size != 3 && size != 4) || cursor > corners || (size == 4 && (t[0] != t[3] || t[2] != t[4]))) file.fail();
    }
    if ((faces && cursor != corners) || (slots && slots != mesh->face_count())) file.fail();
    mesh->face_materials = file.rows<std::uint32_t>(slots);
    return mesh;
}

void write_zones(BinaryWriter& file, std::span<const Zone> zones) {
    static_assert(sizeof(ZoneValue) == 8);
    file.value(static_cast<std::uint32_t>(zones.size()));
    for (const auto& zone : zones) {
        file.text(zone.name);
        file.value(std::uint64_t(zone.values->size()));
        file.bytes(zone.values->data(), zone.values->size() * sizeof(ZoneValue));
    }
}

std::vector<Zone> read_zones(BinaryReader& file, std::size_t vertices) {
    const auto count = file.value<std::uint32_t>();
    if (count > max_zones) file.fail();
    std::vector<Zone> zones(count);
    for (auto& zone : zones) {
        zone.name = file.text(1024);
        auto values = file.rows<ZoneValue>(file.value<std::uint64_t>());
        for (std::size_t i = 0; i < values.size(); ++i)
            if (values[i].vertex >= vertices || (i && values[i - 1].vertex >= values[i].vertex) ||
                !(values[i].value > 0 && values[i].value <= 1)) file.fail();
        zone.values = std::make_shared<std::vector<ZoneValue>>(std::move(values));
    }
    return zones;
}

void write_skin(BinaryWriter& file, std::span<const SkinWeights> skin) {
    static_assert(sizeof(Influence) == 8);
    std::vector<std::uint8_t> counts(skin.size());
    std::vector<Influence> used;
    for (std::size_t i = 0; i < skin.size(); ++i) for (const auto& influence : skin[i]) if (influence.weight > 0) {
        ++counts[i];
        used.push_back(influence);
    }
    file.value(std::uint64_t(counts.size()));
    file.value(std::uint64_t(used.size()));
    file.bytes(counts.data(), counts.size());
    file.bytes(used.data(), used.size() * sizeof(Influence));
}

std::vector<SkinWeights> read_skin(BinaryReader& file, std::span<const BoneId> bones, std::size_t vertices) {
    const auto count = file.value<std::uint64_t>(), total = file.value<std::uint64_t>();
    if (count != vertices) file.fail();
    const auto counts = file.rows<std::uint8_t>(count);
    const auto used = file.rows<Influence>(total);
    const std::set<BoneId> known(bones.begin(), bones.end());
    std::vector<SkinWeights> skin(vertices);
    std::size_t cursor = 0;
    for (std::size_t i = 0; i < vertices; ++i) {
        if (counts[i] > skin[i].size() || counts[i] > total - cursor) file.fail();
        float sum = 0;
        for (unsigned k = 0; k < counts[i]; ++k) {
            const auto& influence = skin[i][k] = used[cursor++];
            if (!(influence.weight > 0 && influence.weight <= 1.001f) || !known.contains(influence.bone)) file.fail();
            for (unsigned j = 0; j < k; ++j) if (skin[i][j].bone == influence.bone) file.fail();
            sum += influence.weight;
        }
        if (counts[i] && std::abs(sum - 1) > .001f) file.fail();
    }
    if (cursor != total) file.fail();
    return skin;
}

std::uint64_t triangle_fingerprint(const Mesh& mesh) {
    std::atomic_uint64_t total{};
    parallel_blocks(mesh.indices.size(), 262144, [&](std::size_t begin, std::size_t end) {
        std::uint64_t sum = 0;
        for (auto i = begin; i < end; ++i) sum += (std::uint64_t(mesh.indices[i]) + 1) * ((i + 1) * 0x9E3779B97F4A7C15ull | 1);
        total += sum;
    });
    return total;
}

void write_morphs(BinaryWriter& file, const Mesh& base, std::span<const MorphTarget> morphs, MorphNormals normals,
                  const cymcp::Cancellation& cancellation) {
    file.value(morph_magic);
    file.value(std::uint64_t(base.vertices.size()));
    file.value(triangle_fingerprint(base));
    file.value(static_cast<std::uint32_t>(morphs.size()));
    for (const auto& morph : morphs) {
        cancellation.check();
        const auto& rows = *morph.deltas;
        file.text(morph.name);
        file.text(morph.category);
        file.value(morph.weight);
        file.value(static_cast<std::uint32_t>(normals));
        file.value(std::uint64_t(rows.size()));
        if (normals == MorphNormals::exact) file.bytes(rows.data(), rows.size() * sizeof(MorphDelta));
        else if (normals == MorphNormals::none) file.rows(rows.size(), [&](std::size_t i) { return Point{rows[i].vertex, rows[i].position}; });
        else file.rows(rows.size(), [&](std::size_t i) {
            // The direction at full weight, because a difference has no fixed length.
            const auto& start = base.vertices[rows[i].vertex].normal;
            const auto n = start + rows[i].normal;
            return PackedPoint{rows[i].vertex, rows[i].position, pack_normal(glm::dot(n, n) > 1e-16f ? n : start)};
        });
    }
}

std::vector<MorphTarget> read_morphs(BinaryReader& file, const Mesh& base, const cymcp::Cancellation& cancellation) {
    if (file.value<std::array<char, 8>>() != morph_magic) throw Error("Morph", "Not an MSMORPH1 file");
    if (file.value<std::uint64_t>() != base.vertices.size() || file.value<std::uint64_t>() != triangle_fingerprint(base))
        throw Error("MorphTopology", "This file was made for a mesh with other vertices or triangles");
    std::vector<MorphTarget> morphs;
    std::vector<std::size_t> bare;
    for (auto count = file.value<std::uint32_t>(); count--;) {
        cancellation.check();
        MorphTarget morph;
        morph.name = file.text(1024);
        morph.category = file.text(64);
        morph.weight = file.value<float>();
        const auto normals = file.value<std::uint32_t>();
        const auto count_rows = file.value<std::uint64_t>();
        if (count_rows > base.vertices.size() || normals > 2 || !(std::abs(morph.weight) <= 100)) file.fail();
        std::vector<MorphDelta> rows;
        if (normals == 2) rows = file.rows<MorphDelta>(count_rows);
        else if (normals == 1) {
            rows.reserve(count_rows);
            for (const auto& row : file.rows<PackedPoint>(count_rows)) {
                if (row.vertex >= base.vertices.size()) file.fail();
                rows.push_back({row.vertex, row.position, unpack_normal(row.normal) - base.vertices[row.vertex].normal});
            }
        } else {
            rows.reserve(count_rows);
            for (const auto& row : file.rows<Point>(count_rows)) rows.push_back({row.vertex, row.position, vec3(0)});
            bare.push_back(morphs.size());
        }
        check_rows(rows, base.vertices.size(), morph.name);
        morph.deltas = std::make_shared<std::vector<MorphDelta>>(std::move(rows));
        morphs.push_back(std::move(morph));
    }
    if (!bare.empty()) {
        const MorphShading shading(base);
        parallel_blocks(bare.size(), 1, [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                cancellation.check();
                auto& morph = morphs[bare[i]];
                morph.deltas = std::make_shared<std::vector<MorphDelta>>(shading.complete(*morph.deltas));
            }
        });
    }
    return morphs;
}

void save_morphs(const std::filesystem::path& path, const Mesh& base, std::span<const MorphTarget> morphs, MorphNormals normals,
                 const cymcp::Cancellation& cancellation) {
    BinaryWriter file(path);
    write_morphs(file, base, morphs, normals, cancellation);
    cancellation.check();
    file.commit();
}

std::vector<MorphTarget> load_morphs(const std::filesystem::path& path, const Mesh& base, const cymcp::Cancellation& cancellation) {
    BinaryReader file(path);
    auto morphs = read_morphs(file, base, cancellation);
    if (file.remaining()) file.fail();
    return morphs;
}

std::vector<MorphTarget> load_ue27_morphs(const std::filesystem::path& path, const Mesh& base, const cymcp::Cancellation& cancellation) {
    std::vector<std::filesystem::path> files;
    if (std::filesystem::is_directory(path)) {
        for (const auto& entry : std::filesystem::directory_iterator(path))
            if (entry.path().extension() == ".morph") files.push_back(entry.path());
        std::ranges::sort(files);
    } else files.push_back(path);
    if (files.empty()) throw Error("Morph", "No .morph file in this folder");
    std::vector<MorphTarget> morphs(files.size());
    const MorphShading shading(base);
    parallel_blocks(files.size(), 1, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            cancellation.check();
            const auto name = cymcp::path_utf8(files[i].stem());
            BinaryReader file(files[i]);
            if (file.size() % sizeof(Point)) file.fail();
            std::vector<MorphDelta> rows;
            for (const auto& row : file.rows<Point>(file.size() / sizeof(Point))) rows.push_back({row.vertex, row.position * .01f, vec3(0)});
            std::ranges::sort(rows, {}, &MorphDelta::vertex);
            check_rows(rows, base.vertices.size(), name);
            morphs[i] = {name, 0.f, std::make_shared<std::vector<MorphDelta>>(shading.complete(rows)), "FacsExpression"};
        }
    });
    return morphs;
}

void save_surface(const std::filesystem::path& path, const Mesh& mesh, const SurfaceBlocks& blocks,
                  std::span<const MorphTarget> morphs, std::span<const Zone> zones, std::string_view bones,
                  std::span<const SkinWeights> skin, const cymcp::Cancellation& cancellation) {
    const bool tagged = blocks.morphs || blocks.zones || blocks.skin;
    const auto n = mesh.vertices.size();
    BinaryWriter file(path);
    // Version 1 is the bare surface. Add 1 for UV0 and 2 for authored normals.
    file.value(std::array<std::uint32_t, 4>{0x3146534d, tagged ? 5u : 1u + blocks.uv + 2u * blocks.normals,
                                            std::uint32_t(n), std::uint32_t(mesh.indices.size() / 3)});
    file.rows(n, [&](std::size_t i) { return mesh.vertices[i].position; });
    file.bytes(mesh.indices.data(), mesh.indices.size() * 4);
    const auto block = [&](const char* tag, auto write) {
        std::uint64_t start = 0;
        if (tagged) {
            file.bytes(tag, 4);
            start = file.position();
            file.value(std::uint64_t{});
        }
        write();
        if (tagged) file.close_block(start);
        cancellation.check();
    };
    if (blocks.uv) block("UV0 ", [&] { file.rows(n, [&](std::size_t i) { return mesh.vertices[i].uv; }); });
    if (blocks.normals) block("NORM", [&] { file.rows(n, [&](std::size_t i) { return mesh.vertices[i].normal; }); });
    if (blocks.zones) block("ZONE", [&] { write_zones(file, zones); });
    if (blocks.morphs) block("MORF", [&] { write_morphs(file, mesh, morphs, MorphNormals::exact, cancellation); });
    if (blocks.skin) block("SKIN", [&] {
        file.text(bones);
        write_skin(file, skin);
    });
    file.commit(false);
}

Surface load_surface(const std::filesystem::path& path, const cymcp::Cancellation& cancellation) {
    BinaryReader file(path);
    const auto header = file.value<std::array<std::uint32_t, 4>>();
    const auto count = std::size_t(header[2]), indices = std::size_t(header[3]) * 3;
    const auto version = header[1];
    const bool uv = version == 2 || version == 4, normals = version == 3 || version == 4;
    const auto expected = 16 + count * (12 + 8 * uv + 12 * normals) + indices * 4;
    if (header[0] != 0x3146534d || version < 1 || version > 5 || !count || !indices || !fits_generation(count, indices) ||
        (version == 5 ? file.size() < expected : file.size() != expected))
        throw Error("Surface", "Invalid MSF1 surface header or size");
    Surface surface;
    auto& mesh = surface.mesh;
    mesh.vertices.resize(count);
    const auto positions = read_numbers<vec3>(file, count, 100000.f);
    for (std::size_t i = 0; i < count; ++i) mesh.vertices[i].position = positions[i];
    mesh.indices = file.rows<std::uint32_t>(indices);
    check_indices(file, mesh.indices, count);
    calculate_normals(mesh);
    const auto read_uv = [&] {
        const auto coordinates = read_numbers<glm::vec2>(file, count, std::numeric_limits<float>::max());
        for (std::size_t i = 0; i < count; ++i) mesh.vertices[i].uv = coordinates[i];
        mesh.uv_present = true;
    };
    const auto read_normals = [&](bool exact) {
        const auto values = read_numbers<vec3>(file, count, exact ? 2.f : 1e18f);
        for (std::size_t i = 0; i < count; ++i) {
            const float squared = glm::dot(values[i], values[i]);
            if (squared > 1e-16f) mesh.vertices[i].normal = exact ? values[i] : values[i] / std::sqrt(squared);
        }
        mesh.custom_normals = true;
    };
    if (uv) read_uv();
    if (normals) read_normals(false);
    while (version == 5 && file.remaining()) {
        cancellation.check();
        const auto tag = file.value<std::array<char, 4>>();
        const auto size = file.value<std::uint64_t>();
        const auto start = file.position();
        if (size > file.remaining()) file.fail();
        const auto is = [&](const char* name) { return std::equal(tag.begin(), tag.end(), name); };
        if (is("UV0 ")) read_uv();
        else if (is("NORM")) read_normals(true);
        else if (is("ZONE")) surface.zones = read_zones(file, count);
        else if (is("MORF")) surface.morphs = read_morphs(file, mesh, cancellation);
        else if (is("SKIN")) {
            surface.bones = file.text(64 * 1024 * 1024);
            std::vector<BoneId> bones;
            const auto rig = cymcp::parse_json(surface.bones, surface.bones.size());
            for (const auto& bone : rig.at("bones")) bones.push_back(bone.at("bone").get<BoneId>());
            surface.skin = read_skin(file, bones, count);
        } else file.seek(start + size); // A later version may add blocks.
        if (file.position() != start + size) file.fail();
    }
    return surface;
}

} // namespace meshshade
