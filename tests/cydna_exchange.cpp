// SPDX-License-Identifier: GPL-3.0-or-later
// Optional interoperability test against the actual CyDNA codec and CPU evaluator.
#include "meshshade/character_fit.hpp"
#include <cydna/io/DnaCodec.h>
#include <cydna/deform/MorphEvaluator.h>
#include <cmath>
#include <cstring>

int main() {
    using namespace meshshade;
    Mesh neutral;
    neutral.vertices = {{{-1,0,0}}, {{1,0,0}}, {{0,1,0}}};
    neutral.indices = {0, 1, 2};
    calculate_normals(neutral);
    auto shape = neutral;
    shape.vertices[2].position.z = .25f;
    calculate_normals(shape);
    auto morph = extract_delta(neutral, shape, "JawOpen", .5f);
    morph.category = "FacsExpression";
    const auto bytes = encode_cydna_morphs(neutral, std::span(&morph, 1), "Head", 0);
    cydna::ArchetypePack pack;
    if (cydna::failed(cydna::decodeArchetypePack(
        {reinterpret_cast<const cysokl::u8*>(bytes.data()), bytes.size()}, pack))) return 1;
    if (pack.findMorph(cydna::hashName("JawOpen"), cydna::MorphCategory::FacsExpression) != 0 ||
        pack.baseMesh.vertexParts[0] != cydna::CanonicalPart::Head ||
        pack.baseMesh.indices != std::vector<cysokl::u32>{0, 2, 1}) return 2;
    std::vector<cysokl::u8> encoded;
    if (cydna::failed(cydna::encodeArchetypePack(pack, encoded)) || encoded.size() != bytes.size() ||
        std::memcmp(encoded.data(), bytes.data(), bytes.size())) return 3;
    std::array<cyskalyr::Vec3, 3> positions, normals;
    if (cydna::failed(cydna::evaluateMorphsCpu(pack, std::array{1.f}, positions, normals))) return 4;
    if (positions[2].y != -100.f || positions[2].z != 25.f ||
        std::abs(normals[2].y + shape.vertices[2].normal.y) > 1e-6f) return 5;
    return 0;
}
