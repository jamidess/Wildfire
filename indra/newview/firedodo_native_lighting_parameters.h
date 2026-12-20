// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cmath>

namespace firedodo_native
{
// Bounded atmospheric packet shared by the private geometry consumers.
// It intentionally contains no shader, API, texture, or allocation ownership.
struct TerrainLightingParameters
{
    std::array<float,3> lightDirection{{0.f,0.f,1.f}};
    std::array<float,3> sunlight{{1.f,1.f,1.f}};
    std::array<float,3> ambient{{0.f,0.f,0.f}};
    std::array<float,3> lightNorm{{0.f,1.f,0.f}};
    std::array<float,3> blueDensity{{0.f,0.f,0.f}};
    float preExposure=1.f;
    float classicMode=0.f;
    float skyAmbientScale=1.f;
    float skySunlightScale=1.f;
    float cloudShadow=0.f;
    float hazeDensity=0.f;
    float densityMultiplier=0.f;
    float maxY=1.f;
    float ssaoIrradianceScale=0.6f;
    float ssaoIrradianceMax=0.18f;
    float ssaoEffectValue=0.8f;
    float ssaoEffectSaturation=1.f;

    bool valid() const
    {
        float lengthSquared=0;
        for(float value:lightDirection)
        {
            if(!std::isfinite(value)) return false;
            lengthSquared+=value*value;
        }
        if(!std::isfinite(lengthSquared) || std::abs(lengthSquared-1.f)>.002f ||
           !std::isfinite(preExposure) || preExposure<=0 || preExposure>64.f) return false;
        for(float value:sunlight)
            if(!std::isfinite(value) || value<0 || value>64.f) return false;
        for(float value:ambient)
            if(!std::isfinite(value) || value<0 || value>64.f) return false;
        for(float value:lightNorm)
            if(!std::isfinite(value) || value<-1.f || value>1.f) return false;
        for(float value:blueDensity)
            if(!std::isfinite(value) || value<0 || value>64.f) return false;
        if((classicMode!=0.f && classicMode!=1.f) || !std::isfinite(skyAmbientScale) ||
           skyAmbientScale<0 || skyAmbientScale>64.f || !std::isfinite(skySunlightScale) ||
           skySunlightScale<0 || skySunlightScale>64.f || !std::isfinite(cloudShadow) ||
           cloudShadow<0 || cloudShadow>1.f || !std::isfinite(hazeDensity) ||
           hazeDensity<0 || hazeDensity>64.f || !std::isfinite(densityMultiplier) ||
           densityMultiplier<0 || densityMultiplier>64.f || !std::isfinite(maxY) ||
           maxY<=0 || maxY>1000000.f || !std::isfinite(ssaoIrradianceScale) ||
           ssaoIrradianceScale<0 || ssaoIrradianceScale>64.f ||
           !std::isfinite(ssaoIrradianceMax) || ssaoIrradianceMax<0 ||
           ssaoIrradianceMax>64.f || !std::isfinite(ssaoEffectValue) ||
           ssaoEffectValue<0 || ssaoEffectValue>64.f ||
           !std::isfinite(ssaoEffectSaturation) || ssaoEffectSaturation<0 ||
           ssaoEffectSaturation>64.f) return false;
        return true;
    }
};
}
