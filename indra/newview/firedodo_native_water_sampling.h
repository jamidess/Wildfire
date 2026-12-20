// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstdint>

namespace firedodo_native
{
enum class WaterSceneFilter { Point, Linear };
enum class WaterSceneAddress { Clamp, Repeat, Mirror };
struct WaterSceneSampler
{
    WaterSceneFilter filter=WaterSceneFilter::Linear;
    WaterSceneAddress u=WaterSceneAddress::Clamp,v=WaterSceneAddress::Clamp;
    bool valid() const {
        const auto address=[](WaterSceneAddress value) { return value==WaterSceneAddress::Clamp ||
            value==WaterSceneAddress::Repeat || value==WaterSceneAddress::Mirror; };
        return (filter==WaterSceneFilter::Point || filter==WaterSceneFilter::Linear) && address(u) && address(v);
    }
};
struct WaterSceneSampling
{
    // Scene color, depth and exclusion respectively. Defaults preserve existing
    // native fixtures/gates; measured production comparisons require captured=1.
    std::array<WaterSceneSampler,3> samplers{};
    bool captured=false;
    // The stock underwater fragment has no scene-depth sampler. Its inactive
    // descriptor uses neutral metadata; capture never queries a guessed unit.
    bool depthUnused=false;
    bool valid() const { for(const auto& sampler:samplers) if(!sampler.valid()) return false; return true; }
};

// Admit single-level non-comparison RT sampling with clamp, repeat or mirror.
// Reject mixed/minifying/mip/legacy-border states rather than
// silently approximating them. Constants are GL enums without a GL dependency.
inline bool waterSceneSamplerFromGL(std::uint32_t minFilter,std::uint32_t magFilter,
    std::uint32_t wrapS,std::uint32_t wrapT,int baseLevel,std::uint32_t compareMode,
    float anisotropy,WaterSceneSampler& output)
{
    output={};
    if(minFilter!=magFilter || (minFilter!=0x2600 && minFilter!=0x2601) ||
       baseLevel!=0 || compareMode!=0 || anisotropy!=1.f)
        return false;
    WaterSceneSampler candidate;
    candidate.filter=minFilter==0x2600?WaterSceneFilter::Point:WaterSceneFilter::Linear;
    const auto address=[](std::uint32_t value,WaterSceneAddress& result) {
        switch(value) {
            case 0x812f: result=WaterSceneAddress::Clamp; return true;
            case 0x2901: result=WaterSceneAddress::Repeat; return true;
            case 0x8370: result=WaterSceneAddress::Mirror; return true;
            default: return false;
        }
    };
    if(!address(wrapS,candidate.u) || !address(wrapT,candidate.v)) return false;
    output=candidate;
    return true;
}
}
