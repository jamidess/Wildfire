// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_native
{
inline const char* nativeProjectorShadowVisibilityShader()
{
    return R"(
cbuffer Parameters:register(b0) {
    row_major float4x4 inverseProjection;
    row_major float4x4 shadowMatrix0,shadowMatrix1;
    float4 shadowClip;
    float4 screenConfig; // receiver width,height,selected slot,slot enabled
    float4 shadowConfig; // map width,height,spot bias,spot offset
    float4 options; // replace shadows,penumbra,HDR light target,final pass
    float4 blurConfig; // delta.xy,dist_factor,kern_scale
    float4 kernel[4];
    float4 textureWraps; // depth U/V, light U/V: Clamp=0, Repeat=1, Mirror=2
    float4 textureFilters; // depth Linear=1, Point=0
};
Texture2D<float> depthMap:register(t0);
Texture2D<float4> normalMap:register(t1);
Texture2D<float> shadowMap0:register(t2);
Texture2D<float> shadowMap1:register(t3);
Texture2D<float> lightMap:register(t4);
SamplerComparisonState shadowSampler:register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 p=float2((id<<1)&2,id&2); return float4(p*float2(2,-2)+float2(-1,1),0,1);
}
int addressPixel(float pixel,float extent,float wrap) {
    if(wrap<.5) return int(clamp(pixel,0,extent-1));
    float period=wrap<1.5?extent:2*extent;
    pixel-=floor(pixel/period)*period;
    if(wrap>1.5 && pixel>=extent) pixel=period-1-pixel;
    return int(clamp(pixel,0,extent-1));
}
int2 addressedPixel(float2 pixel,float2 wraps) {
    int x=addressPixel(pixel.x,screenConfig.x,wraps.x);
    int y=addressPixel(pixel.y,screenConfig.y,wraps.y);
    return int2(x,int(screenConfig.y)-1-y);
}
int2 screenPixel(float2 uv,float2 wraps) {
    return addressedPixel(floor(uv*screenConfig.xy),wraps);
}
float getDepth(float2 uv) {
    if(textureFilters.x<.5) return depthMap.Load(int3(screenPixel(uv,textureWraps.xy),0));
    float2 texel=uv*screenConfig.xy-.5,base=floor(texel),weight=texel-base;
    float a=depthMap.Load(int3(addressedPixel(base,textureWraps.xy),0));
    float b=depthMap.Load(int3(addressedPixel(base+float2(1,0),textureWraps.xy),0));
    float c=depthMap.Load(int3(addressedPixel(base+float2(0,1),textureWraps.xy),0));
    float d=depthMap.Load(int3(addressedPixel(base+float2(1,1),textureWraps.xy),0));
    return lerp(lerp(a,b,weight.x),lerp(c,d,weight.x),weight.y);
}
float3 getPosition(float2 uv) {
    float4 eye=mul(float4(uv*2-1,getDepth(uv),1),inverseProjection);
    return eye.xyz/eye.w;
}
float3 getNormal(float2 uv) {
    float2 f=normalMap.Load(int3(screenPixel(uv,float2(0,0)),0)).xy*4-2;
    float square=dot(f,f); return float3(f*sqrt(1-square/4),1-square/2);
}
float getLight(float2 uv) { return lightMap.Load(int3(screenPixel(uv,textureWraps.zw),0)); }
static const float2 poisson[16]={
    float2(-.94201624,-.39906216),float2(.94558609,-.76890725),
    float2(-.09418410,-.92938870),float2(.34495938,.29387760),
    float2(-.91588581,.45771432),float2(-.81544232,-.87912464),
    float2(-.38277543,.27676845),float2(.97484398,.75648379),
    float2(.44323325,-.97511554),float2(.53742981,-.47373420),
    float2(-.26496911,-.41893023),float2(.79197514,.19090188),
    float2(-.24188840,.99706507),float2(-.81409955,.91437590),
    float2(.19984126,.78641367),float2(.14383161,-.14100790)};
float compareShadow(float2 glUv,float reference) {
    // GL normalized D24 clamps its comparison reference. Native D32 does not
    // impose that fixed-depth rule, so retain it explicitly at this boundary.
    float2 nativeUv=float2(glUv.x,1-glUv.y);
    return screenConfig.z<.5?shadowMap0.SampleCmpLevelZero(shadowSampler,nativeUv,saturate(reference)):
        shadowMap1.SampleCmpLevelZero(shadowSampler,nativeUv,saturate(reference));
}
float pcfSpotShadow(float4 stc,float2 jitterPosition) {
    stc.xyz/=stc.w; stc.z+=shadowConfig.z*.8;
    if(options.x>.5) {
        float2 radius=1.25*clamp(options.y,.2,2)/shadowConfig.xy;
        float angle=frac(52.9829189*frac(dot(jitterPosition*screenConfig.xy,float2(.06711056,.00583715))))*6.2831853;
        float sine,cosine; sincos(angle,sine,cosine); float sum=0;
        [unroll] for(uint tap=0;tap<16;++tap) {
            float2 offset=float2(cosine*poisson[tap].x-sine*poisson[tap].y,
                sine*poisson[tap].x+cosine*poisson[tap].y)*radius;
            sum+=compareShadow(stc.xy+offset,stc.z);
        }
        return sum*(1.0/16);
    }
    stc.x=floor(shadowConfig.x*stc.x+frac(jitterPosition.y*.666666666))/shadowConfig.x;
    float2 offset=float2(1,1.5)/shadowConfig.xy;
    float sum=compareShadow(stc.xy,stc.z);
    sum+=compareShadow(stc.xy+float2(2*offset.x,offset.y),stc.z);
    sum+=compareShadow(stc.xy+float2(offset.x,-offset.y),stc.z);
    sum+=compareShadow(stc.xy+float2(-offset.x,offset.y),stc.z);
    sum+=compareShadow(stc.xy+float2(-2*offset.x,-offset.y),stc.z);
    return sum*.2;
}
float spotVisibility(float3 eye,float3 normal) {
    float3 position=eye+normal*shadowConfig.w;
    if(position.z<=-shadowClip.w) return 1;
    float4 source=float4(position,1);
    float4 nearSplit=-.75*shadowClip,farSplit=-1.25*shadowClip;
    float weight=1-max(position.z-farSplit.z,0)/(nearSplit.z-farSplit.z);
    float4 projected=screenConfig.z<.5?mul(shadowMatrix0,source):mul(shadowMatrix1,source);
    // This is deliberately eye-space XY: the unchanged stock caller passes
    // spos.xy to pcfSpotShadow, despite that function's pos_screen name.
    float visibility=pcfSpotShadow(projected,position.xy)*weight;
    visibility+=max((position.z+shadowClip.z)/(shadowClip.z-shadowClip.w)*2-1,0);
    return visibility/weight;
}
float storeFinal(float value) {
    if(options.w>.5) return options.z>.5?f16tof32(f32tof16(value)):
        floor(saturate(value)*255+.5)/255;
    return value;
}
float rawPs(float4 pixel:SV_Position):SV_Target {
    if(screenConfig.w<.5 || depthMap.Load(int3(int2(pixel.xy),0))>=1) return 1;
    float2 uv=float2(pixel.x/screenConfig.x,1-pixel.y/screenConfig.y);
    return storeFinal(saturate(spotVisibility(getPosition(uv),getNormal(uv))));
}
float blurPs(float4 pixel:SV_Position):SV_Target {
    float2 uv=float2(pixel.x/screenConfig.x,1-pixel.y/screenConfig.y);
    float centre=getLight(uv);
    // The cleared opaque bank has no encoded normal. Stock background normal
    // rejects every point-plane neighbour; keep its neutral centre unchanged.
    if(depthMap.Load(int3(int2(pixel.xy),0))>=1) return storeFinal(centre);
    float3 normal=getNormal(uv),position=getPosition(uv);
    float2 delta=blurConfig.w*blurConfig.xy/(1+normal.xy*normal.xy);
    delta/=max(-position.z*blurConfig.z,1);
    float weight=kernel[0].x,result=weight*centre;
    float tolerance=position.z*position.z*.00005;
    float2 coordinates=uv*screenConfig.xy;
    float jitter=.5*(coordinates.x+coordinates.y); jitter=frac(jitter)*2;
    coordinates+=(jitter-.5)*kernel[1].z*delta*.5;
    float3 taps[7]; taps[0]=kernel[0].xyz; taps[2]=kernel[1].xyz;
    taps[4]=kernel[2].xyz; taps[6]=kernel[3].xyz;
    taps[1]=(taps[0]+taps[2])*.5; taps[3]=(taps[2]+taps[4])*.5; taps[5]=(taps[4]+taps[6])*.5;
    [unroll] for(uint side=0;side<2;++side) {
        [unroll] for(uint index=1;index<7;++index) {
            float2 sampleUv=(coordinates+taps[index].z*delta*2*(side==0?1:-1))/screenConfig.xy;
            float difference=dot(normal,getPosition(sampleUv)-position);
            if(difference*difference<=tolerance) {
                result+=getLight(sampleUv)*taps[index].x; weight+=taps[index].x;
            }
        }
    }
    return storeFinal(max(result/weight,0));
}
)";
}
}
