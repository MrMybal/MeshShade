// SPDX-License-Identifier: GPL-3.0-or-later
#include "pbr_maps.slang"
#include "lights.slang"
#include "material_layers.slang"
#ifndef MS_HARDWARE_RAY_QUERY
#define MS_HARDWARE_RAY_QUERY 0
#endif
#ifndef MS_ACCUMULATE
#define MS_ACCUMULATE 0
#endif

struct View {
    float4x4 worldFromClip;
    float4 eyeAndNodeCount;
    float4 viewportSize;
    float4 unused;
    float4 extra;
};

struct Node { float4 low; float4 high; };
struct Triangle {
    float4 a; float4 b; float4 c; float4 color; float4 uvAB; float4 uvC;
    float4 normalA; float4 normalB; float4 normalC;
};
struct Ray { float3 origin; float3 direction; };
struct Hit {
    float distance;
    float3 normal;
    float3 surfaceNormal;
    float3 color;
    float roughness;
    float metallic;
    float occlusion;
    float3 emission;
};

[[vk::push_constant]] ConstantBuffer<View> view;
[[vk::binding(0, 0)]] StructuredBuffer<Node> nodes;
[[vk::binding(1, 0)]] StructuredBuffer<Triangle> triangles;
#if MS_HARDWARE_RAY_QUERY
[[vk::binding(4, 0)]] RaytracingAccelerationStructure acceleration;
#endif
#if MS_ACCUMULATE
[[vk::binding(6, 0)]] RWStructuredBuffer<float4> history;
#endif

struct Raster {
    float4 clip : SV_Position;
    [[vk::location(0)]] float2 ndc : TEXCOORD0;
};

[shader("vertex")]
Raster vertexMain(uint index : SV_VertexID) {
    Raster out;
    out.ndc = float2((index << 1) & 2, index & 2) * 2.0 - 1.0;
    out.clip = float4(out.ndc, 0.0, 1.0);
    return out;
}

bool slab(Node node, Ray ray, float3 inverse, float nearest) {
    float3 a = (node.low.xyz - ray.origin) * inverse;
    float3 b = (node.high.xyz - ray.origin) * inverse;
    float3 low = min(a, b);
    float3 high = max(a, b);
    float enter = max(max(low.x, low.y), max(low.z, 0.0));
    float exit = min(min(high.x, high.y), high.z);
    return enter <= exit && enter <= nearest;
}

bool triangleHit(Triangle tri, Ray ray, inout Hit hit, bool material = true) {
    float3 u = tri.b.xyz - tri.a.xyz;
    float3 v = tri.c.xyz - tri.a.xyz;
    float3 p = cross(ray.direction, v);
    float d = dot(u, p);
    if (abs(d) < 0.0000001) return false;
    float3 from = ray.origin - tri.a.xyz;
    float baryU = dot(from, p) / d;
    if (baryU < 0.0 || baryU > 1.0) return false;
    float3 q = cross(from, u);
    float baryV = dot(ray.direction, q) / d;
    if (baryV < 0.0 || baryU + baryV > 1.0) return false;
    float distance = dot(v, q) / d;
    if (distance < 0.0001 || distance >= hit.distance) return false;
    hit.distance = distance;
    if (!material) return true;
    hit.surfaceNormal = normalize(cross(u, v)) * (d > 0 ? 1.0 : -1.0);
    float3 smooth = tri.normalA.xyz * (1.0 - baryU - baryV) + tri.normalB.xyz * baryU + tri.normalC.xyz * baryV;
    hit.normal = dot(smooth, smooth) > 0.0001 ? normalize(smooth) : hit.surfaceNormal;
    if (dot(hit.normal, hit.surfaceNormal) < 0.0) hit.normal = -hit.normal;
    hit.color = tri.color.rgb;
    hit.roughness = tri.a.w;
    hit.metallic = tri.b.w;
    hit.occlusion = 1.0;
    hit.emission = float3(0.0);
    float2 uv = tri.uvAB.xy + (tri.uvAB.zw - tri.uvAB.xy) * baryU + (tri.uvC.xy - tri.uvAB.xy) * baryV;
    float3 offset = float3(tri.normalA.w, tri.normalB.w, tri.normalC.w);
    const float3 outward = dot(smooth, smooth) > 0.0001 ? normalize(smooth) :
                                                       hit.surfaceNormal * (d > 0 ? 1.0 : -1.0);
    smartMaterial(int(tri.color.w), int(tri.c.w), uv, ray.origin + ray.direction * distance - offset,
                  outward, hit.color, hit.roughness, hit.metallic);
    if (tri.c.w >= 0) {
        int layer = int(tri.c.w);
        hit.color *= pow(mapSample(uv, layer), 2.2);
        float3 orm = mapSample(uv, layer + 2);
        hit.roughness *= orm.g;
        hit.metallic *= orm.b;
        hit.occlusion = orm.r;
        hit.emission = pow(mapSample(uv, layer + 3), 2.2);
        hit.normal = mappedNormal(hit.normal, u, v, tri.uvAB.zw - tri.uvAB.xy,
                                  tri.uvC.xy - tri.uvAB.xy, mapSample(uv, layer + 1) * 2.0 - 1.0);
    }
    return true;
}

