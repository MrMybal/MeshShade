// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/character_fit.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace meshshade {
namespace {
// CyDNA DnaCodec, little-endian ArchetypePack v1. The morph bank includes its
// neutral. Pose weights belong to a DnaDocument, not to an ArchetypePack.
std::uint64_t fnv1a(std::string_view bytes) {
    std::uint64_t h = 14695981039346656037ull;
    for (unsigned char byte : bytes) h = (h ^ byte) * 1099511628211ull;
    return h;
}

class PackWriter {
public:
    std::string bytes = "CYDNAPCK";
    void u32(std::uint32_t x) {
        for (unsigned i = 0; i < 32; i += 8) bytes.push_back(static_cast<char>((x >> i) & 255));
    }
    void u64(std::uint64_t x) {
        u32(static_cast<std::uint32_t>(x));
        u32(static_cast<std::uint32_t>(x >> 32));
    }
    void count(std::size_t n) {
        if (n > (1u << 24)) throw std::invalid_argument("Array exceeds CyDNA v1 capacity");
        u32(static_cast<std::uint32_t>(n));
    }
    void text(std::string_view name) {
        if (name.size() > (1u << 20)) throw std::invalid_argument("Name exceeds CyDNA v1 capacity");
        count(name.size());
        bytes.append(name);
    }
    void scalar(float f) { u32(std::bit_cast<std::uint32_t>(f)); }
    void vector(glm::vec3 p, bool forward_y) {
        // Match MeshShade's Unreal conversion for +X forward, or swap X/Y for +Y forward.
        scalar(forward_y ? p.y : p.x);
        scalar(forward_y ? p.x : -p.y);
        scalar(p.z);
    }
};
} // namespace

std::string encode_cydna_morphs(const Mesh& neutral, std::span<const MorphTarget> morphs,
                                std::string_view name, unsigned part, bool forward_y) {
    constexpr char tiles[] = {0, 1, 2, 2, 3, 0, 0};
    if (part >= std::size(tiles) || neutral.vertices.empty() || neutral.indices.empty() ||
        neutral.indices.size() % 3 || morphs.empty()) throw std::invalid_argument("Invalid CyDNA morph bank");
    PackWriter w;
    w.u32(1);
    w.u32(0);
    w.u64(fnv1a(name));
    w.text(name);
    w.u32(1);
    w.text(name);
    w.count(neutral.vertices.size());
    for (const auto& v : neutral.vertices) w.vector(v.position * 100.f, forward_y);
    for (const auto& v : neutral.vertices) w.vector(v.normal, forward_y);
    for (const auto& v : neutral.vertices) { w.scalar(v.uv.x); w.scalar(v.uv.y); }
    w.bytes.append(neutral.vertices.size(), static_cast<char>(part));
    w.bytes.append(neutral.vertices.size(), tiles[part]);
    w.count(neutral.indices.size());
    for (std::size_t i = 0; i < neutral.indices.size(); i += 3) {
        // Reverse winding when changing handedness.
        w.u32(neutral.indices[i]);
        w.u32(neutral.indices[i + 2]);
        w.u32(neutral.indices[i + 1]);
    }
    w.count(morphs.size());
    for (const auto& m : morphs) {
        const auto category = std::ranges::find(morph_categories, m.category);
        if (category == morph_categories.end() || !m.deltas) throw std::invalid_argument("Invalid CyDNA morph");
        w.u64(fnv1a(m.name));
        w.text(m.name);
        w.bytes.push_back(static_cast<char>(category - morph_categories.begin()));
        w.count(m.deltas->size());
        w.bytes.push_back(m.deltas->empty() ? 0 : 1);
        for (const auto& d : *m.deltas) {
            if (d.vertex >= neutral.vertices.size()) throw std::invalid_argument("Invalid morph vertex");
            w.u32(d.vertex);
        }
        for (const auto& d : *m.deltas) w.vector(d.position * 100.f, forward_y);
        for (const auto& d : *m.deltas) w.vector(d.normal, forward_y);
    }
    // No skeleton, joint regression, skin, eye orbits, anchors or wrinkle mappings in a morph-only bank.
    for (int i = 0; i < 6; ++i) w.u32(0);
    w.u64(fnv1a(w.bytes));
    return std::move(w.bytes);
}

} // namespace meshshade
