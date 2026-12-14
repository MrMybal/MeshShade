// SPDX-License-Identifier: GPL-3.0-or-later
// Both backends supply heightAt() in the same UV convention as their tangent frame.
// Trace the displacement below the upper envelope and interpolate the first crossing.
float2 reliefUV(float2 uv, float3 viewTS, float3 settings, uint heightIndex, uint samplerIndex) {
    if (settings.x <= 0.0 || viewTS.z <= 0.0) return uv;
    int count = int(ceil(lerp(settings.z, settings.y, saturate(viewTS.z))));
    float dz = 1.0 / max(1, count);
    float2 stepUV = viewTS.xy * (settings.x * dz / max(0.12, viewTS.z));
    float diff = 1.0 - heightAt(uv, heightIndex, samplerIndex);
    for (int i = 1; i <= count && diff > 0.0; ++i) {
        float2 next = uv - stepUV;
        float delta = 1.0 - heightAt(next, heightIndex, samplerIndex) - i * dz;
        if (delta <= 0.0) return lerp(uv, next, saturate(diff / max(diff - delta, 1e-6)));
        uv = next;
        diff = delta;
    }
    return uv;
}
