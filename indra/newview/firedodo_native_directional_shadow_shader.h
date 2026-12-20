// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <string>

namespace firedodo_native
{
// Native translations of Linden Research's LGPL 2.1 shadowV/F,
// shadowAlphaMaskV/F, pbrShadowAlphaMaskV/F, avatarSkinV,
// avatarShadowV/F, avatarAlphaShadowV/F, avatarAlphaMaskShadowF and shadowUtil.glsl.
inline const char* nativeDirectionalShadowCasterShader()
{
    return R"(
cbuffer CasterConstants:register(b0) {
    row_major float4x4 clipTransform; row_major float4x4 modelView;
    float4 textureRow0; float4 textureRow1;
    float4 baseTransform0; float4 baseTransform1;
    float4 drawData; uint4 textureSwizzle; float4 polygonOffset;
};
Texture2D<float> baseMap:register(t0); SamplerState baseSampler:register(s0);
StructuredBuffer<float4> skinRows:register(t1);
StructuredBuffer<float4> avatarRows:register(t2);
struct VIn { float3 position:POSITION; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float2 uv:TEXCOORD0; float alpha:COLOR0;
    float2 avatarTarget:TEXCOORD1; };
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,109);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint lane=0;lane<4;++lane) {
        if(weights[lane]==0) continue;
        uint base=joints[lane]*3;
        row0+=skinRows[base]*weights[lane]; row1+=skinRows[base+1]*weights[lane];
        row2+=skinRows[base+2]*weights[lane];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
float4x4 avatarSkin(float packed) {
    // Authored terminal14 is an exact endpoint; no nonexistent row45 read.
    [branch] if(packed==14) return float4x4(avatarRows[14],avatarRows[29],avatarRows[44],float4(0,0,0,1));
    uint index=(uint)floor(packed); float weight=frac(packed);
    return float4x4(lerp(avatarRows[index],avatarRows[index+1],weight),
        lerp(avatarRows[index+15],avatarRows[index+16],weight),
        lerp(avatarRows[index+30],avatarRows[index+31],weight),float4(0,0,0,1));
}
float2 materialUv(float2 animated) {
    float2 uv=float2(animated.x,1-animated.y)*baseTransform0.xy;
    float c=cos(baseTransform0.z),s=sin(baseTransform0.z);
    uv=float2(c*uv.x+s*uv.y,-s*uv.x+c*uv.y)+baseTransform1.xy;
    return float2(uv.x,1-uv.y);
}
VOut vs(VIn input) {
    VOut output; float4 position=float4(input.position,1);
    if(drawData.z>1.5) position=mul(avatarSkin(input.weights.x),position);
    else if(drawData.z>.5) position=mul(mul(modelView,objectSkin(input.weights)),position);
    output.position=mul(clipTransform,position);
    // These interpolate with the same perspective rule as the GLSL alpha
    // programs. Their ratio is the original target_pos_x / pos_w.
    output.avatarTarget=float2(.5*(polygonOffset.w-1)*output.position.x,output.position.w);
    float4 uv=float4(input.uv,0,1);
    float2 animated=float2(dot(textureRow0,uv),dot(textureRow1,uv));
    output.uv=drawData.x==2?materialUv(animated):animated;
    output.alpha=input.color.a; return output;
}
float ps(VOut input):SV_Depth {
    if(drawData.x>.5) {
        // The owned mask already selects the effective GL alpha swizzle.
        // An sRGB-selected color retains its hardware decoder in the SRV.
        float alpha=baseMap.Sample(baseSampler,input.uv).r;
        if(drawData.x>2.5) {
            // Blend alone consumes uniform color.a. Mask uses sampled alpha.
            // Both stock avatar alpha shaders retain striped partial coverage.
            if(drawData.x==3) alpha*=drawData.w;
            clip(alpha-.05);
            if(alpha<drawData.y && frac(.5*floor(input.avatarTarget.x/input.avatarTarget.y))<.25)
                discard;
        } else {
            // Legacy vertex alpha is multiplied only AFTER its stock discard;
            // the fragment then writes one, so it never changes that silhouette.
            if(drawData.x==2) alpha*=input.alpha;
            clip(alpha-drawData.y);
        }
    }
    float z=input.position.z;
    float slope=max(abs(ddx(z)),abs(ddy(z)));
    return polygonOffset.z>.5?saturate(z+polygonOffset.x*slope+polygonOffset.y):saturate(z);
}
)";
}

