// SPDX-License-Identifier: GPL-3.0-or-later
[[vk::binding(2, 0)]] Texture2DArray<float4> pbrMaps;
[[vk::binding(3, 0)]] SamplerState pbrSampler;

float4 mapSample4(float2 uv, int layer) {
    return pbrMaps.SampleLevel(pbrSampler, float3(uv.x, 1.0 - uv.y, float(layer)), 0.0);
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