bool trace(Ray ray, bool anyHit, out Hit hit, float limit = 10000.0) {
    hit.distance = limit;
    hit.normal = float3(0, 0, 1);
    hit.surfaceNormal = hit.normal;
    hit.color = float3(0.20, 0.23, 0.27);
    hit.roughness = 0.83;
    hit.metallic = 0.0;
    hit.occlusion = 1.0;
    hit.emission = float3(0.0);
    if (ray.direction.z < -0.00001) {
        float z = (-0.004 - ray.origin.z) / ray.direction.z;
        if (z > 0.0001 && z < hit.distance) {
            if (anyHit) return true;
            hit.distance = z;
        }
    }
#if MS_HARDWARE_RAY_QUERY
    RayDesc desc;
    desc.Origin = ray.origin;
    desc.Direction = ray.direction;
    desc.TMin = 0.0001;
    desc.TMax = hit.distance;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(acceleration, anyHit ? RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH : RAY_FLAG_NONE, 255, desc);
    while (query.Proceed()) {}
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
        if (anyHit) return true;
        triangleHit(triangles[query.CommittedPrimitiveIndex()], ray, hit);
    }
#else
    float3 inverse = ((step(0.0, ray.direction) * 2.0) - 1.0) / max(abs(ray.direction), 0.0000001);
    uint index = 0;
    uint count = uint(view.eyeAndNodeCount.w);
    while (index < count) {
        Node node = nodes[index];
        if (!slab(node, ray, inverse, hit.distance)) {
            index = uint(node.low.w);
            continue;
        }
        uint leaf = uint(node.high.w);
        for (uint i = 0; i < (leaf & 7); ++i) {
            bool found = triangleHit(triangles[(leaf >> 3) + i], ray, hit, !anyHit);
            if (anyHit && found) return true;
        }
        ++index;
    }
#endif
    return hit.distance < limit;
}

float random(inout uint state) {
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return float(((word >> 22u) ^ word) & 0x00ffffffu) / 16777216.0;
}

float3 hemisphere(float3 n, inout uint state) {
    float u = random(state);
    float angle = 6.2831853 * random(state);
    float3 a = normalize(cross(abs(n.z) < 0.92 ? float3(0, 0, 1) : float3(0, 1, 0), n));
    float3 b = cross(n, a);
    return sqrt(u) * (cos(angle) * a + sin(angle) * b) + sqrt(1.0 - u) * n;
}

float3 radiance(Ray ray, inout uint state) {
    float3 result = float3(0.0);
    float3 throughput = float3(1.0);
    for (int bounce = 0; bounce < 3; ++bounce) {
        Hit hit;
        if (!trace(ray, false, hit)) {
            float vertical = smoothstep(0.0, 0.9, ray.direction.z);
            result += throughput * lighting[0].y * lerp(float3(0.18, 0.23, 0.31), float3(0.40, 0.48, 0.57), vertical);
            break;
        }
        float3 point = ray.origin + hit.distance * ray.direction + hit.surfaceNormal * 0.0004;
        result += throughput * hit.emission;
        for (uint i = 0; i < uint(lighting[0].x); ++i) {
            Light light = readLight(i);
            if (light.kind == 3) {
                const float3 facing = normalize(point - light.location);
                light.location += hemisphere(facing, state) * light.radius;
            }
            float range, falloff;
            float3 direction = incident(light, point, range, falloff);
            float cosine = dot(hit.normal, direction);
            if (cosine > 0.0 && dot(hit.surfaceNormal, direction) > 0.0) {
                Hit shadow;
                if (!trace(Ray(point, direction), true, shadow, max(0.0001, range - 0.0005)))
                    result += throughput * hit.color * (1.0 - 0.8 * hit.metallic) *
                              light.color * (light.strength * cosine * falloff);
            }
        }
        float3 diffuse = hemisphere(hit.normal, state);
        float3 reflected = reflect(ray.direction, hit.normal);
        bool metal = random(state) < hit.metallic;
        float3 next = metal ? normalize(lerp(reflected, diffuse, hit.roughness * hit.roughness)) : diffuse;
        if (dot(next, hit.surfaceNormal) < 0.0) next = reflect(next, hit.surfaceNormal);
        ray = Ray(point, next);
        throughput *= hit.color * hit.occlusion;
    }
    return result;
}

[shader("fragment")]
float4 fragmentMain(Raster input) : SV_Target {
    uint state = uint(input.clip.x) * 2891336453u + uint(input.clip.y) * 747796405u + 2029u;
    float3 color = float3(0.0);
#if MS_ACCUMULATE
    uint samples = uint(view.extra.y);
    uint previous = uint(view.extra.z);
    uint2 extent = uint2(view.viewportSize.xy);
    uint2 pixel = uint2(clamp(input.clip.xy - view.viewportSize.zw, float2(0.0), float2(extent - 1)));
    uint index = pixel.y * extent.x + pixel.x;
    state += previous * 2941331839u;
    if (samples == 0)
        return float4(pow(saturate(history[index].rgb), 1.0 / 2.2), 1.0);
#else
    uint samples = max(1, uint(view.extra.y));
#endif
    for (uint sample = 0; sample < samples; ++sample) {
        float2 jitter = (float2(random(state), random(state)) - 0.5) * 2.0 / view.viewportSize.xy;
        float4 far = mul(view.worldFromClip, float4(input.ndc + jitter, 1.0, 1.0));
        float3 eye = view.eyeAndNodeCount.xyz;
        color += radiance(Ray(eye, normalize(far.xyz / far.w - eye)), state);
    }
#if MS_ACCUMULATE
    if (previous > 0) color += history[index].rgb * float(previous);
    color /= float(samples + previous);
    history[index] = float4(color, 1.0);
#else
    color /= float(samples);
#endif
    return float4(pow(saturate(color), 1.0 / 2.2), 1.0);
}
