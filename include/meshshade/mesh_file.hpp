// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "meshshade/character_fit.hpp"
#include "meshshade/rig.hpp"
#include <cymcp/core.hpp>
#include <filesystem>

namespace meshshade {
class BinaryReader;
class BinaryWriter;

// Exact copies of the arrays of an object, without a header. Readers check every index and number.
void write_mesh(BinaryWriter& file, const Mesh& mesh);
std::shared_ptr<const Mesh> read_mesh(BinaryReader& file);
void write_zones(BinaryWriter& file, std::span<const Zone> zones);
std::vector<Zone> read_zones(BinaryReader& file, std::size_t vertices);
void write_skin(BinaryWriter& file, std::span<const SkinWeights> skin);
std::vector<SkinWeights> read_skin(BinaryReader& file, std::span<const BoneId> bones, std::size_t vertices);

// Sum modulo 2^64 of (index + 1) * ((position + 1) * 0x9E3779B97F4A7C15 | 1). It ties a morph to its triangles.
std::uint64_t triangle_fingerprint(const Mesh& mesh);

// Two 16-bit octahedral coordinates, three floats, or no normal at all.
enum class MorphNormals : std::uint32_t { none, packed, exact };

// MSMORPH1. Positions are exact. Missing normals are computed again when the file is read.
void write_morphs(BinaryWriter& file, const Mesh& base, std::span<const MorphTarget> morphs, MorphNormals normals,
                  const cymcp::Cancellation& cancellation);
std::vector<MorphTarget> read_morphs(BinaryReader& file, const Mesh& base, const cymcp::Cancellation& cancellation);
void save_morphs(const std::filesystem::path& path, const Mesh& base, std::span<const MorphTarget> morphs, MorphNormals normals,
                 const cymcp::Cancellation& cancellation);
std::vector<MorphTarget> load_morphs(const std::filesystem::path& path, const Mesh& base, const cymcp::Cancellation& cancellation);
// Raw expressions of the ue27 module: int32 vertex and three float32 in centimetres. A folder gives one target per .morph file.
std::vector<MorphTarget> load_ue27_morphs(const std::filesystem::path& path, const Mesh& base, const cymcp::Cancellation& cancellation);

// MSF1 surface: header, positions, triangles, then what its version adds. Version 5 adds tagged blocks.
struct Surface {
    Mesh mesh;
    std::vector<MorphTarget> morphs;
    std::vector<Zone> zones;
    std::string bones; // JSON armature of the skin.
    std::vector<SkinWeights> skin;
};
struct SurfaceBlocks {
    bool uv{}, normals{}, morphs{}, zones{}, skin{};
};
// Only morphs, zones or skin need version 5. Refuses to replace a file.
void save_surface(const std::filesystem::path& path, const Mesh& mesh, const SurfaceBlocks& blocks,
                  std::span<const MorphTarget> morphs, std::span<const Zone> zones, std::string_view bones,
                  std::span<const SkinWeights> skin, const cymcp::Cancellation& cancellation);
Surface load_surface(const std::filesystem::path& path, const cymcp::Cancellation& cancellation);

} // namespace meshshade
