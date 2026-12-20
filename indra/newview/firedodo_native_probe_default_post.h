// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Original default-source post-pass observations; no rendered image payloads.
#pragma once
#include "firedodo_native_alpha_blend.h"
#include "firedodo_native_lighting_parameters.h"
#include "firedodo_native_water_haze.h"
#include "firedodo_native_probe_light_clip.h"
#include "firedodo_native_terrain_lighting.h"

namespace firedodo_native
{
struct ProbeDefaultAtmosphereSnapshot
{
    Id frame=0;
    Extent extent{},checkpointExtent{};
    bool observed=false,enabled=false;
    TerrainLightingParameters lighting;
    AlphaBlendAtmosphereParameters atmosphere;
    std::array<float,16> inverseProjection{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    std::array<float,4> waterPlane{};
    WaterSceneSampler depthSampler;
    WaterSceneSampling copySampling;
    bool validFor(Id expected,Extent sourceExtent) const
    {
        if(!observed || !frame || frame!=expected || extent.width!=sourceExtent.width ||
            extent.height!=sourceExtent.height || !extent.valid())return false;
        if(!enabled)return !checkpointExtent.valid() && !copySampling.captured;
        if(!checkpointExtent.valid() || checkpointExtent.width>4096 || checkpointExtent.height>4096 ||
            !copySampling.captured || copySampling.depthUnused || !copySampling.valid() ||
            !depthSampler.valid() || !lighting.valid() || lighting.preExposure!=1.f ||
            !atmosphere.valid() || !waterHazeMatrixValid(inverseProjection))return false;
        float length=0;
        for(unsigned axis=0;axis<4;++axis){if(!std::isfinite(waterPlane[axis]))return false;
            if(axis<3)length+=waterPlane[axis]*waterPlane[axis];}
        return std::isfinite(length) && std::abs(length-1.f)<=.001f;
    }
};

struct ProbeDefaultWaterHazeSnapshot
{
    bool observed=false;
    WaterHazeSnapshot snapshot;
    Extent checkpointExtent{},exclusionExtent{};
    WaterSceneSampling copySampling;
    bool validFor(Id frame,Extent extent) const
    {
        if(!observed || !snapshot.ready() || snapshot.identity().frame!=frame ||
            snapshot.extent().width!=extent.width || snapshot.extent().height!=extent.height)return false;
        if(!snapshot.parameters().enabled)return !checkpointExtent.valid() && !copySampling.captured;
        return checkpointExtent.valid() && checkpointExtent.width<=4096 && checkpointExtent.height<=4096 &&
            exclusionExtent.valid() && exclusionExtent.width<=4096 && exclusionExtent.height<=4096 &&
            copySampling.captured && !copySampling.depthUnused && copySampling.valid();
    }
};

struct ProbeDefaultPostSnapshot
{
    ProbeDefaultAtmosphereSnapshot atmosphere;
    ProbeDefaultWaterHazeSnapshot waterHaze;
    bool localLightsObserved=false;
    std::size_t localLightDraws=0;
    // Keep every physical submission in the census. Only an independently
    // recomputable homogeneous clip proof can establish zero fragment work.
    std::vector<ProbeLightClipProof> clippedLocalLights;
    TerrainPointLightSnapshot pointLights;
    TerrainSpotLightSnapshot spotLights;
    static constexpr std::size_t maxClippedLocalLights=4096;
    bool validFor(Id frame,Extent extent) const
    {
        if(!localLightsObserved ||
            clippedLocalLights.size()>maxClippedLocalLights ||
            pointLights.lights.size()>TerrainPointLightSnapshot::maxLights ||
            spotLights.lights.size()>TerrainSpotLightSnapshot::maxBatchLights ||
            localLightDraws!=clippedLocalLights.size()+pointLights.lights.size()+spotLights.lights.size() ||
            (!pointLights.lights.empty() && !pointLights.valid()) ||
            (!spotLights.lights.empty() ?
                (!spotLights.batched() || spotLights.hasShadows() || !spotLights.valid()) :
                (spotLights.batched() || spotLights.projector.resource || spotLights.projector.revision ||
                    !spotLights.projector.mips.empty() || spotLights.shadowChannel!=-1)))return false;
        for(const auto& proof:clippedLocalLights)
            if(!probeLightClipProvenEmpty(proof,frame,extent))return false;
        return atmosphere.validFor(frame,extent) && waterHaze.validFor(frame,extent);
    }
};
}
