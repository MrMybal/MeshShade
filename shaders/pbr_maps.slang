// SPDX-License-Identifier: GPL-3.0-or-later
[[vk::binding(2, 0)]] Texture2DArray<float4> pbrMaps;
[[vk::binding(3, 0)]] SamplerState pbrSampler;

// UV change across one pixel. Path tracing leaves it at zero: its samples already filter level 0.
static float2 mapGradientX = float2(0.0);
static float2 mapGradientY = float2(0.0);

float4 mapRect(float2 uv, float4 rect, float3 page) {
    float2 pixel = frac(float2(uv.x, 1.0 - uv.y)) * rect.zw;
    if (all(rect.zw == 1.0)) return pbrMaps.Load(int4(int2(rect.xy), int(page.x), 0));
    if (all(pixel >= 0.5) && all(pixel <= rect.zw - 0.5))
        return pbrMaps.SampleLevel(pbrSampler, float3((rect.xy + pixel) * page.yz, page.x), 0.0);

    // Wrap only at this image's edges, never into an adjacent atlas rectangle.
    float2 p = pixel - 0.5;
    int2 size = int2(rect.zw);
    int2 base = int2(floor(p)) + size;
    int2 a = int2(rect.xy) + base % size;
    int2 b = int2(rect.xy) + (base + 1) % size;
    int2 slice = int2(int(page.x), 0);
    float4 top = lerp(pbrMaps.Load(int4(a, slice)), pbrMaps.Load(int4(b.x, a.y, slice)), frac(p.x));
    float4 bottom = lerp(pbrMaps.Load(int4(a.x, b.y, slice)), pbrMaps.Load(int4(b, slice)), frac(p.x));
    return lerp(top, bottom, frac(p.y));
}

// Smaller levels are separate rectangles, stacked in a column to the right of the full image.
float4 levelRect(float4 rect, int level) {
    if (level == 0) return rect;
    int2 size = int2(rect.zw);
    int y = 0;
    for (int i = 1; i < level; ++i) y += max(1, size.y >> i);
    return float4(rect.x + rect.z, rect.y + float(y), float2(max(int2(1), size >> level)));
}

// tile is the repetition of a detail map. Zero always reads the full resolution.
float4 mapSample4(float2 uv, int layer, float tile = 1.0) {
    int index = int(lighting[0].z) + 2 * layer;
    float4 rect = lighting[index];
    float4 page = lighting[index + 1];
    float2 dx = mapGradientX * rect.zw * tile, dy = mapGradientY * rect.zw * tile;
    float footprint = max(dot(dx, dx), dot(dy, dy));
    if (footprint <= 1.0 || page.w <= 1.0) return mapRect(uv, rect, page.xyz);
    float lod = min(0.5 * log2(footprint), page.w - 1.0);
    int level = int(lod);
    float4 fine = mapRect(uv, levelRect(rect, level), page.xyz);
    float blend = lod - float(level);
    return blend > 0.0 ? lerp(fine, mapRect(uv, levelRect(rect, level + 1), page.xyz), blend) : fine;
}

float3 mapSample(float2 uv, int layer, float tile = 1.0) {
    return mapSample4(uv, layer, tile).rgb;
}

// Only directions matter, so the test compares angles and stays valid at any zoom, texel or object size.
bool tangentFrame(float3 normal, float3 e1, float3 e2, float2 t1, float2 t2, out float3 tangent, out float3 bitangent) {
    tangent = bitangent = float3(0.0);
    float edges = max(length(e1), length(e2));
    float l1 = length(t1), l2 = length(t2);
    if (!(edges > 0.0 && l1 > 0.0 && l2 > 0.0)) return false;
    e1 /= edges * l1;
    e2 /= edges * l2;
    t1 /= l1;
    t2 /= l2;
    float determinant = t1.x * t2.y - t1.y * t2.x;
    if (!(abs(determinant) > 1e-6)) return false;
    float side = determinant < 0.0 ? -1.0 : 1.0;
    float3 along = (e1 * t2.y - e2 * t1.y) * side;
    float3 orthogonal = along - normal * dot(along, normal);
    float size = dot(orthogonal, orthogonal);
    if (!(size > 1e-10 * dot(along, along)) || size < 1e-30) return false;
    tangent = orthogonal / sqrt(size);
    bitangent = normalize(cross(normal, tangent));
    if (dot(bitangent, (e2 * t1.x - e1 * t2.x) * side) < 0.0) bitangent = -bitangent;
    return true;
}

float3 mappedNormal(float3 normal, float3 e1, float3 e2, float2 t1, float2 t2, float3 texel) {
    float3 tangent, bitangent;
    if (!tangentFrame(normal, e1, e2, t1, t2, tangent, bitangent)) return normal;
    return normalize(tangent * texel.x + bitangent * texel.y + normal * texel.z);
}

float heightAt(float2 uv, uint layer, uint unusedSampler) {
    return mapSample(uv, int(layer)).r;
}
#include "parallax.slang"

float2 parallaxUV(int material, int slot, float2 uv, float3 n, float3 viewDir,
                  float3 e1, float3 e2, float2 t1, float2 t2) {
    if (material < 0 || slot < 0) return uv;
    float3 controls = lighting[material - 1].xyz;
    if (controls.x <= 0.0) return uv;
    float3 t, b;
    if (!tangentFrame(n, e1, e2, t1, t2, t, b)) return uv;
    return reliefUV(uv, float3(dot(viewDir,t),dot(viewDir,b),dot(viewDir,n)), controls, uint(slot+8), 0);
}
