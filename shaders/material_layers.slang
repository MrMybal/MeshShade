// SPDX-License-Identifier: GPL-3.0-or-later
#include "shaderixel_masks.slang"

void smartMaterial(int offset, int textureSlot, float2 uv, float3 position, float3 normal,
                   inout float3 color, inout float roughness, inout float metallic) {
    if (offset < 0) return;
    float4 centerAndCount = lighting[offset];
    float4 bounds = lighting[offset + 1];
    float3 p = (position - centerAndCount.xyz) * bounds.w;
    p = float3(p.x, p.z, -p.y);
    normal = float3(normal.x, normal.z, -normal.y);
    float3 halfBounds = bounds.xzy * bounds.w;
    float4 maps = textureSlot < 0 ? float4(1, 0, 0, 1) : mapSample4(uv, textureSlot + 4);
    const float3 directions[6] = {
        float3(0, 1, 0), float3(0, -1, 0), float3(1, 0, 0),
        float3(-1, 0, 0), float3(0, 0, 1), float3(0, 0, -1)
    };
    for (int i = 0; i < int(centerAndCount.w); ++i) {
        int index = offset + 2 + 4 * i;
        float4 paint = lighting[index];
        float4 mask = lighting[index + 1];
        float coverage = shaderixelMask(int(mask.y), p, normal, halfBounds, directions[int(mask.w)],
                                        maps, lighting[index + 2], lighting[index + 3].x, mask.z > 0.0);
        color = lerp(color, paint.rgb, coverage);
        roughness = lerp(roughness, paint.w, coverage);
        metallic = lerp(metallic, mask.x, coverage);
    }
}
