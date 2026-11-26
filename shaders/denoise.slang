// SPDX-License-Identifier: GPL-3.0-or-later

struct Parameters { uint2 extent; };
[[vk::push_constant]] ConstantBuffer<Parameters> parameters;
[[vk::binding(0, 0)]] Texture2D<float4> image;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 dispatch : SV_DispatchThreadID) {
    uint2 extent = parameters.extent;
    if (any(dispatch.xy >= extent)) return;
    int2 pixel = int2(dispatch.xy);
    float3 center = image.Load(int3(pixel, 0)).rgb;
    float3 sum = 0;
    float weightSum = 0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            int2 neighbor = clamp(pixel + int2(x, y), int2(0, 0), int2(extent) - 1);
            float3 color = image.Load(int3(neighbor, 0)).rgb;
            float3 delta = color - center;
            float weight = exp2(-0.32 * float(x * x + y * y) - 42.0 * dot(delta, delta));
            sum += color * weight;
            weightSum += weight;
        }
    }
    uint3 rgb = uint3(round(saturate(sum / weightSum) * 255.0));
    output[dispatch.y * extent.x + dispatch.x] = rgb.r | (rgb.g << 8) | (rgb.b << 16) | 0xff000000u;
}
