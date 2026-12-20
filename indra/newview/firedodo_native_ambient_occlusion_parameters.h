// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_absorption.h"
#include "firedodo_native_sky_texture.h"
#include <array>
#include <cmath>

namespace firedodo_native
{
struct AmbientOcclusionBlurParameters
{
    Id frame=0;
    Extent extent;
    std::array<float,16> inverseProjection{}; // ROW, native depth [0,1]
    std::array<float,2> delta{};
    float distFactor=0,kernScale=0;
    std::array<std::array<float,3>,4> kernel{}; // actual kern[i].xyz
    SkyTextureWrap depthWrapU=SkyTextureWrap::Clamp,depthWrapV=SkyTextureWrap::Clamp;
    SkyTextureWrap lightWrapU=SkyTextureWrap::Clamp,lightWrapV=SkyTextureWrap::Clamp;
    bool depthLinear=false;
    bool valid() const
    {
        WaterAbsorptionSnapshot matrix; matrix.frame=frame; matrix.extent=extent;
        matrix.waterPlane={{0,0,1,0}}; matrix.inverseProjection=inverseProjection;
        if(!matrix.valid() || !std::isfinite(distFactor) || !std::isfinite(kernScale)) return false;
        for(auto wrap:{depthWrapU,depthWrapV,lightWrapU,lightWrapV})
            if(static_cast<unsigned>(wrap)>static_cast<unsigned>(SkyTextureWrap::Mirror)) return false;
        for(float value:delta) if(!std::isfinite(value)) return false;
        for(const auto& tap:kernel) for(float value:tap) if(!std::isfinite(value)) return false;
        for(const auto& tap:kernel) if(tap[0]<0 || tap[1]<0) return false;
        // Positive centre weight ensures the stock normalization is defined,
        // including when all twelve neighbour depth tests reject their samples.
        return kernel[0][1]>0;
    }
    bool valid(unsigned index) const
    {
        return index<2 && valid() &&
            delta==std::array<float,2>{{index==0?1.f:0.f,index==0?0.f:1.f}};
    }
};

// Effective linked aoUtil/blurLight uniforms. Samplers are admitted separately
// by capture per phase. Depth retains its effective Point/Linear filter and
// wraps; light/normal stay Point, and noise is an owned Repeat 128-square asset.
struct AmbientOcclusionParameters
{
    Id frame=0;
    Extent extent;
    bool enabled=false,useGtao=false,lightMapHdr=true;
    std::array<float,16> inverseProjection{}; // ROW, native depth [0,1]
    float projectionScaleX=1;
    float ssaoRadius=1,ssaoMaxRadius=1,ssaoFactor=1,ssaoFactorInverse=1,gtaoRadius=1.2f;
    SkyTextureWrap depthWrapU=SkyTextureWrap::Clamp,depthWrapV=SkyTextureWrap::Clamp;
    std::array<AmbientOcclusionBlurParameters,2> blur{};
    bool depthLinear=false;
    bool validAo() const
    {
        if(!frame || frame==invalidCompletion || !extent.valid()) return false;
        for(float value:inverseProjection) if(!std::isfinite(value)) return false;
        for(float value:{projectionScaleX,ssaoRadius,ssaoMaxRadius,ssaoFactor,
            ssaoFactorInverse,gtaoRadius}) if(!std::isfinite(value)) return false;
        for(auto wrap:{depthWrapU,depthWrapV})
            if(static_cast<unsigned>(wrap)>static_cast<unsigned>(SkyTextureWrap::Mirror)) return false;
        if(!enabled) return true;
        WaterAbsorptionSnapshot matrix; matrix.frame=frame; matrix.extent=extent;
        matrix.waterPlane={{0,0,1,0}}; matrix.inverseProjection=inverseProjection;
        // GTAO factor zero is a valid neutral setting and never consumes the
        // inverse factor. SSAO uploads 1/factor, so zero is not a finite packet.
        // The maximum radius originates in an unsigned setting; the signed
        // radius itself is explicitly supported by the stock phototools UI.
        return matrix.valid() && ssaoMaxRadius>=0 &&
            (useGtao?ssaoFactor>=0:(ssaoFactor>0 && ssaoFactorInverse>0));
    }
    bool valid() const
    {
        if(!validAo()) return false;
        if(!enabled) return true;
        for(unsigned index=0;index<2;++index) {
            const auto& phase=blur[index];
            if(!phase.valid(index) || phase.frame!=frame || phase.extent.width!=extent.width ||
                phase.extent.height!=extent.height ||
                !waterAbsorptionProjectionMatches(inverseProjection,phase.inverseProjection)) return false;
        }
        return true;
    }
};
}
