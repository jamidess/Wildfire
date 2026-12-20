// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_raster.h"
#include <stdexcept>
#include <string>

namespace firedodo_native
{
// Auto is a request, never an effective shader identity. CanonicalReference
// preserves historical replay and every unsupported/main-view packet.
enum class ImpostorSourceSamplingPolicy
{
    Auto,
    CanonicalReference,
    QuadBottomRowNativeV1
};

inline bool validImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy policy)
{
    return policy==ImpostorSourceSamplingPolicy::Auto ||
        policy==ImpostorSourceSamplingPolicy::CanonicalReference ||
        policy==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1;
}

inline const char* impostorSourceSamplingPolicyName(ImpostorSourceSamplingPolicy policy)
{
    switch(policy) {
    case ImpostorSourceSamplingPolicy::Auto:return "auto";
    case ImpostorSourceSamplingPolicy::CanonicalReference:return "canonical-reference";
    case ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1:return "quad-bottom-row-native-v1";
    default:return "invalid";
    }
}

// Physical source Y mirroring already restores GL's quad-row orientation.
// Applying the old unmirrored row correction again would rephase its samples.
inline ImpostorSourceSamplingPolicy selectImpostorSourceSamplingPolicy(
    ImpostorSourceSamplingPolicy requested,bool sourceRaster,float packedViewport,bool mirroredSource=false)
{
    std::uint32_t width=0,height=0;
    if(!validImpostorSourceSamplingPolicy(requested) ||
       requested==ImpostorSourceSamplingPolicy::CanonicalReference || !sourceRaster || mirroredSource ||
       !decodeImpostorAvatarRasterViewport(packedViewport,width,height) || (height&1u)!=0u)
        return ImpostorSourceSamplingPolicy::CanonicalReference;
    return ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1;
}

// This arithmetic is the exact helper admitted by the independent geometry
// replay and guard controls. The historical diagnostic comment inside its
// source is retained to preserve that source proof; callers now share one
// definition. Its only inputs are native geometry and the owned source extent.
inline const char* nativeImpostorQuadBottomRowSamplingShader()
{
    return R"HLSL(
// Private diagnostic only. No GL observations, fixed LOD or original-UV change.
// reciprocalW is affine R: the D3D caller supplies 1/SV_Position.w before this
// function, rather than treating the pixel shader's position W as reciprocal W.
struct FiredodoQuadRowResult { float2 dx; float valid; };
FiredodoQuadRowResult firedodoQuadBottomRowDX(float2 q,float reciprocalW,float2 pixel,float2 extent,float2 nativeCoarseDX) {
    // Derivatives execute unconditionally, before mode, parity or validity flow.
    float2 fineDX=ddx_fine(q),fineDY=ddy_fine(q);
    float reciprocalDX=ddx_fine(reciprocalW),reciprocalDY=ddy_fine(reciprocalW);
    FiredodoQuadRowResult result; result.dx=nativeCoarseDX; result.valid=0;
    bool initial=all(isfinite(q)) && all(isfinite(fineDX)) && all(isfinite(fineDY))
        && all(isfinite(pixel)) && all(isfinite(extent)) && all(isfinite(nativeCoarseDX))
        && isfinite(reciprocalW) && reciprocalW>0 && isfinite(reciprocalDX) && isfinite(reciprocalDY);
    if(!initial) return result;
    bool dimensions=all(extent>=1) && all(extent<=512) && all(extent==floor(extent))
        && all(pixel>=0) && all(pixel<extent) && all(pixel-floor(pixel)==.5);
    if(!dimensions) return result;
    if(((uint)extent.y&1u)!=0u) return result;
    uint2 integerPixel=(uint2)floor(pixel);
    bool right=(integerPixel.x&1u)!=0u,bottom=(integerPixel.y&1u)!=0u;
    float stepX=right?-1:1,stepY=bottom?-1:1;
    precise float2 xDelta=fineDX*stepX,yDelta=fineDY*stepY;
    precise float2 qX=q+xDelta,qY=q+yDelta;
    precise float xRDelta=reciprocalDX*stepX,yRDelta=reciprocalDY*stepY;
    precise float rX=reciprocalW+xRDelta,rY=reciprocalW+yRDelta;
    precise float2 n=q*reciprocalW,nX=qX*rX,nY=qY*rY;
    precise float2 sumN=nX+nY,diagonalN=sumN-n;
    precise float sumR=rX+rY,diagonalR=sumR-reciprocalW;
    bool corners=all(isfinite(qX)) && all(isfinite(qY)) && all(isfinite(n))
        && all(isfinite(nX)) && all(isfinite(nY)) && all(isfinite(sumN)) && all(isfinite(diagonalN))
        && isfinite(rX) && isfinite(rY) && isfinite(sumR) && isfinite(diagonalR)
        && rX>0 && rY>0 && diagonalR>0;
    if(!corners) return result;
    if(reciprocalDX==0 && reciprocalDY==0) { result.valid=1; return result; }
    if(bottom) { result.dx=fineDX; result.valid=1; return result; }
    precise float2 diagonalQ=diagonalN/diagonalR;
    precise float2 candidate=right?qY-diagonalQ:diagonalQ-qY;
    if(!all(isfinite(diagonalQ)) || !all(isfinite(candidate))) return result;
    result.dx=candidate; result.valid=1; return result;
}
)HLSL";
}

