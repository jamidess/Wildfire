// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_lighting_parameters.h"
#include "firedodo_native_frame.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
enum class WaterLightingCheck { Ready, Missing, InvalidIdentity, InvalidData };

// Additional production-water input, read from the active shader, not a default.
struct WaterAtmosphereParameters
{
    float distanceMultiplier=1.f;
    bool valid() const { return std::isfinite(distanceMultiplier) &&
        distanceMultiplier>=0.f && distanceMultiplier<=64.f; }
};

// Read-only description of the live reflection-probe policy at the water
// boundary. This deliberately does not claim ownership of either cube-map
// array or the probe-volume uniform block; those are separate later gates.
struct WaterReflectionPolicy
{
    bool enabled=false;
    bool radianceAvailable=false;
    bool irradianceAvailable=false;
    bool autoAdjustLegacy=false;
    std::uint32_t level=0;
    std::uint32_t detail=0;
    std::uint32_t resolution=0;
    std::uint32_t configuredCapacity=0;
    std::uint32_t activeMaps=0;
    float ambiance=0.f;
    float maxProbeLod=0.f;
    float maxLocalLightAmbiance=0.f;
    // The class2 reflection helper samples the original procedural CPU cube,
    // independently of the configured (inactive) class3 probe manager.
    bool class2CpuSky=false;

    bool valid() const
    {
        return (!class2CpuSky || (!enabled && radianceAvailable && !irradianceAvailable &&
                maxProbeLod==0.f && ambiance<=10.f)) &&
            level<=3 && detail<=2 && resolution>=16 && resolution<=2048 &&
            configuredCapacity>=1 && configuredCapacity<=256 && activeMaps<=256 &&
            std::isfinite(ambiance) && ambiance>=0.f && ambiance<=64.f &&
            std::isfinite(maxProbeLod) && maxProbeLod>=0.f && maxProbeLod<=16.f &&
            std::isfinite(maxLocalLightAmbiance) && maxLocalLightAmbiance>=0.f &&
            maxLocalLightAmbiance<=64.f;
    }
};

class WaterLightingSnapshot
{
public:
    WaterLightingCheck capture(Id frame,Id revision,
        const TerrainLightingParameters& lighting,const WaterReflectionPolicy& policy,
        const std::array<float,9>* environmentTransform=nullptr,
        const WaterAtmosphereParameters* productionAtmosphere=nullptr)
    {
        clear();
        if(!frame || !revision) return WaterLightingCheck::InvalidIdentity;
        if(!lighting.valid() || !policy.valid()) return WaterLightingCheck::InvalidData;
        if(productionAtmosphere && !productionAtmosphere->valid()) return WaterLightingCheck::InvalidData;
        mFrame=frame; mRevision=revision; mLighting=lighting; mPolicy=policy;
        if(productionAtmosphere) { mProductionAtmosphere=*productionAtmosphere;
            mHasProductionAtmosphere=true; }
        if(environmentTransform) mEnvironmentTransform=*environmentTransform;
        for(float value:mEnvironmentTransform)
            if(!std::isfinite(value)) { clear(); return WaterLightingCheck::InvalidData; }
        return WaterLightingCheck::Ready;
    }

    void clear()
    {
        mFrame=mRevision=0; mLighting={}; mPolicy={};
        mProductionAtmosphere={}; mHasProductionAtmosphere=false;
        mEnvironmentTransform={{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f}};
    }

    bool ready() const
    {
        return mFrame && mRevision && mLighting.valid() && mPolicy.valid() &&
            (!mHasProductionAtmosphere || mProductionAtmosphere.valid());
    }

    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    const TerrainLightingParameters& lighting() const { return mLighting; }
    const WaterReflectionPolicy& policy() const { return mPolicy; }
    bool hasProductionAtmosphere() const { return ready() && mHasProductionAtmosphere; }
    const WaterAtmosphereParameters& productionAtmosphere() const { return mProductionAtmosphere; }
    const std::array<float,9>& environmentTransform() const { return mEnvironmentTransform; }

    std::uint64_t contentHash() const
    {
        std::uint64_t hash=1469598103934665603ull;
        const auto bytes=[&hash](const void* data,std::size_t count)
        {
            const auto* value=static_cast<const std::uint8_t*>(data);
            for(std::size_t index=0;index<count;++index)
            {
                hash^=value[index]; hash*=1099511628211ull;
            }
        };
        bytes(&mFrame,sizeof(mFrame)); bytes(&mRevision,sizeof(mRevision));
        bytes(mLighting.lightDirection.data(),sizeof(float)*mLighting.lightDirection.size());
        bytes(mLighting.sunlight.data(),sizeof(float)*mLighting.sunlight.size());
        bytes(mLighting.ambient.data(),sizeof(float)*mLighting.ambient.size());
        bytes(mLighting.lightNorm.data(),sizeof(float)*mLighting.lightNorm.size());
        bytes(mLighting.blueDensity.data(),sizeof(float)*mLighting.blueDensity.size());
        const float lightingScalars[]={mLighting.preExposure,mLighting.classicMode,
            mLighting.skyAmbientScale,mLighting.skySunlightScale,mLighting.cloudShadow,
            mLighting.hazeDensity,mLighting.densityMultiplier,mLighting.maxY,
            mLighting.ssaoIrradianceScale,mLighting.ssaoIrradianceMax,
            mLighting.ssaoEffectValue,mLighting.ssaoEffectSaturation};
        bytes(lightingScalars,sizeof(lightingScalars));
        const std::uint8_t flags[]={static_cast<std::uint8_t>(mPolicy.enabled),
            static_cast<std::uint8_t>(mPolicy.radianceAvailable),
            static_cast<std::uint8_t>(mPolicy.irradianceAvailable),
            static_cast<std::uint8_t>(mPolicy.autoAdjustLegacy)};
        bytes(flags,sizeof(flags));
        const std::uint32_t integers[]={mPolicy.level,mPolicy.detail,mPolicy.resolution,
            mPolicy.configuredCapacity,mPolicy.activeMaps};
        bytes(integers,sizeof(integers));
        const float policyScalars[]={mPolicy.ambiance,mPolicy.maxProbeLod,
            mPolicy.maxLocalLightAmbiance};
        bytes(policyScalars,sizeof(policyScalars));
        if(mPolicy.class2CpuSky) {
            const std::uint32_t class2Tag=0x4332534bu;
            bytes(&class2Tag,sizeof(class2Tag));
        }
        bytes(mEnvironmentTransform.data(),sizeof(float)*mEnvironmentTransform.size());
        bytes(&mHasProductionAtmosphere,sizeof(mHasProductionAtmosphere));
        bytes(&mProductionAtmosphere.distanceMultiplier,sizeof(float));
        return hash;
    }

private:
    Id mFrame=0,mRevision=0;
    TerrainLightingParameters mLighting;
    WaterReflectionPolicy mPolicy;
    WaterAtmosphereParameters mProductionAtmosphere;
    bool mHasProductionAtmosphere=false;
    std::array<float,9> mEnvironmentTransform{{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f}};
};
}
