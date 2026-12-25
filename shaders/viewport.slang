// SPDX-License-Identifier: GPL-3.0-or-later
#include "lights.slang"
#include "pbr_maps.slang"
#include "pbr_lighting.slang"
#include "material_layers.slang"

struct View {
    float4x4 clipFromWorld;
    float4 offsetAndMode;
    float4 colorAndRoughness;
    float4 eyeAndMetallic;
    float4 extra;
};

[[vk::push_constant]] ConstantBuffer<View> view;

struct VertexIn {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
    [[vk::location(3)]] float mask : TEXCOORD1;
    [[vk::location(4)]] float wear : TEXCOORD2;
    [[vk::location(5)]] float4 offset : TEXCOORD3;
    [[vk::location(6)]] float4 axisX : TEXCOORD4;
    [[vk::location(7)]] float4 axisY : TEXCOORD5;
    [[vk::location(8)]] float4 axisZ : TEXCOORD6;
};

struct Surface {
    float4 clip : SV_Position;
    [[vk::location(0)]] float3 world : TEXCOORD0;
    [[vk::location(1)]] float3 normal : TEXCOORD1;
    [[vk::location(2)]] float2 uv : TEXCOORD2;
    [[vk::location(3)]] float mask : TEXCOORD3;
    [[vk::location(4)]] float wear : TEXCOORD4;
    [[vk::location(5)]] float3 localPosition : TEXCOORD5;
};

[shader("vertex")]
Surface vertexMain(VertexIn input) {
    Surface output;
    float3 scale = float3(input.axisX.w,input.axisY.w,input.axisZ.w);
    float3 p = input.position * scale;
    output.localPosition = input.axisX.xyz*p.x + input.axisY.xyz*p.y + input.axisZ.xyz*p.z;
    output.world = output.localPosition + input.offset.xyz;
    output.clip = mul(view.clipFromWorld, float4(output.world, 1.0));
    float3 n = input.normal / scale;
    output.normal = normalize(input.axisX.xyz*n.x + input.axisY.xyz*n.y + input.axisZ.xyz*n.z);
    output.uv = input.uv;
    output.mask = input.mask;
    output.wear = input.wear;
    return output;
}

float gridLine(float2 xy) {
    float2 delta = abs(frac(xy - 0.5) - 0.5) / max(fwidth(xy), 0.0001);
    return 1.0 - min(min(delta.x, delta.y), 1.0);
}