inline std::string impostorSourceSamplingShader(std::string canonical,
    ImpostorSourceSamplingPolicy effective)
{
    if(effective==ImpostorSourceSamplingPolicy::CanonicalReference) return canonical;
    if(effective!=ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1)
        throw std::invalid_argument("an effective impostor source sampling policy is required");
    const std::string entry="POut ps(VOut input)";
    const std::string original="POut output; float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);";
    const auto sample=canonical.find(original),pixel=canonical.find(entry);
    if(sample==std::string::npos || pixel==std::string::npos ||
       canonical.find(original,sample+original.size())!=std::string::npos ||
       canonical.find(entry,pixel+entry.size())!=std::string::npos)
        throw std::invalid_argument("canonical avatar sampling source changed");
    canonical.replace(sample,original.size(),R"HLSL(POut output;
    float2 nativeCoarseDX=ddx_coarse(input.uv),nativeCoarseDY=ddy_coarse(input.uv);
    float4 implicitTap=diffuseMap.Sample(diffuseSampler,input.uv);
    // D3D PS position.w is interpolated W, so recover affine reciprocal clip-W.
    precise float reciprocalW=1.0/input.position.w;
    uint packedViewport=(uint)drawData.w;
    float2 sourceExtent=float2(packedViewport&1023u,packedViewport>>10);
    FiredodoQuadRowResult corrected=firedodoQuadBottomRowDX(input.uv,reciprocalW,
        input.position.xy,sourceExtent,nativeCoarseDX);
    float4 rephaseTap=diffuseMap.SampleGrad(diffuseSampler,input.uv,corrected.dx,nativeCoarseDY);
    // Derivatives and both taps precede selection and the original alpha clip.
    float4 tap=corrected.valid>.5?rephaseTap:implicitTap;)HLSL");
    canonical.insert(pixel,std::string(nativeImpostorQuadBottomRowSamplingShader())+"\n");
    return canonical;
}

// The attachment prefix uses the same source raster orientation as its avatar.
// This private transform leaves the shared main-scene grass shader untouched.
// alphaData.z carries the owned packed source viewport only for unskinned
// impostor source draws; alphaData.w remains the original triangle owner.
inline std::string impostorSimpleAttachmentSourceSamplingShader(std::string canonical,
    ImpostorSourceSamplingPolicy effective)
{
    if(effective==ImpostorSourceSamplingPolicy::CanonicalReference) return canonical;
    if(effective!=ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1)
        throw std::invalid_argument("an effective impostor attachment source sampling policy is required");
    const std::string entry="PSOut ps(VSOut input) { PSOut output;";
    const std::string original="float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*input.color;";
    const auto sample=canonical.find(original),pixel=canonical.find(entry);
    if(sample==std::string::npos || pixel==std::string::npos ||
       canonical.find(original,sample+original.size())!=std::string::npos ||
       canonical.find(entry,pixel+entry.size())!=std::string::npos)
        throw std::invalid_argument("canonical impostor attachment sampling source changed");
    canonical.replace(sample,original.size(),R"HLSL(float2 nativeCoarseDX=ddx_coarse(input.uv),nativeCoarseDY=ddy_coarse(input.uv);
    float4 implicitTap=diffuseMap.Sample(diffuseSampler,input.uv);
    precise float reciprocalW=1.0/input.position.w;
    uint packedViewport=(uint)alphaData.z;
    float2 sourceExtent=float2(packedViewport&1023u,packedViewport>>10);
    FiredodoQuadRowResult corrected=firedodoQuadBottomRowDX(input.uv,reciprocalW,
        input.position.xy,sourceExtent,nativeCoarseDX);
    float4 rephaseTap=diffuseMap.SampleGrad(diffuseSampler,input.uv,corrected.dx,nativeCoarseDY);
    // Both taps precede material selection and the original alpha clip.
    float4 color=(corrected.valid>.5?rephaseTap:implicitTap)*input.color;)HLSL");
    canonical.insert(pixel,std::string(nativeImpostorQuadBottomRowSamplingShader())+"\n");
    return canonical;
}
}