// Shared by deferred receivers and forward material fragments. Callers declare
// the four maps, comparison sampler and captured receiver parameters separately.
// The final UV argument retains the source shader's own PCF jitter convention.
inline const char* nativeDirectionalShadowReceiverFunctions()
{
    return R"(
float compareShadow(int cascade,float2 uv,float depth) {
    // Caster clip Y is unchanged. D3D rasterization stores its positive Y at
    // the top; the captured eyeToShadow transform names GL's bottom row.
    uv.y=1-uv.y;
    // Stock cascades are fixed-point D24. GL 4.6 section 8.23.1 clamps
    // their comparison reference; D3D's floating D32 comparison does not.
    depth=saturate(depth);
    if(cascade==0) return shadowMap0.SampleCmpLevelZero(shadowSampler,uv,depth);
    if(cascade==1) return shadowMap1.SampleCmpLevelZero(shadowSampler,uv,depth);
    if(cascade==2) return shadowMap2.SampleCmpLevelZero(shadowSampler,uv,depth);
    return shadowMap3.SampleCmpLevelZero(shadowSampler,uv,depth);
}
static const float2 poisson16[16]={
    float2(-.94201624,-.39906216),float2(.94558609,-.76890725),
    float2(-.09418410,-.92938870),float2(.34495938,.29387760),
    float2(-.91588581,.45771432),float2(-.81544232,-.87912464),
    float2(-.38277543,.27676845),float2(.97484398,.75648379),
    float2(.44323325,-.97511554),float2(.53742981,-.47373420),
    float2(-.26496911,-.41893023),float2(.79197514,.19090188),
    float2(-.24188840,.99706507),float2(-.81409955,.91437590),
    float2(.19984126,.78641367),float2(.14383161,-.14100790)};
float pcfShadow(int cascade,float3 normal,float4 coordinate,float filterScale,
    float2 screenUv,float3 lightDirection) {
    if(abs(coordinate.w)<1e-8) return 1;
    coordinate.xyz/=coordinate.w; coordinate.z+=shadowControls0.z;
    float2 resolution=max(shadowControls0.xy,float2(1,1));
    if(shadowControls1.z>.5) {
        float nDotL=max(dot(normal,lightDirection),.001);
        float slope=sqrt(max(1-nDotL*nDotL,0))/nDotL;
        float reference=coordinate.z-clamp(slope,0,2.5)*(1/resolution.x*.75);
        float2 radius=(1.25*clamp(shadowControls1.x,.2,2.5)*filterScale)/resolution;
        float angle=frac(52.9829189*frac(dot(screenUv*sceneSize.xy,
            float2(.06711056,.00583715))))*6.2831853;
        float cosine=cos(angle),sine=sin(angle),result=0;
        [unroll] for(int index=0;index<16;++index) {
            float2 diskPoint=poisson16[index];
            float2 rotated=float2(diskPoint.x*cosine-diskPoint.y*sine,diskPoint.x*sine+diskPoint.y*cosine);
            result+=compareShadow(cascade,coordinate.xy+rotated*radius,reference);
        }
        return result/16;
    }
    coordinate.x=floor(coordinate.x*resolution.x+frac(screenUv.y*resolution.y))/resolution.x;
    float result=compareShadow(cascade,coordinate.xy,coordinate.z)*4;
    result+=compareShadow(cascade,coordinate.xy+float2(1.5,.5)/resolution,coordinate.z);
    result+=compareShadow(cascade,coordinate.xy+float2(.5,-1.5)/resolution,coordinate.z);
    result+=compareShadow(cascade,coordinate.xy+float2(-1.5,-.5)/resolution,coordinate.z);
    result+=compareShadow(cascade,coordinate.xy+float2(-.5,1.5)/resolution,coordinate.z);
    return saturate(result*.125);
}
float4 transformShadow(int cascade,float4 position) {
    if(cascade==0) return mul(shadowMatrix0,position);
    if(cascade==1) return mul(shadowMatrix1,position);
    if(cascade==2) return mul(shadowMatrix2,position);
    return mul(shadowMatrix3,position);
}
float directionalVisibility(float3 position,float3 normal,float2 screenUv) {
    if(shadowControls1.w<.5) return 1;
    float3 direction=normalize(shadowSun.w>.5?shadowSun.xyz:shadowMoon.xyz);
    float directional=max(0,dot(normal,direction));
    float4 shadowPosition=float4(position+direction*(1-directional)*shadowControls0.w*2,1);
    if(shadowPosition.z<=-shadowClip.w) return 1;
    float4 nearSplit=shadowClip*-.75,farSplit=shadowClip*-1.25;
    float4 domain=nearSplit-farSplit;
    float shadow=0,weight=0;
    if(shadowPosition.z<nearSplit.z) {
        float w=1-max(shadowPosition.z-farSplit.z,0)/domain.z;
        shadow+=pcfShadow(3,normal,transformShadow(3,shadowPosition),.45,screenUv,direction)*w; weight+=w;
        shadow+=max((position.z+shadowClip.z)/(shadowClip.z-shadowClip.w)*2-1,0);
    }
    if(shadowPosition.z<nearSplit.y && shadowPosition.z>farSplit.z) {
        float w=1-max(shadowPosition.z-farSplit.y,0)/domain.y-
            max(nearSplit.z-shadowPosition.z,0)/domain.z;
        shadow+=pcfShadow(2,normal,transformShadow(2,shadowPosition),.65,screenUv,direction)*w; weight+=w;
    }
    if(shadowPosition.z<nearSplit.x && shadowPosition.z>farSplit.y) {
        float w=1-max(shadowPosition.z-farSplit.x,0)/domain.x-
            max(nearSplit.y-shadowPosition.z,0)/domain.y;
        shadow+=pcfShadow(1,normal,transformShadow(1,shadowPosition),.85,screenUv,direction)*w; weight+=w;
    }
    if(shadowPosition.z>farSplit.x) {
        float w=1-max(nearSplit.x-shadowPosition.z,0)/domain.x;
        shadow+=pcfShadow(0,normal,transformShadow(0,shadowPosition),1,screenUv,direction)*w; weight+=w;
    }
    return saturate(shadow/max(weight,1e-6));
}
)";
}

