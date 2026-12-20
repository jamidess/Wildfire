// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_ambient_occlusion_parameters.h"
#include <array>
#include <cmath>

namespace firedodo_native
{
// Actual main light-map storage and the two separately observed blurLightF
// invocations. Red directional visibility consumes kern.x; kern.y belongs to
// ambient occlusion and is deliberately inactive in this contract.
struct DirectionalShadowFilterParameters
{
    Id frame=0;
    Extent extent;
    bool blurEnabled=false,lightMapHdr=true;
    std::array<AmbientOcclusionBlurParameters,2> blur{};
    bool validPhase(unsigned index) const
    {
        if(index>=2) return false;
        const auto& phase=blur[index];
        if(phase.frame!=frame || phase.extent.width!=extent.width || phase.extent.height!=extent.height ||
           phase.delta!=std::array<float,2>{{index==0?1.f:0.f,index==0?0.f:1.f}} ||
           !std::isfinite(phase.distFactor) || !std::isfinite(phase.kernScale)) return false;
        for(auto wrap:{phase.depthWrapU,phase.depthWrapV,phase.lightWrapU,phase.lightWrapV})
            if(static_cast<unsigned>(wrap)>static_cast<unsigned>(SkyTextureWrap::Mirror)) return false;
        WaterAbsorptionSnapshot camera; camera.frame=frame; camera.extent=extent;
        camera.waterPlane={{0,0,1,0}}; camera.inverseProjection=phase.inverseProjection;
        if(!camera.valid()) return false;
        for(const auto& tap:phase.kernel) {
            for(float value:tap) if(!std::isfinite(value)) return false;
            if(tap[0]<0) return false;
        }
        // A positive red centre weight makes normalization defined even when
        // every neighbour fails its plane-distance test. Green may be zero.
        return phase.kernel[0][0]>0;
    }
    bool valid() const
    {
        if(!frame || frame==invalidCompletion || !extent.valid()) return false;
        if(!blurEnabled) return true;
        return validPhase(0) && validPhase(1);
    }
    bool validFor(Id expectedFrame,Extent expectedExtent) const
    {
        return valid() && frame==expectedFrame && extent.width==expectedExtent.width &&
            extent.height==expectedExtent.height;
    }
};
}
