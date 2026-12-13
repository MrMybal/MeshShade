// SPDX-License-Identifier: GPL-3.0-or-later
// Lighting is linear. Only albedo and emissive maps have an sRGB transfer curve.
float3 decodeSRGB(float3 c) {
    return lerp(c / 12.92, pow((c + 0.055) / 1.055, 2.4), step(0.04045, c));
}

float3 displayColor(float3 linear) {
    float3 x = max(linear, 0.0);
    float3 c = saturate(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14));
    return lerp(c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055, step(0.0031308, c));
}

float3 schlick(float3 f0, float cosine) {
    float x = 1.0 - saturate(cosine);
    return f0 + (1.0 - f0) * (x * x * x * x * x);
}

float3 reflectance(float3 base, float metal) { return lerp(float3(0.04), base, metal); }
float alphaGGX(float roughness) { return max(0.0036, roughness * roughness); }
float smithRoot(float cosine, float a) { return sqrt(lerp(cosine * cosine, 1.0, a * a)); }

// Cook-Torrance with GGX and height-correlated Smith visibility, including N.L.
float3 directPBR(float3 n, float3 v, float3 l, float3 base, float metal, float roughness, float radius) {
    float nl = saturate(dot(n, l));
    float nv = max(dot(n, v), 0.0001);
    float3 sum = v + l;
    if (nl <= 0.0 || dot(sum, sum) < 1e-8) return float3(0.0);
    float3 h = normalize(sum);
    float nh = saturate(dot(n, h));
    float a = alphaGGX(roughness);
    a = min(1.0, sqrt(a * a + 0.25 * radius * radius));
    float d = (1.0 - nh * nh) + nh * nh * a * a;
    float distribution = (a * a) / (3.14159265 * d * d);
    float visibility = 0.5 / max(nl * smithRoot(nv, a) + nv * smithRoot(nl, a), 1e-7);
    float3 f = schlick(reflectance(base, metal), dot(h, v));
    return nl * ((1.0 - f) * (1.0 - metal) * base / 3.14159265 + f * distribution * visibility);
}

float panel(float3 direction, float3 axis, float width, float blur) {
    float spread = width + blur;
    return exp((dot(direction, normalize(axis)) - 1.0) / spread) * width / spread;
}

// The raster approximation broadens the studio lights as roughness increases.
float3 studio(float3 direction, float blur) {
    float sky = smoothstep(-0.15 - blur, 0.65 + blur, direction.z);
    float3 radiance = lerp(float3(0.11, 0.10, 0.095), float3(0.38, 0.45, 0.56), sky);
    radiance += float3(2.6, 2.35, 2.08) * panel(direction, float3(-0.9, 0.4, 0.6), 0.045, blur);
    radiance += float3(1.6, 1.88, 2.25) * panel(direction, float3(0.85, 0.3, 0.25), 0.022, blur);
    return radiance * lighting[0].y;
}

float3 diffuseWeight(float3 base, float metal, float nv) {
    return base * (1.0 - metal) * (1.0 - schlick(reflectance(base, metal), nv));
}

float3 indirectPBR(float3 n, float3 v, float3 base, float metal, float roughness) {
    float nv = saturate(dot(n, v));
    float3 f0 = reflectance(base, metal);
    float3 f = lerp(schlick(f0, nv), f0, roughness) * (1.0 - 0.58 * roughness * roughness);
    return diffuseWeight(base, metal, nv) * studio(n, 0.45) +
           f * studio(reflect(-v, n), roughness * roughness * 0.65);
}
