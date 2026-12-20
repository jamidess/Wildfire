// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>

namespace firedodo_native
{
// Literal HLSL translation of deferred/starsV.glsl and starsF.glsl.  The
// production GLSL samples diffuseMap for both sides of blend_factor, so this
// shader deliberately preserves that observable one-texture behaviour.
inline std::string skyStarRasterShader(bool emissive=false,bool colorOnly=false)
{
    std::string defines;
    if(emissive) defines+="#define STAR_EMISSIVE 1\n";
    if(colorOnly) defines+="#define STAR_COLOR_ONLY 1\n";
    return defines+R"(
struct StarVertex { float3 position:POSITION; float2 uv:TEXCOORD0; float4 color:COLOR0; };
struct StarPixel { float4 position:SV_Position; float2 uv:TEXCOORD0; float4 color:COLOR0;
    precise float2 screenpos:TEXCOORD1; };
cbuffer StarMatrices:register(b0) { row_major float4x4 clip; row_major float4x4 textureMatrix; };
cbuffer StarParameters:register(b1) { float time; float customAlpha; float blendFactor; float padding; };
Texture2D<float4> diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
StarPixel vs(StarVertex input) {
    StarPixel output; output.position=mul(clip,float4(input.position,1)); output.position.z=output.position.w;
    precise float wrapped=time-1.25*floor(time/1.25); output.screenpos=input.position.xy*wrapped;
    output.uv=mul(textureMatrix,float4(input.uv,0,1)).xy; output.color=input.color; return output;
}
float4 starColor(StarPixel input) {
    float4 a=diffuseMap.Sample(diffuseSampler,input.uv); float4 b=diffuseMap.Sample(diffuseSampler,input.uv);
    float4 color=lerp(b,a,blendFactor); color.rgb*=input.color.rgb;
    float alpha=saturate(customAlpha/.9); alpha=alpha*alpha*(3-2*alpha);
    precise float phase=input.screenpos.x+input.screenpos.y;
    color.a=color.a*alpha*32*abs(frac(phase)); return color;
}
#if defined(STAR_COLOR_ONLY)
float4 ps(StarPixel input):SV_Target0 { return starColor(input); }
#else
struct StarTargets { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2;
#if defined(STAR_EMISSIVE)
    float4 emissive:SV_Target3;
#endif
};
StarTargets ps(StarPixel input) {
    StarTargets output; float4 color=starColor(input);
    output.specular=0; output.normal=float4(0,1,0,0);
#if defined(STAR_EMISSIVE)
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
