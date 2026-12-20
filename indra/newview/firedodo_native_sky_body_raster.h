// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_body.h"
#include <string>

namespace firedodo_native
{
// Literal color/depth translation of deferred/sunDisc*.glsl and moon*.glsl.
// A single diagnostic shader selects the body kind at runtime; production
// owners may later specialize this without changing the observable contract.
inline std::string skyBodyRasterShader()
{
    return R"(
struct BodyVertex { float3 position:POSITION; float2 uv:TEXCOORD0; float4 color:COLOR0; };
struct BodyPixel { float4 position:SV_Position; float2 uv:TEXCOORD0; };
cbuffer BodyMatrices:register(b0) { row_major float4x4 clip; row_major float4x4 textureMatrix; };
cbuffer BodyParameters:register(b1) { uint kind; float blendFactor; float moonBrightness; float moonZ; };
Texture2D<float4> currentMap:register(t0); Texture2D<float4> nextMap:register(t1);
SamplerState bodySampler:register(s0);
BodyPixel vs(BodyVertex input) {
    BodyPixel output; float3 position=input.position;
    if(kind==0) position.z-=50;
    output.position=mul(clip,float4(position,1));
    output.position.z=output.position.w*(kind==0 ? .999999 : .999991);
    output.uv=mul(textureMatrix,float4(input.uv,0,1)).xy; return output;
}
struct BodyTargets { float4 color:SV_Target0; float depth:SV_Target1; };
BodyTargets ps(BodyPixel input) {
    BodyTargets output; float4 color=currentMap.Sample(bodySampler,input.uv);
    if(kind==0) color=lerp(color,nextMap.Sample(bodySampler,input.uv),blendFactor);
    else {
        if(color.a<=2.0/255.0) discard;
        color.rgb*=moonBrightness;
        float fade=moonZ>0 ? saturate(moonZ*moonZ*4) : 1;
        color.a*=fade;
    }
    output.color=color; output.depth=input.position.z; return output;
}
)";
}

// Production deferred ABI. The body kind is specialized into the immutable
// PSO so the moon never owns an alternate texture and the sun never inherits
// moon discard/fade behaviour. colorOnly is reserved for isolated diagnostic
// targets; it does not change the fragment math.
inline std::string skyBodyRasterShader(SkyBodyKind kind,bool emissive,bool colorOnly)
{
    std::string defines=kind==SkyBodyKind::Sun?"#define BODY_SUN 1\n":"#define BODY_MOON 1\n";
    if(emissive) defines+="#define BODY_EMISSIVE 1\n";
    if(colorOnly) defines+="#define BODY_COLOR_ONLY 1\n";
    return defines+R"(
struct BodyVertex { float3 position:POSITION; float2 uv:TEXCOORD0; float4 color:COLOR0; };
struct BodyPixel { float4 position:SV_Position; float2 uv:TEXCOORD0; };
cbuffer BodyMatrices:register(b0) { row_major float4x4 clip; row_major float4x4 textureMatrix; };
cbuffer BodyParameters:register(b1) { float blendFactor; float moonBrightness; float moonZ; float padding; };
Texture2D<float4> currentMap:register(t0);
#if defined(BODY_SUN)
Texture2D<float4> nextMap:register(t1);
#endif
SamplerState bodySampler:register(s0);
#if defined(BODY_SUN)
SamplerState nextSampler:register(s1);
#endif
BodyPixel vs(BodyVertex input) {
    BodyPixel output; float3 position=input.position;
#if defined(BODY_SUN)
    position.z-=50;
#endif
    output.position=mul(clip,float4(position,1));
#if defined(BODY_SUN)
    output.position.z=output.position.w*.999999;
#else
    output.position.z=output.position.w*.999991;
#endif
    output.uv=mul(textureMatrix,float4(input.uv,0,1)).xy; return output;
}
float4 bodyColor(BodyPixel input) {
    float4 color=currentMap.Sample(bodySampler,input.uv);
#if defined(BODY_SUN)
    color=lerp(color,nextMap.Sample(nextSampler,input.uv),blendFactor);
#else
    if(color.a<=2.0/255.0) discard;
    color.rgb*=moonBrightness;
    float fade=moonZ>0 ? saturate(moonZ*moonZ*4) : 1;
    color.a*=fade;
#endif
    return color;
}
#if defined(BODY_COLOR_ONLY)
float4 ps(BodyPixel input):SV_Target0 { return bodyColor(input); }
#else
struct BodyDeferredTargets { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2;
#if defined(BODY_EMISSIVE)
    float4 emissive:SV_Target3;
#endif
};
BodyDeferredTargets ps(BodyPixel input) {
    BodyDeferredTargets output; float4 color=bodyColor(input);
    output.specular=0;
#if defined(BODY_SUN)
    output.normal=float4(0,1,0,0);
#else
    output.normal=0;
#endif
#if defined(BODY_EMISSIVE)
    output.diffuse=0; output.emissive=color;
#else
    output.diffuse=color;
#endif
    return output;
}
#endif
)";
}
}
