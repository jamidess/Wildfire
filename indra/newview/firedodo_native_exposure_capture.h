// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_exposure.h"
#include <cmath>

namespace firedodo_native
{
// The bridge supplies effective settings and LLSettingsSky getters using the
// same RenderSkyAutoAdjustLegacy argument as LLPipeline::generateExposure.
// Construction defaults are not a substitute for those actual inputs.
struct NativeExposureCaptureInput
{
    bool dynamicEnabled=true,useSkySettings=false;
    float coefficient=.5f,diffuseLuminanceScale=.5f;
    float probeAmbiance=0.f,skyGamma=1.f;
    float hdrOffset=1.f,hdrMin=0.f,hdrMax=0.f;
};

// A frozen first native preview owns no preceding native exposure/glow
// generation. The renderer uses the stock NoFade policy; this capture never
// invents temporal history or imports a GL exposure/glow image.
inline bool captureNativeExposureParameters(const NativeExposureCaptureInput& input,
    ExposureParameters& output) noexcept
{
    output={};
    if(!std::isfinite(input.coefficient) || input.coefficient<=0.f ||
       !std::isfinite(input.diffuseLuminanceScale) || input.diffuseLuminanceScale<0.f ||
       !std::isfinite(input.probeAmbiance) ||
       !std::isfinite(input.skyGamma) || input.skyGamma<0.f ||
       !std::isfinite(input.hdrOffset) || !std::isfinite(input.hdrMin) ||
       !std::isfinite(input.hdrMax)) return false;

    ExposureParameters candidate;
    candidate.coefficient=input.coefficient;
    candidate.diffuseLuminanceScale=input.diffuseLuminanceScale;
    if(input.useSkySettings)
    {
        if(input.dynamicEnabled)
        {
            candidate.exposureMin=input.hdrOffset-input.hdrMin;
            candidate.exposureMax=input.hdrOffset+input.hdrMax;
        }
        else candidate.exposureMin=candidate.exposureMax=input.hdrOffset;
    }
    else if(input.dynamicEnabled && input.probeAmbiance>0.f)
    {
        const float hdrScale=std::sqrt(input.skyGamma)*2.f;
        if(hdrScale>1.f)
        {
            candidate.exposureMin=1.f/hdrScale;
            candidate.exposureMax=hdrScale;
        }
    }
    // Raw source endpoints may be negative or reversed. exposureF performs
    // its mix first and clamps the final scale to zero; don't sort or clip
    // these uniforms at capture time.
    if(!std::isfinite(candidate.exposureMin) || !std::isfinite(candidate.exposureMax))
        return false;
    output=candidate;
    return true;
}
}
