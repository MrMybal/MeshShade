// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Shaderixel shaders/mesh_generator.slang, MrMybal, revision
// 391b0c71ddea4bc6aabaabddefe9b11fbdd43be5. See third_party/shaderixel/NOTICE.md.

float shaderixelHash(float3 p) {
    p = frac(p * 0.3183099 + 0.1) * 17.0;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float shaderixelNoise(float3 x) {
    float3 i = floor(x), f = frac(x);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(lerp(shaderixelHash(i), shaderixelHash(i + float3(1, 0, 0)), f.x),
                     lerp(shaderixelHash(i + float3(0, 1, 0)), shaderixelHash(i + float3(1, 1, 0)), f.x), f.y),
                lerp(lerp(shaderixelHash(i + float3(0, 0, 1)), shaderixelHash(i + float3(1, 0, 1)), f.x),
                     lerp(shaderixelHash(i + float3(0, 1, 1)), shaderixelHash(i + float3(1, 1, 1)), f.x), f.y), f.z);
}

float shaderixelFbm(float3 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 5; ++i) {
        s += shaderixelNoise(p) * a;
        p = p * 2.02 + 7.3;
        a *= 0.5;
    }
    return s / 0.97;
}

float shaderixelMask(int type, float3 pos, float3 n, float3 halfBounds, float3 direction,
                     float4 maps, float4 settings, float seed, bool invert) {
    const float noise = (type == 5 || settings.z > 0.0) ? shaderixelFbm(pos * settings.w + seed * 13.17) : 0.5;
    float base = 1.0;
    switch (type) {
    case 0: base = maps.g; break;
    case 1: base = max(maps.b, (1.0 - maps.r) * 0.8); break;
    case 2: base = saturate(dot(n, direction) * 0.5 + 0.5); base *= base; break;
    case 3: base = saturate(dot(pos, direction) / max(dot(halfBounds, abs(direction)), 1e-4) * 0.5 + 0.5); break;
    case 4: base = 1.0 - maps.r; break;
    case 5: base = noise; break;
    case 6: base = 1.0 - maps.a; break;
    case 11: base = saturate(0.5 + (maps.g - maps.b) * 0.5); break;
    case 12: base = max(maps.g, maps.b); break;
    }
    float t = 1.0 - settings.x;
    float w = 0.5 / max(settings.y, 0.5);
    float value = (type == 7 && settings.z <= 0.0) ? 1.0 :
        smoothstep(t - w, t + w, base + (noise - 0.5) * 2.0 * settings.z);
    return invert ? 1.0 - value : value;
}
