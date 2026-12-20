// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <cmath>

namespace firedodo_native
{
// Effective main-view softenLightF controls, observed after its actual draw.
// Non-HDRI SKIP_ATMOS sky is decoded once after all sky layers are blended,
// then multiplied by sky_hdr_scale and the deferred classic final_scale.
// HDRI has a separate linear branch and must not use this sRGB decoder.
struct DeferredSkyColorPolicy
{
    Id frameId=0;
    Extent extent{};
    float skyHdrScale=1.f;
    int classicMode=0;

    float deferredScale() const noexcept { return classicMode>0?1.1f:1.f; }
    float scale() const noexcept { return skyHdrScale*deferredScale(); }
    bool valid() const noexcept
    {
        return frameId && frameId!=invalidCompletion && extent.valid() &&
            std::isfinite(skyHdrScale) && skyHdrScale>=0.f && skyHdrScale<=16.f &&
            std::isfinite(scale()) && scale()<=17.6f;
    }
};
}
