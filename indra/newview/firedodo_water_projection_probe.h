// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>

namespace firedodo_native
{
// Literal GL UV.xy, fetched depth.z, coverage.w. No texture sampling here.
using WaterProjectionInputs=std::array<std::array<float,4>,3>;
// Signed NDC-Z, homogeneous Z, homogeneous W, production reconstructed Z.
using WaterProjectionSamples=WaterProjectionInputs;
inline bool validWaterProjectionInputs(const WaterProjectionInputs& inputs)
{
    for(const auto& p:inputs) {
        for(float v:p) if(!std::isfinite(v)) return false;
        if(p[2]<0 || p[2]>1 || p[3]!=1) return false;
    }
    return true;
}
inline bool validWaterProjectionSamples(const WaterProjectionSamples& samples)
{
    for(const auto& p:samples) {
        for(float v:p) if(!std::isfinite(v)) return false;
        if(p[0]<-1 || p[0]>1 || p[2]==0) return false;
    }
    return true;
}
}
