// SPDX-License-Identifier: GPL-3.0-or-later
[[vk::binding(5, 0)]] StructuredBuffer<float4> lighting;

struct Light {
    float3 location;
    int kind;
    float3 color;
    float strength;
    float radius;
};

Light readLight(uint slot) {
    uint first = 1 + slot * 3;
    float4 position = lighting[first];
    float4 color = lighting[first + 1];
    return Light(position.xyz, int(position.w), color.xyz, color.w, lighting[first + 2].x);
}

float3 incident(Light light, float3 point, out float range, out float falloff) {
    if (light.kind == 1) {
        range = 10000.0;
        falloff = 1.0;
        return normalize(light.location);
    }
    float3 offset = light.location - point;
    range = max(length(offset), 0.001);
    falloff = 1.0 / max(range * range, max(0.01, light.radius * light.radius));
    return offset / range;
}
