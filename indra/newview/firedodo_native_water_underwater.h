// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>

namespace firedodo_native
{
// Effective linked underWaterF/waterFogF uniforms, owned with one scene frame.
// The eye-space plane and fog color are metadata; no GL scene pixels are used.
struct WaterUnderwaterFogParameters
{
    std::array<float,4> waterPlane{};
    std::array<float,4> fogColor{};
    float density=0.f,ks=1.f;
    bool captured=false;
    bool valid() const noexcept
    {
        if(!captured || !std::isfinite(density) || density<0.f ||
           !std::isfinite(ks) || ks<0.f) return false;
        double normal=0;
        for(unsigned i=0;i<4;++i) {
            if(!std::isfinite(waterPlane[i]) || !std::isfinite(fogColor[i])) return false;
            if(i<3) normal+=double(waterPlane[i])*waterPlane[i];
        }
        return normal>1e-12;
    }
};
}
