// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <array>
#include <algorithm>
#include <cmath>

namespace firedodo_native
{
// Captured viewer glow settings. Extraction deliberately uses the actual
// generateGlow() threshold, rather than RenderGlowMinLuminance (unused there).
struct BloomParameters
{
    bool enabled=true,hdr=false,noise=true;
    int resolutionPow=9,iterations=2;
    float width=1.3f,strength=.325f,maxExtractAlpha=.25f,warmthAmount=0.f;
    std::array<float,3> lumWeights{1.f,0.f,0.f};
    std::array<float,3> warmthWeights{1.f,.5f,.7f};
    static constexpr float minLuminance=9999.f;
    static constexpr std::uint64_t maxScenePixels=32ull*1024*1024;

    bool valid() const
    {
        if(resolutionPow<0 || resolutionPow>30 || iterations<0 || iterations>32 ||
           !std::isfinite(width) || width<0.f || width>64.f ||
           !std::isfinite(strength) || strength<0.f || strength>16.f ||
           !std::isfinite(maxExtractAlpha) || maxExtractAlpha<0.f || maxExtractAlpha>1.f ||
           !std::isfinite(warmthAmount) || warmthAmount<0.f || warmthAmount>1.f)
            return false;
        for(const auto& weights:{lumWeights,warmthWeights})
            for(float value:weights)
                if(!std::isfinite(value) || std::abs(value)>16384.f) return false;
        // Stock sums to 5.1 and alpha omits strength on every pass. Bound
        // both RGB and alpha gain for a unit input, including strength zero.
        return !hdr || std::pow(5.1*std::max(1.0,double(strength)),iterations*2)<=32768.0;
    }
    Extent glowExtent() const
    {
        if(resolutionPow<0 || resolutionPow>30) return {};
        return {512u,std::min(512u,std::uint32_t(1u)<<resolutionPow)};
    }
    unsigned passCount() const { return valid()?static_cast<unsigned>(iterations)*2u:0u; }
    float delta() const
    {
        if(resolutionPow<0 || resolutionPow>30) return 0.f;
        const unsigned resolution=std::min(1024u,std::uint32_t(1u)<<resolutionPow);
        return width/static_cast<float>(resolution)*(resolutionPow<9?.5f:1.f);
    }
};
}
