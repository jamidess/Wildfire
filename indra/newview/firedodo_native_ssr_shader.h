// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_ssr.h"
#include <string>

namespace firedodo_native
{
// Transcription of class3/deferred/screenSpaceReflUtil.glsl and the PBR/legacy
// callers in reflectionProbeF.glsl. Copyright (C) 2007 Linden Research,
// Inc.; LGPL version 2.1 only. Defaults and linked runtime Poisson values are
// provided by SsrParameters, never a second shader-side generated sequence.
// The first-offscreen/zero-w/degenerate-basis cases have explicit native misses;
// the source has undefined intermediate values there, so these are safe
// extensions rather than defined-source parity claims.
inline std::string ssrShaderFunctions(unsigned colorRegister=32,unsigned depthRegister=33,
    unsigned colorSamplerRegister=15,unsigned constantRegister=2)
{
    return "Texture2D<float4> ssrSceneColor:register(t"+std::to_string(colorRegister)+");\n"+
        "Texture2D<float> ssrSceneDepth:register(t"+std::to_string(depthRegister)+");\n"+
        "SamplerState ssrColorSampler:register(s"+std::to_string(colorSamplerRegister)+");\n"+
        "cbuffer SsrConstants:register(b"+std::to_string(constantRegister)+") {\n"+R"(
    float4 ssrConfig; // enabled, iterationCount, rayStep, distanceBias
    float4 ssrControls; // depthRejectBias, glossySampleCount, adaptiveMultiplier, inverseHistoryExposure
    float4 ssrScreen; // width, height, epsilon, packed sampler policy
    row_major float4x4 ssrProjection;
    row_major float4x4 ssrInverseProjection;
    row_major float4x4 ssrInverseModelViewDelta;
    float4 ssrPoisson[128];
};
bool nativeSsrProjectedPosition(float3 eye,out float2 uv) {
    float4 clip=mul(float4(eye,1),ssrProjection); uv=0;
    if(!all(isfinite(clip)) || abs(clip.w)<=1e-20) return false;
    uv=clip.xy/clip.w*.5+.5;
    return all(isfinite(uv));
}
int nativeSsrAddress(int index,int extent,uint wrap) {
    if(wrap==2) return clamp(index,0,extent-1);
    int period=wrap==1?extent*2:extent;
    int value=((index%period)+period)%period;
    return wrap==1 && value>=extent?period-1-value:value;
}
int2 nativeSsrTexel(int2 texel,uint wrapU,uint wrapV) {
    int x=nativeSsrAddress(texel.x,(int)ssrScreen.x,wrapU);
    int y=nativeSsrAddress(texel.y,(int)ssrScreen.y,wrapV);
    return int2(x,(int)ssrScreen.y-1-y);
}
float nativeSsrDepthSample(float2 uv) {
    uint policy=(uint)ssrScreen.w,wrapU=policy&3,wrapV=(policy>>2)&3;
    if((policy&16)==0) {
        int2 texel=(int2)floor(uv*ssrScreen.xy);
        return ssrSceneDepth.Load(int3(nativeSsrTexel(texel,wrapU,wrapV),0));
    }
    // CPU admission requires this linear filter/address policy to match
    // the retained color sampler. Hardware filtering preserves the actual
    // source coefficient precision instead of a full-float lerp substitute.
    return ssrSceneDepth.SampleLevel(ssrColorSampler,float2(uv.x,1-uv.y),0);
}
bool nativeSsrLinearDepth(float2 uv,out float linearDepth) {
    float depth=nativeSsrDepthSample(uv);
    float4 eye=mul(float4(uv*2-1,depth,1),ssrInverseProjection);
    linearDepth=0;
    if(!all(isfinite(eye)) || abs(eye.w)<=1e-20) return false;
    linearDepth=-eye.z/eye.w;
    return isfinite(linearDepth);
}
float4 nativeSsrHitColor(float2 uv) {
    uint policy=(uint)ssrScreen.w;
    float4 color;
    if((policy&32)!=0) {
        int2 texel=(int2)floor(uv*ssrScreen.xy);
        color=ssrSceneColor.Load(int3(nativeSsrTexel(texel,(policy>>6)&3,(policy>>8)&3),0));
    } else color=ssrSceneColor.SampleLevel(ssrColorSampler,float2(uv.x,1-uv.y),0);
    color.rgb*=ssrControls.w;
    float2 edge=min(uv,1-uv);
    return color*saturate(min(edge.x,edge.y)*10);
}
bool nativeTraceScreenRay(float3 position,float3 reflection,out float4 hitColor,out float hitDepth) {
    reflection+=position;
    position=mul(float4(position,1),ssrInverseModelViewDelta).xyz;
    reflection=mul(float4(reflection,1),ssrInverseModelViewDelta).xyz;
    reflection-=position;
    hitColor=0; hitDepth=0;
    if(!all(isfinite(position)) || !all(isfinite(reflection))) return false;
    float depth=-position.z;
    if(depth<=ssrControls.x) return false;
    float3 rayStep=ssrConfig.z*reflection;
    float3 marchingPosition=position+rayStep;
    float delta=0,depthFromScreen=0;
    float2 screenPosition=0;
    bool hit=false,hasDelta=false;
    int i=0;
    [loop] for(;i<ssrConfig.y && !hit;++i) {
        if(!nativeSsrProjectedPosition(marchingPosition,screenPosition)) return false;
        if(any(screenPosition>1) || any(screenPosition<0)) {
            // Preserve the source's binary refinement after a later exit,
            // but never feed its uninitialized first-sample delta to that loop.
            if(!hasDelta) return false;
            break;
        }
        if(!nativeSsrLinearDepth(screenPosition,depthFromScreen)) return false;
        delta=abs(marchingPosition.z)-depthFromScreen; hasDelta=true;
        if(depth<depthFromScreen+ssrScreen.z && depth>depthFromScreen-ssrScreen.z) break;
        if(abs(delta)<ssrConfig.w) {
            hitColor=nativeSsrHitColor(screenPosition); hitDepth=depthFromScreen; hit=true; break;
        }
        if(delta>0) break;
        float directionSign=sign(abs(marchingPosition.z)-depthFromScreen);
        rayStep*=1-ssrConfig.z*max(directionSign,0);
        marchingPosition+=rayStep*(-directionSign);
        rayStep*=ssrControls.z;
    }
    [loop] for(;i<ssrConfig.y && !hit;++i) {
        rayStep*=.5;
        marchingPosition-=rayStep*sign(delta);
        if(!nativeSsrProjectedPosition(marchingPosition,screenPosition)) return false;
        if(any(screenPosition>1) || any(screenPosition<0)) break;
        if(!nativeSsrLinearDepth(screenPosition,depthFromScreen)) return false;
        delta=abs(marchingPosition.z)-depthFromScreen;
        if(depth<depthFromScreen+ssrScreen.z && depth>depthFromScreen-ssrScreen.z) break;
        if(abs(delta)<ssrConfig.w && depthFromScreen!=(depth-ssrConfig.w)) {
            hitColor=nativeSsrHitColor(screenPosition); hitDepth=depthFromScreen; hit=true; break;
        }
    }
    return hit;
}
float3 nativeSsrPoissonSample(int index) { return ssrPoisson[index].xyz*2-1; }
float nativeTapScreenSpaceReflection(float2 tc,float3 viewPos,float3 n,
    out float4 collectedColor,float glossiness) {
    collectedColor=0;
    float normalLength=dot(n,n),eyeLength=dot(viewPos,viewPos);
    if(normalLength<=1e-20 || eyeLength<=1e-20 ||
       !all(isfinite(n)) || !all(isfinite(viewPos))) return 0;
    float3 ray=reflect(viewPos,normalize(n));
    if(dot(ray,ray)<=1e-20 || !all(isfinite(ray))) return 0;
    float3 rayDirection=normalize(ray);
    float2 screenpos=1-abs(tc*2-1);
    float vignette=saturate(abs(screenpos.x)*abs(screenpos.y)*16);
    vignette*=saturate((dot(normalize(viewPos),n)*.5+.5)*5.5-.8);
    vignette*=saturate(1+viewPos.z/256);
    vignette*=saturate((glossiness-.45)*2.5);
    float roughness=saturate(1-glossiness);
    int totalSamples=(int)max(ssrControls.y,ssrControls.y*roughness*vignette);
    totalSamples=max(totalSamples,1);
    // CPU admission permits only the source's 128-element defined domain.
    // The shader also protects a separately observed malformed raw fixture.
    if(totalSamples>128) return 0;
    int hits=0;
    if(roughness<.55 && vignette>0) {
        float ign=frac(52.9829189*frac(dot(tc*ssrScreen.xy,float2(.06711056,.00583715))));
        float angle=ign*6.2831853,c=cos(angle),s=sin(angle);
        [loop] for(int index=0;index<totalSamples;++index) {
            float3 first=cross(nativeSsrPoissonSample(index),rayDirection);
            if(dot(first,first)<=1e-20 || !all(isfinite(first))) continue;
            float3 firstBasis=normalize(first),second=cross(rayDirection,firstBasis);
            if(dot(second,second)<=1e-20 || !all(isfinite(second))) continue;
            float3 secondBasis=normalize(second);
            float2 raw=nativeSsrPoissonSample((index+3)&127).xy;
            // GLSL mat2(c,-s,s,c) stores columns, not HLSL constructor rows.
            float2 coeffs=float2(c*raw.x+s*raw.y,-s*raw.x+c*raw.y)*.5;
            float3 reflected=rayDirection+
                (firstBasis*coeffs.x+secondBasis*coeffs.y)*(roughness*roughness);
            if(dot(reflected,reflected)<=1e-20 || !all(isfinite(reflected))) continue;
            float4 hitpoint; float hitDepth;
            bool hit=nativeTraceScreenRay(viewPos,normalize(reflected),hitpoint,hitDepth);
            hitpoint.a=0;
            if(hit) { ++hits; collectedColor+=hitpoint; collectedColor.a+=1; }
        }
        if(hits>0) collectedColor/=(float)hits;
        else collectedColor=0;
    }
    collectedColor.a=((float)hits/(float)totalSamples)*vignette;
    return (float)hits;
}
void nativePbrSsrRadiance(int2 pixel,float3 eye,float3 normal,float rawRoughness,
    inout float3 radiance) {
    float gloss=1-rawRoughness;
    [branch] if(ssrConfig.x>.5 && gloss>=.45) {
        float2 tc=float2((pixel.x+.5)/ssrScreen.x,1-(pixel.y+.5)/ssrScreen.y);
        float4 ssr; nativeTapScreenSpaceReflection(tc,eye,normal,ssr,gloss);
        // The utility already applies its gloss fade. This second fade is
        // also present in the stock opaque PBR probe caller and stays intact.
        radiance=lerp(radiance,ssr.rgb,ssr.a*saturate((gloss-.45)*2.5));
    }
}
void nativePbrAlphaSsrRadiance(float2 tc,float3 eye,float3 normal,float rawRoughness,
    inout float3 radiance) {
    float gloss=1-rawRoughness;
    [branch] if(ssrConfig.x>.5 && gloss>=.45 && all(isfinite(tc))) {
        // The transparent stock caller traces a sharp ray (gloss1), then
        // applies material gloss to confidence and its outer provider fade.
        // It does not broaden the ray by material roughness or apply the
        // opaque utility's second roughness fade.
        float4 ssr; nativeTapScreenSpaceReflection(tc,eye,normal,ssr,1);
        ssr.a*=gloss;
        radiance=lerp(radiance,ssr.rgb,ssr.a*saturate((gloss-.45)*2.5));
    }
}
// Exact legacy caller: no PBR outer gloss gate/fade. Both environment
// channels share the same SSR confidence; only gloss radiance is capped.
void nativeLegacySsrEnvironments(float2 tc,float3 eye,float3 normal,float gloss,
    bool transparent,inout float3 glossenv,inout float3 legacyenv) {
    [branch] if(ssrConfig.x>.5 && all(isfinite(tc))) {
        float4 ssr;
        nativeTapScreenSpaceReflection(tc,eye,normal,ssr,transparent?1:gloss);
        if(transparent) ssr.a*=gloss;
        glossenv=lerp(glossenv,ssr.rgb,ssr.a);
        legacyenv=lerp(legacyenv,ssr.rgb,ssr.a);
    }
    // The stock provider caps after SSR (and its later hero-probe stage),
    // never before blending an HDR default probe with screen radiance.
    glossenv=clamp(glossenv,0,10);
}
)";
}
}