[shader("fragment")]
float4 fragmentMain(Surface surface) : SV_Target {
    float3 eye = view.eyeAndMetallic.xyz;
    if (view.offsetAndMode.w == 2.0) {
        float2 xy = surface.world.xy;
        float dist = length(surface.world - eye);
        float minor = gridLine(xy * 2.0) * 0.022 * (1.0 - smoothstep(3.0, 16.0, dist));
        float major = gridLine(xy * 0.5) * 0.045;
        float3 backdrop = float3(0.094, 0.099, 0.101);
        float3 grid = backdrop + max(minor, major);
        float2 axes = 1.0 - smoothstep(0.0, fwidth(xy) * 1.5, abs(xy));
        grid = lerp(grid, float3(0.30, 0.16, 0.13), axes.y * 0.46);
        grid = lerp(grid, float3(0.14, 0.26, 0.17), axes.x * 0.46);
        return float4(lerp(grid, backdrop, smoothstep(9.0, 34.0, dist)), 1.0);
    }

    float3 n = normalize(surface.normal);
    if (view.offsetAndMode.w == 3.0) {
        float weight = saturate(surface.mask);
        float3 cold = lerp(float3(0.08, 0.16, 0.39), float3(0.06, 0.80, 0.67), min(weight * 2.0, 1.0));
        float3 hot = lerp(cold, float3(1.0, 0.29, 0.05), saturate(weight * 2.0 - 1.0));
        return float4(hot * (0.81 + 0.19 * abs(n.z)), 1.0);
    }
    float3 v = normalize(eye - surface.world);
    // Shade the side that faces the camera, as path tracing does, whatever the winding or custom normals.
    const float3 authored = n;
    float3 face = cross(ddx(surface.world), ddy(surface.world));
    if (dot(face, v) < 0.0) face = -face;
    if (dot(n, face) < 0.0) n = -n;
    mapGradientX = ddx(surface.uv);
    mapGradientY = ddy(surface.uv);
    float roughness = view.colorAndRoughness.w;
    float metallic = view.eyeAndMetallic.w;
    float3 base = view.colorAndRoughness.rgb;
    float opacity = view.extra.z > 0.0 ? view.extra.z - 1.0 : 1.0;
    float ao = 1.0;
    float3 emission = float3(0.0);
    float2 uv = parallaxUV(int(view.extra.y), int(view.extra.x), surface.uv, n, v,
                           ddx(surface.world), ddy(surface.world), ddx(surface.uv), ddy(surface.uv));
    smartMaterial(int(view.extra.y), int(view.extra.x), uv, surface.localPosition,
                  authored, base, roughness, metallic);
    if (view.extra.x >= 0.0) {
        int layer = int(view.extra.x);
        float4 texel = mapSample4(uv, layer);
        if (view.extra.z > 0.0) opacity *= texel.a;
        base *= decodeSRGB(texel.rgb);
        float3 orm = mapSample(uv, layer + 2);
        ao = orm.r;
        roughness *= orm.g;
        metallic *= orm.b;
        emission = decodeSRGB(mapSample(uv, layer + 3));
        float3 normalTS = mapSample(uv, layer + 1) * 2.0 - 1.0;
        int offset = int(view.extra.y);
        float2 dx = ddx(surface.uv), dy = ddy(surface.uv);
        if (offset >= 0) {
            if (lighting[offset].w < 0.0) {
                // Filter the thresholded finish, not just the input masks. Four
                // rotated sub-pixel samples keep distant chips from sparkling.
                const float2 taps[4] = {float2(-.375, .125), float2(.125, .375),
                                       float2(.375, -.125), float2(-.125, -.375)};
                float3 colorSum = 0, normalSum = 0, emissionSum = 0, ormSum = 0;
                for (int i = 0; i < 4; ++i) {
                    float3 c = base, t = normalTS, e = emission;
                    float a = ao, r = roughness, m = metallic;
                    coatingMaterial(offset, layer, surface.wear, uv + taps[i].x * dx + taps[i].y * dy, c, r, m, a, e, t);
                    colorSum += c;
                    normalSum += t;
                    emissionSum += e;
                    ormSum += float3(a, r, m);
                }
                base = colorSum * .25;
                normalTS = normalSum * .25;
                emission = emissionSum * .25;
                ao = ormSum.x * .25;
                roughness = ormSum.y * .25;
                metallic = ormSum.z * .25;
            }
        }
        n = mappedNormal(n, ddx(surface.world), ddy(surface.world), ddx(surface.uv),
                         ddy(surface.uv), normalTS);
    }
    float rim = pow(1.0 - saturate(dot(n, v)), 3.0);
    float3 result = indirectPBR(n, v, base, metallic, roughness) * ao + emission;
    for (uint i = 0; i < uint(lighting[0].x); ++i) {
        Light light = readLight(i);
        float range, falloff;
        float3 l = incident(light, surface.world, range, falloff);
        float radius = light.kind == 3 ? light.radius / max(range, 0.01) : 0.0;
        result += light.color * light.strength * falloff * directPBR(n, v, l, base, metallic, roughness, radius);
    }
    result = displayColor(result);
    if (view.offsetAndMode.w == 1.0)
        result = lerp(result, float3(0.90, 0.69, 0.44), rim * 0.2);
    uint3 zone = uint3(view.extra.w) >> uint3(16, 8, 0) & 255;
    float3 maskColor = view.extra.w > 0.0 ? float3(zone) / 255.0 : float3(0.18, 0.38, 0.73);
    result = lerp(result, maskColor, surface.mask * 0.68);
    return float4(result, opacity);
}