inline const char* nativeDirectionalShadowVisibilityShader()
{
    static const std::string shader=std::string(R"(
cbuffer ReceiverConstants:register(b0) {
    row_major float4x4 inverseProjection;
    row_major float4x4 shadowMatrix0; row_major float4x4 shadowMatrix1;
    row_major float4x4 shadowMatrix2; row_major float4x4 shadowMatrix3;
    float4 shadowClip; float4 shadowSun; float4 shadowMoon;
    float4 shadowControls0; float4 shadowControls1; float4 sceneSize;
};
Texture2D<float> nativeDepth:register(t0); Texture2D<float4> nativeNormal:register(t1);
Texture2D<float> shadowMap0:register(t2); Texture2D<float> shadowMap1:register(t3);
Texture2D<float> shadowMap2:register(t4); Texture2D<float> shadowMap3:register(t5);
SamplerComparisonState shadowSampler:register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2); return float4(uv*float2(2,-2)+float2(-1,1),0,1);
}
float3 decodeNormal(float2 encoded) {
    float2 f=encoded*4-2; float g=sqrt(max(1-dot(f,f)*.25,0));
    return float3(f*g,1-dot(f,f)*.5);
}
)")+nativeDirectionalShadowReceiverFunctions()+R"(
float ps(float4 position:SV_Position):SV_Target {
    if(shadowControls1.w<.5) return 1;
    int2 pixel=int2(position.xy); float depth=nativeDepth.Load(int3(pixel,0));
    if(depth>=1) return 1;
    float2 uv=position.xy/sceneSize.xy;
    float4 eye=mul(float4(uv.x*2-1,1-uv.y*2,depth,1),inverseProjection);
    if(abs(eye.w)<1e-8) return 1;
    float3 normal=decodeNormal(nativeNormal.Load(int3(pixel,0)).xy);
    return directionalVisibility(eye.xyz/eye.w,normal,float2(uv.x,1-uv.y));
}
)";
    return shader.c_str();
}

