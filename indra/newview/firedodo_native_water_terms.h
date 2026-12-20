// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace firedodo_native
{
// Diagnostic values are captured before output storage/clamping. Reflected RGB
// already includes Fresnel, probe scale and the radiance factor; do not apply
// those twice. This reconstructs native composition, not production term parity.
struct WaterColorTerms
{
    std::array<float,4> refraction{},direct{},reflection{};
    bool valid() const
    {
        for(const auto& term:{refraction,direct,reflection})
            for(float value:term) if(!std::isfinite(value)) return false;
        for(float value:preClamp()) if(!std::isfinite(value)) return false;
        return refraction[3]>=0 && refraction[3]<=1 && direct[3]>=0 && direct[3]<=1 &&
            reflection[3]>=0;
    }
    std::array<float,3> preClamp() const
    {
        std::array<float,3> result{};
        for(unsigned c=0;c<3;++c) {
            const float lit=(refraction[c]*(1-direct[3])+direct[c])+reflection[c];
            result[c]=refraction[c]*(1-refraction[3])+lit*refraction[3];
        }
        return result;
    }
    std::array<float,3> clamped() const
    {
        auto result=preClamp();
        for(float& value:result) value=std::clamp(value,0.f,1.f);
        return result;
    }
};
}
