// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cmath>
#include <cstdint>

namespace firedodo_native
{
// Effective inputs to LLPipeline::tonemap/gammaCorrect. NO_POST follows
// postDeferredTonemap.glsl::main: it clamps the linear input and never calls
// toneMap, including the exposure code in the otherwise unused util branch.
struct NativeDisplayPolicyInput
{
    bool hdr=true,noPost=false,legacy=false;
    float gamma=1.f,manualExposure=1.f,tonemapMix=1.f;
    std::uint32_t tonemapType=1;
};

// Numeric transfer values are the public SdrTransfer indices. Keeping this
// decision independent of Windows/D3D permits CPU admission tests without
// a graphics context. The bridge maps it to SdrToneMapConfig exactly once.
struct NativeDisplayPolicy
{
    std::uint32_t transfer=0;
    float gamma=1.f,manualExposure=1.f,tonemapMix=1.f;
};

inline bool selectNativeDisplayPolicy(const NativeDisplayPolicyInput& input,
    NativeDisplayPolicy& output) noexcept
{
    output={};
    if(!std::isfinite(input.gamma) || input.gamma<.01f || input.gamma>8.f ||
       !std::isfinite(input.manualExposure) || !std::isfinite(input.tonemapMix) ||
       input.tonemapMix<0.f || input.tonemapMix>1.f) return false;

    NativeDisplayPolicy candidate;
    candidate.gamma=input.gamma;
    candidate.manualExposure=input.manualExposure<.5f?.5f:
        input.manualExposure>4.f?4.f:input.manualExposure;
    candidate.tonemapMix=input.tonemapMix;

    // Reflection-probe ambiance zero selects the stock legacy gamma/no-post
    // program even when HDR is enabled. Unused curve selectors do not cause
    // rejection in legacy, HDR-off or explicit NO_POST paths.
    if(input.legacy) candidate.transfer=1;
    else if(!input.hdr || input.noPost) candidate.transfer=5;
    else if(input.tonemapType==0) candidate.transfer=0;
    else if(input.tonemapType==1) candidate.transfer=4;
    else if(input.tonemapType==2) candidate.transfer=6;
    else return false; // No native curve contract for the stock fallthrough.

    // This packet deliberately contains no dynamic exposure scale/history.
    // Captured manual controls apply only to the active modern HDR curves.
    output=candidate;
    return true;
}
}
