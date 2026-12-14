// SPDX-License-Identifier: GPL-3.0-or-later
[[vk::binding(2, 0)]] Texture2DArray<float4> pbrMaps;
[[vk::binding(3, 0)]] SamplerState pbrSampler;

float4 mapSample4(float2 uv, int layer) {
    int index = int(lighting[0].z) + 2 * layer;
    float4 rect = lighting[index];
    float3 page = lighting[index + 1].xyz;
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

float3 mapSample(float2 uv, int layer) {
    return mapSample4(uv, layer).rgb;
}

float3 mappedNormal(float3 normal, float3 e1, float3 e2, float2 t1, float2 t2, float3 texel) {
    float determinant = t1.x * t2.y - t1.y * t2.x;
    if (abs(determinant) < 0.0000001) return normal;
    float3 tangent = (e1 * t2.y - e2 * t1.y) / determinant;
    float3 orthogonal = tangent - normal * dot(tangent, normal);
    if (dot(orthogonal, orthogonal) < 0.0000001) return normal;
    tangent = normalize(orthogonal);
    float3 vDirection = (e2 * t1.x - e1 * t2.x) / determinant;
    float3 bitangent = normalize(cross(normal, tangent));
    if (dot(bitangent, vDirection) < 0.0) bitangent = -bitangent;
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
    float det = t1.x * t2.y - t1.y * t2.x;
    if (abs(det) < 1e-12) return uv;
    float3 t = (e1 * t2.y - e2 * t1.y) / det;
    t -= dot(t, n) * n;
    if (dot(t, t) < 1e-12) return uv;
    t = normalize(t);
    float3 b = normalize(cross(n,t));
    if (dot(b, (e2*t1.x-e1*t2.x)/det) < 0.0) b = -b;
    return reliefUV(uv, float3(dot(viewDir,t),dot(viewDir,b),dot(viewDir,n)), controls, uint(slot+8), 0);
}
