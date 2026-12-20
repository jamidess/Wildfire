// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstdint>

namespace firedodo_native
{
// Ordinary reflection-map filtering, as defined by LLReflectionMapManager.
// This describes the witnessed 4R auxiliary-target profile only. A scaled
// auxiliary target needs its own captured dimensions; it is never resampled
// into this contract implicitly. Hero/mirror filtering is a separate profile.
struct ReflectionProbeFilterConfig
{
    std::uint32_t resolution=128;
    bool hdr=true;
    static constexpr std::uint32_t minResolution=64,maxResolution=512;
    static constexpr std::uint32_t irradianceResolution=16;
    static constexpr std::uint32_t radianceFilterSamples=32,irradianceFilterSamples=32;
    bool valid() const
    {
        return resolution>=minResolution && resolution<=maxResolution &&
            (resolution&(resolution-1))==0;
    }
    std::uint32_t sourceResolution() const { return valid()?resolution*4:0; }
    std::uint32_t mipLevels() const
    {
        if(!valid())return 0;
        std::uint32_t result=0;for(auto size=resolution;size>1;size>>=1)++result;
        return result;
    }
    std::uint32_t mipResolution(std::uint32_t mip) const
    { return mip<mipLevels()?resolution>>mip:0; }
    float maxLOD() const { return valid()?static_cast<float>(mipLevels()-1):0.f; }
    float gaussianResScale() const { return valid()?1.f/static_cast<float>(resolution*2):0.f; }
    // One reused packed horizontal target, one reused half vertical target,
    // scratch/radiance packed cubes and one packed irradiance cube. Original
    // native input faces are borrowed/retained and charged by their producer.
    // This is logical texel payload, not heap alignment or measured residency.
    std::uint64_t ownedTextureBytes() const
    {
        if(!valid())return 0;
        std::uint64_t result=std::uint64_t(sourceResolution())*sourceResolution()*12;
        for(std::uint32_t mip=0;mip<mipLevels();++mip)
            result+=std::uint64_t(mipResolution(mip))*mipResolution(mip)*6*4*2;
        return result+std::uint64_t(irradianceResolution)*irradianceResolution*6*4;
    }
};

// Row-major first three rows of LLCoordFrame::getOpenGLRotation for the
// original sClipToCubeLookVecs/sClipToCubeUpVecs. Applying these to (x,y,-1)
// preserves the stock unnormalised varying used by irradianceGenF.
inline std::array<float,12> reflectionProbeFilterFaceRotation(std::uint32_t face)
{
    constexpr std::array<std::array<float,12>,6> rotations{{
        {{0,0,-1,0, 0,-1,0,0, -1,0,0,0}},
        {{0,0,1,0, 0,-1,0,0, 1,0,0,0}},
        {{1,0,0,0, 0,0,-1,0, 0,1,0,0}},
        {{1,0,0,0, 0,0,1,0, 0,-1,0,0}},
        {{1,0,0,0, 0,-1,0,0, 0,0,-1,0}},
        {{-1,0,0,0, 0,-1,0,0, 0,0,1,0}}
    }};
    return face<rotations.size()?rotations[face]:std::array<float,12>{};
}
}