// Whole opaque world receiver. The common PCF function remains unchanged for
// existing layer and forward consumers. This shader additionally evaluates the
// actual shadowUtil SSCS kernel against one nearest opaque depth/normal bank.
inline const char* nativeOpaqueDirectionalShadowVisibilityShader()
{
    static const std::string shader=std::string(R"(
cbuffer ReceiverConstants:register(b0) {
    row_major float4x4 inverseProjection;
    row_major float4x4 shadowMatrix0; row_major float4x4 shadowMatrix1;
    row_major float4x4 shadowMatrix2; row_major float4x4 shadowMatrix3;
    float4 shadowClip; float4 shadowSun; float4 shadowMoon;
    float4 shadowControls0; float4 shadowControls1; float4 sceneSize;
    row_major float4x4 contactProjection;
    row_major float4x4 contactInverseProjection;
    float4 contactExtent; // render width,height,contact enabled,depth linear
    float4 contactWraps; // source depth U/V, remaining lanes reserved
};
Texture2D<float> nativeDepth:register(t0); Texture2D<float4> nativeNormal:register(t1);
Texture2D<float> shadowMap0:register(t2); Texture2D<float> shadowMap1:register(t3);
Texture2D<float> shadowMap2:register(t4); Texture2D<float> shadowMap3:register(t5);
SamplerComparisonState shadowSampler:register(s0);
SamplerState contactSampler:register(s1);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2); return float4(uv*float2(2,-2)+float2(-1,1),0,1);
}
float3 decodeNormal(float2 encoded) {
    float2 f=encoded*4-2; float g=sqrt(max(1-dot(f,f)*.25,0));
    return float3(f*g,1-dot(f,f)*.5);
}
int contactAddress(float pixel,float extent,float wrap) {
    if(wrap<.5) return int(clamp(pixel,0,extent-1));
    float period=wrap<1.5?extent:2*extent;
    pixel-=floor(pixel/period)*period;
    if(wrap>1.5 && pixel>=extent) pixel=period-1-pixel;
    return int(clamp(pixel,0,extent-1));
}
int2 contactPixel(float2 pixel) {
    int x=contactAddress(pixel.x,contactExtent.x,contactWraps.x);
    int y=contactAddress(pixel.y,contactExtent.y,contactWraps.y);
    return int2(x,int(contactExtent.y)-1-y);
}
float contactDepth(float2 glUv) {
    // Choose/address the GL integer texel before flipping native storage Y.
    // This also preserves point ties and Repeat/Mirror seams exactly.
    if(contactExtent.w<.5)
        return nativeDepth.Load(int3(contactPixel(floor(glUv*contactExtent.xy)),0));
    // Match the source hardware's bilinear footprint and subtexel weight
    // precision. Unquantized manual interpolation changes nonlinear SSCS near
    // occluder edges. Point addressing above keeps GL's exact texel tie rule.
    return nativeDepth.SampleLevel(contactSampler,float2(glUv.x,1-glUv.y),0);
}
float3 contactPosition(float2 glUv,float depth) {
    float4 eye=mul(contactInverseProjection,float4(glUv*2-1,2*depth-1,1));
    return eye.xyz/eye.w;
}
float opaqueContactVisibility(float3 position,float3 normal,float3 direction,float2 fragment) {
    float nDotL=saturate(dot(normal,direction)); if(nDotL<=.02) return 1;
    float3 origin=position+normal*max(.008*(1-nDotL),.004)+direction*.004;
    float dither=frac(52.9829189*frac(dot(fragment,float2(.06711056,.00583715))));
    float occlusion=0;
    [loop] for(int index=0;index<10;++index) {
        float t=(index+dither)/10;
        float rayDistance=.006+pow(t,1.3)*(.4-.006);
        float3 ray=origin+direction*rayDistance;
        float4 projected=mul(contactProjection,float4(ray,1));
        if(projected.w<=.0001) break;
        float2 uv=projected.xy/projected.w*.5+.5;
        if(uv.x<.002 || uv.x>.998 || uv.y<.002 || uv.y>.998) break;
        float depth=contactDepth(uv);
        if(depth>=.9999) continue;
        float denominator=2*depth-1+contactProjection[2][2];
        if(abs(denominator)<.00001) continue;
        float sceneZ=-contactProjection[2][3]/denominator;
        float difference=sceneZ-ray.z,thickness=.02+rayDistance*.1;
        if(difference>.003 && difference<thickness) {
            float3 geometry=contactPosition(uv,depth);
            if(dot(geometry-position,normal)>.006 && length(geometry-ray)<.4) {
                float depthFalloff=1-smoothstep(.003,thickness,difference);
                float distanceFalloff=1-smoothstep(.4*.4,.4,rayDistance);
                float2 border=min(uv,1-uv);
                float edgeFade=smoothstep(0,.05,min(border.x,border.y));
                occlusion=max(occlusion,depthFalloff*distanceFalloff*edgeFade);
                if(occlusion>=.95) break;
            }
        }
    }
    return saturate(1-occlusion);
}
)")+nativeDirectionalShadowReceiverFunctions()+R"(
float ps(float4 position:SV_Position):SV_Target {
    if(shadowControls1.w<.5) return 1;
    float2 glUv=float2(position.x/contactExtent.x,1-position.y/contactExtent.y);
    float depth=contactDepth(glUv); if(depth>=1) return 1;
    float3 eye=contactPosition(glUv,depth);
    float3 normal=decodeNormal(nativeNormal.Load(int3(int2(position.xy),0)).xy);
    float shadow=directionalVisibility(eye,normal,glUv);
    if(contactExtent.z>.5) {
        float3 direction=normalize(shadowSun.w>.5?shadowSun.xyz:shadowMoon.xyz);
        float directional=saturate(dot(normal,direction));
        float3 shadowPosition=eye+direction*(1-directional)*shadowControls0.w*2;
        // Stock exits before SSCS beyond the final shadow split.
        if(shadowPosition.z>-shadowClip.w && shadow>.05 && -eye.z<32 && directional>.001) {
            float2 fragment=float2(position.x,contactExtent.y-position.y);
            float contact=opaqueContactVisibility(eye,normal,direction,fragment);
            shadow=min(shadow,lerp(1,contact,saturate((32-(-eye.z))*.12)));
        }
    }
    return shadow;
}
)";
    return shader.c_str();
}
}
