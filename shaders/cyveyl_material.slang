// SPDX-License-Identifier: GPL-3.0-or-later
#include "shaderixel_masks.slang"
float heightAt(float2 uv, uint layer, uint samplerIndex) {
    return gSampledTextures[NonUniformResourceIndex(layer)]
        .SampleLevel(gSamplers[NonUniformResourceIndex(samplerIndex)], uv, 0).r;
}
#include "parallax.slang"

// Each float is stored losslessly as four unfiltered UNORM bytes.
float msRead(uint image, int x, int row) {
    uint4 b = uint4(round(gSampledTextures[NonUniformResourceIndex(image)].Load(int3(x,row,0))*255.0));
    return asfloat(b.x | (b.y<<8) | (b.z<<16) | (b.w<<24));
}
float4 msRow(uint image,int row) {
    return float4(msRead(image,0,row),msRead(image,1,row),msRead(image,2,row),msRead(image,3,row));
}
ResolvedSurfaceMaterial msResolve(float3 position, GpuMaterial mat, float2 uv, float3 N,
                                  float3 T, float3 B, float mip, float3 V) {
    if (hostMaterialFromFlags(mat.surfaceFlags)==1u) {
        uint meta=uint(mat.thinFilmParams.x);
        float4 pom=msRow(meta,0);
        float4 config=msRow(meta,1);
        uv=reliefUV(uv,float3(dot(V,T),dot(V,B),dot(V,N)),pom.yzw,uint(pom.x),mat.samplerIndex);
        if (config.y>0.0) {
            float3 p=(position-mat.fuzzColorWeight.xyz).xzy*config.z;
            float3 bounds=msRow(meta,2).xyz;
            float4 maps=float4(1,0,0,1);
            if (config.x>=0.0) maps=gSampledTextures[NonUniformResourceIndex(uint(config.x))]
                .SampleLevel(gSamplers[NonUniformResourceIndex(mat.samplerIndex)],uv,0);
            const float3 dirs[6]={float3(0,1,0),float3(0,-1,0),float3(1,0,0),float3(-1,0,0),float3(0,0,1),float3(0,0,-1)};
            for (int j=0;j<int(config.y);++j) {
                int i=3+4*j;
                float4 paint=msRow(meta,i),mask=msRow(meta,i+1);
                float coverage=shaderixelMask(int(mask.y),p,N.xzy,bounds,dirs[int(mask.w)],
                    maps,msRow(meta,i+2),msRead(meta,0,i+3),mask.z>0);
                mat.baseColorWeight.rgb=lerp(mat.baseColorWeight.rgb,paint.xyz,coverage);
                mat.baseParams.xy=lerp(mat.baseParams.xy,float2(mask.x,paint.w),coverage);
            }
        }
        // The unused thin-film and fuzz slots only carry the host binding to this point.
        mat.thinFilmParams.x=400.0;
        mat.fuzzColorWeight.xyz=float3(1);
    }
    return resolveMaterialTexturesForView(mat,uv,N,T,B,mip,V);
}
