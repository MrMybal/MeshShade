// SPDX-License-Identifier: GPL-3.0-or-later
#include "shaderixel_masks.slang"

void smartMaterial(int offset, int textureSlot, float2 uv, float3 position, float3 normal,
                   inout float3 color, inout float roughness, inout float metallic) {
    if (offset < 0) return;
    if (lighting[offset].w < 0.0) return;
    float4 centerAndCount = lighting[offset];
    float4 bounds = lighting[offset + 1];
    float3 p = (position - centerAndCount.xyz) * bounds.w;
    p = float3(p.x, p.z, -p.y);
    normal = float3(normal.x, normal.z, -normal.y);
    float3 halfBounds = bounds.xzy * bounds.w;
    float4 maps = textureSlot < 0 ? float4(1, 0, 0, 1) : mapSample4(uv, textureSlot + 4, 0.0);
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

// Shared by raster and ray hits. Both masks are linear and the detail normal
// was converted from DirectX on import. Tile in texture space before wrapping.
void coatingMaterial(int offset, int slot, float vertexMask, float2 uv, inout float3 base, inout float roughness,
                     inout float metallic, inout float ao, inout float3 emission, inout float3 normalTS) {
    if (offset < 0) return;
    if (lighting[offset].w >= 0.0) return;
    float3 alloy = lighting[offset].xyz;
    float4 oxideGlow = lighting[offset + 1];
    float4 scaleWear = lighting[offset + 2];
    float4 dustDetail = lighting[offset + 3];
    float4 finish = lighting[offset + 4];
    float2 st = float2(uv.x, 1.0 - uv.y);
    // These masks are thresholded below. Averaged levels would erase distant chips.
    float3 patina = mapSample(st * float2(scaleWear.x, -scaleWear.x), slot + 5, 0.0);
    float3 deposit = mapSample(st * float2(scaleWear.y, -scaleWear.y), slot + 6, 0.0);
    float threshold = 0.945 - scaleWear.z * 0.69;
    float wear = max(smoothstep(threshold, threshold + 0.081, patina.r), patina.g * scaleWear.w);
    wear *= lerp(1.0, saturate(vertexMask), saturate(-lighting[offset].w - 1.0));
    float dust = smoothstep(0.326, 0.814, lerp(deposit.r, deposit.g, dustDetail.y)) * dustDetail.x;
    float grain = lerp(patina.b, deposit.b, 0.31);
    emission += base * oxideGlow.w;
    base = saturate(lerp(lerp(base, alloy, wear), oxideGlow.xyz, dust) * lerp(0.62, 1.38, grain));
    metallic = lerp(lerp(metallic, finish.x, wear), 0.021, dust);
    roughness = saturate(lerp(lerp(roughness, finish.y, wear), finish.z, dust) + (grain - 0.5) * finish.w);
    ao *= lerp(1.0, 0.78, dust);
    float3 detail = mapSample(st * float2(dustDetail.z, -dustDetail.z), slot + 7, dustDetail.z) * 2.0 - 1.0;
    normalTS.xy += detail.xy * dustDetail.w;
    normalTS.z *= max(0.001, lerp(1.0, detail.z, dustDetail.w));
}
