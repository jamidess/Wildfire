// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_sky_texture.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace firedodo_native
{
// Projector-light slice: the full eye-space projector transform, source
// texture and legacy distance/LOD/ambiance terms are retained. Firestorm
// defines spotlight status by a non-null texture ID, so an "untextured
// spotlight" is not a real scene state. Projector shadows are independent
// immutable visibility inputs. projectorParameters.w is -1 for an
// unshadowed projector, otherwise it is Firestorm's additive shadow fade.
struct TerrainSpotLight
{
    std::array<float,3> positionEye{{0.f,0.f,0.f}};
    float radius=0.f;
    std::array<float,3> colorLinear{{0.f,0.f,0.f}};
    float falloff=0.f;
    // Row-major screen/eye-to-projector matrix, consumed as a row vector.
    std::array<float,16> projection{{1,0,0,0, 0,1,0,0,
                                     0,0,1,0, 0,0,0,1}};
    std::array<float,3> projectorNormalEye{{0.f,0.f,-1.f}};
    float ambiance=0.f;
    // Focus distance, far-near projection range and log2 texture-width LOD.
    std::array<float,4> projectorParameters{{0.f,1.f,0.f,-1.f}};
    // Projector frustum origin differs from the light's attenuation center.
    std::array<float,3> projectorOriginEye{{0.f,0.f,0.f}};
    float projectorOriginPadding=0.f;

    bool valid() const
    {
        for(float value:positionEye) if(!std::isfinite(value)) return false;
        for(float value:projectorOriginEye) if(!std::isfinite(value)) return false;
        for(float value:colorLinear)
            if(!std::isfinite(value) || value<0.f || value>64.f) return false;
        for(float value:projection) if(!std::isfinite(value)) return false;
        float normalLength=0.f;
        for(float value:projectorNormalEye)
        {
            if(!std::isfinite(value)) return false;
            normalLength+=value*value;
        }
        for(float value:projectorParameters) if(!std::isfinite(value)) return false;
        return std::isfinite(radius) && radius>.001f && radius<=1000000.f &&
            std::isfinite(falloff) && falloff>=0.f && falloff<=64.f &&
            std::isfinite(ambiance) && ambiance>=0.f && ambiance<=1.f &&
            projectorParameters[0]>=0.f && projectorParameters[0]<=1000000.f &&
            projectorParameters[1]>.001f && projectorParameters[1]<=1000000.f &&
            projectorParameters[2]>=0.f && projectorParameters[2]<=13.f &&
            projectorParameters[3]>=-1.f && projectorParameters[3]<=1.f &&
            std::abs(normalLength-1.f)<.002f;
    }
};

// Routing stays separate from TerrainSpotLight's established GPU layout.
// Several lights can share one immutable projector asset, while every light
// independently selects its current Firestorm shadow channel.
struct TerrainSpotLightBinding
{
    std::uint32_t projectorAsset=0;
    std::int32_t shadowChannel=-1;
};

struct TerrainSpotLightSnapshot
{
    // Legacy packets remain exactly one light. Explicit batches use a separate
    // asset/routing table; twelve independent samplers plus the three common
    // PBR/legacy samplers fit Shader Model 5's sixteen-sampler ceiling.
    static constexpr std::size_t maxLights=1;
    static constexpr std::size_t maxBatchLights=256;
    static constexpr std::size_t maxProjectors=12;
    static constexpr std::uint64_t maxProjectorBytes=64ull*1024*1024;
    std::array<float,16> inverseProjection{{1,0,0,0, 0,1,0,0,
                                            0,0,1,0, 0,0,0,1}};
    std::vector<TerrainSpotLight> lights;
    SkyTextureSnapshot projector;
    // The established one-light boundary retains -1 / B=2 / A=3 semantics.
    int shadowChannel=-1;
    std::vector<SkyTextureSnapshot> projectors;
    std::vector<TerrainSpotLightBinding> bindings;

    bool batched() const { return !projectors.empty() || !bindings.empty(); }
    std::size_t projectorCount() const { return batched()?projectors.size():1; }
    const SkyTextureSnapshot& projectorAt(std::size_t assetIndex) const
    { return batched()?projectors.at(assetIndex):projector; }
    TerrainSpotLightBinding bindingAt(std::size_t lightIndex) const
    { return batched()?bindings.at(lightIndex):TerrainSpotLightBinding{0,shadowChannel}; }
    bool usesShadowSlot(unsigned slot) const
    {
        if(slot>=2) return false;
        const int channel=static_cast<int>(slot)+2;
        if(!batched()) return !lights.empty() && shadowChannel==channel;
        for(const auto& binding:bindings) if(binding.shadowChannel==channel) return true;
        return false;
    }
    bool hasShadows() const { return usesShadowSlot(0) || usesShadowSlot(1); }
    bool valid() const
    {
        if(lights.empty() || lights.size()>(batched()?maxBatchLights:maxLights)) return false;
        for(float value:inverseProjection) if(!std::isfinite(value)) return false;
        for(const auto& light:lights) if(!light.valid()) return false;
        if(!batched())
        {
            if(projector.role!=SkyTextureRole::Environment ||
               projector.validate()!=SkyTextureCheck::Ready) return false;
            if(shadowChannel!=-1 && shadowChannel!=2 && shadowChannel!=3) return false;
            return (shadowChannel<0)==(lights.front().projectorParameters[3]<0.f);
        }
        // Reject ambiguous mixtures, unused assets, and duplicate identities.
        // A capture must publish one canonical owned asset per identity.
        if(shadowChannel!=-1 || projector.resource || projector.revision ||
           !projector.mips.empty() || projectors.empty() || projectors.size()>maxProjectors ||
           bindings.size()!=lights.size()) return false;
        std::array<bool,maxProjectors> referenced{};
        for(std::size_t index=0;index<bindings.size();++index)
        {
            const auto& binding=bindings[index];
            if(binding.projectorAsset>=projectors.size() ||
               (binding.shadowChannel!=-1 && binding.shadowChannel!=2 && binding.shadowChannel!=3) ||
               ((binding.shadowChannel<0)!=(lights[index].projectorParameters[3]<0.f))) return false;
            referenced[binding.projectorAsset]=true;
        }
        std::uint64_t bytes=0;
        for(std::size_t index=0;index<projectors.size();++index)
        {
            const auto& asset=projectors[index];
            if(!referenced[index] || asset.role!=SkyTextureRole::Environment ||
               asset.validate()!=SkyTextureCheck::Ready) return false;
            for(std::size_t previous=0;previous<index;++previous)
                if(projectors[previous].resource==asset.resource &&
                   projectors[previous].revision==asset.revision) return false;
            for(const auto& mip:asset.mips)
            {
                if(mip.bytes.size()>maxProjectorBytes-bytes) return false;
                bytes+=mip.bytes.size();
            }
        }
        return true;
    }
};

// Exact immutable packet matching for a canonical shared projector bank.
// All fields affecting routing, sampling and light contribution participate;
// content bytes are checked even when an external copy reuses an old revision.
inline bool sameTerrainSpotLightSnapshot(const TerrainSpotLightSnapshot& expected,
    const TerrainSpotLightSnapshot& candidate)
{
    if(!expected.valid() || !candidate.valid() || expected.batched()!=candidate.batched() ||
       expected.inverseProjection!=candidate.inverseProjection ||
       expected.lights.size()!=candidate.lights.size() ||
       expected.projectorCount()!=candidate.projectorCount()) return false;
    for(std::size_t index=0;index<expected.lights.size();++index)
    {
        const auto& a=expected.lights[index]; const auto& b=candidate.lights[index];
        const auto routeA=expected.bindingAt(index),routeB=candidate.bindingAt(index);
        if(routeA.projectorAsset!=routeB.projectorAsset || routeA.shadowChannel!=routeB.shadowChannel ||
           a.positionEye!=b.positionEye || a.radius!=b.radius || a.colorLinear!=b.colorLinear ||
           a.falloff!=b.falloff || a.projection!=b.projection ||
           a.projectorNormalEye!=b.projectorNormalEye || a.ambiance!=b.ambiance ||
           a.projectorParameters!=b.projectorParameters || a.projectorOriginEye!=b.projectorOriginEye ||
           a.projectorOriginPadding!=b.projectorOriginPadding) return false;
    }
    for(std::size_t index=0;index<expected.projectorCount();++index)
    {
        const auto& a=expected.projectorAt(index); const auto& b=candidate.projectorAt(index);
        if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
           a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip ||
           a.mips.size()!=b.mips.size()) return false;
        for(std::size_t level=0;level<a.mips.size();++level)
            if(a.mips[level].width!=b.mips[level].width || a.mips[level].height!=b.mips[level].height ||
               a.mips[level].bytes!=b.mips[level].bytes) return false;
    }
    return true;
}
}
