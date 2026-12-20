// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Conservative main-view pool inventory, not per-draw/material certification.
#pragma once
#include "firedodo_native_admission.h"

namespace firedodo_native
{
struct DrawFacts
{
    unsigned indices=0,textureSlots=0,shaderMask=0,alphaMode=0;
    bool vertexBuffer=false,pbr=false,legacyMaterial=false,normal=false,specular=false;
    bool rigged=false,textureTransform=false,normalTransform=false,specularTransform=false;
};
struct DrawInventory
{
    static constexpr unsigned limit=4096;
    unsigned candidates=0,nullEntries=0,empty=0,missingGeometry=0;
    unsigned pbr=0,legacyMaterial=0,normal=0,specular=0,rigged=0,multiTexture=0;
    unsigned transformed=0,nonzeroAlphaMode=0;
    std::uint32_t shaderMaskUnion=0;
    std::uint64_t indices=0;
    bool mapAvailable=false,truncated=false;
    bool observe(const DrawFacts* facts)
    {
        if(candidates==limit) { truncated=true; return false; }
        ++candidates;
        if(!facts) { ++nullEntries; return true; }
        const auto& f=*facts;
        indices+=f.indices; empty+=f.indices==0; missingGeometry+=!f.vertexBuffer;
        pbr+=f.pbr; legacyMaterial+=f.legacyMaterial; normal+=f.normal; specular+=f.specular;
        rigged+=f.rigged; multiTexture+=f.textureSlots>1;
        transformed+=f.textureTransform||f.normalTransform||f.specularTransform;
        nonzeroAlphaMode+=f.alphaMode!=0; shaderMaskUnion|=f.shaderMask;
        return true;
    }
};
struct AlphaInventory
{
    static constexpr unsigned groupLimit=1024;
    DrawInventory draws;
    unsigned groups=0,invalidGroups=0,skippedGroups=0,particleGroups=0,riggedGroups=0;
    bool available=false,enabled=false,groupsTruncated=false;
    bool observeGroup(bool valid,bool renderByGroup,bool particle,bool rigged)
    {
        if(groups==groupLimit) { groupsTruncated=true; return false; }
        ++groups;
        if(!valid) { ++invalidGroups; return false; }
        if(!renderByGroup) { ++skippedGroups; return false; }
        particleGroups+=particle; riggedGroups+=rigged;
        return true;
    }
};
struct FaceInventory
{
    static constexpr unsigned limit=4096;
    unsigned pools=0,emptyPools=0,candidates=0,nullEntries=0,empty=0,missingGeometry=0;
    std::uint64_t listed=0,indices=0,vertices=0;
    bool truncated=false;
    bool observe(bool valid,unsigned indexCount,unsigned vertexCount,bool buffer)
    {
        if(candidates==limit) { truncated=true; return false; }
        ++candidates;
        if(!valid) { ++nullEntries; return true; }
        indices+=indexCount; vertices+=vertexCount;
        empty+=indexCount==0; missingGeometry+=!buffer;
        return true;
    }
};
struct PoolInventory
{
    // Source classification only: an empty list cannot rule out special rendering.
    struct SpecialPool { unsigned pools=0,facePools=0,nonempty=0; std::uint64_t listed=0; };
    SpecialPool special[7]; // terrain, avatar, control avatar, legacy sky, WL sky, tree, other
    Id frame=0,epoch=0;
    std::uint32_t required=0;
    unsigned enabledPools=0,unknownPools=0;
    DrawInventory draws;
    AlphaInventory alpha;
    FaceInventory faces;
    Id certifiedFrame=0,certifiedEpoch=0;
    std::uint32_t certifiedPassesMask=0;
    bool certifiedPassesComplete=false;

    bool certifyFramePassesComplete(Id f,Id e,std::uint32_t passesMask) noexcept
    {
        if(!f || !e || f!=frame || e!=epoch || (passesMask&~knownCoverage)!=0u)
        {
            certifiedFrame=0;
            certifiedEpoch=0;
            certifiedPassesMask=0;
            certifiedPassesComplete=false;
            return false;
        }
        certifiedFrame=f;
        certifiedEpoch=e;
        certifiedPassesMask=passesMask;
        const std::uint32_t mandatory=required|Ui|Hud|PostEffects;
        certifiedPassesComplete=((mandatory&~certifiedPassesMask)==0u);
        return complete();
    }
    bool certifyFramePassesComplete(std::uint32_t passesMask) noexcept
    {
        return certifyFramePassesComplete(frame,epoch,passesMask);
    }
    void invalidatePassCertification() noexcept
    {
        certifiedFrame=0;
        certifiedEpoch=0;
        certifiedPassesMask=0;
        certifiedPassesComplete=false;
    }
    // Pool presence alone never certifies a frame until explicit pass-level
    // certification (including Ui, Hud, and PostEffects) matches (frame, epoch)
    // and all observed draw/alpha/face inventories are untruncated and valid.
    bool complete() const noexcept
    {
        if(!frame || !epoch || enabledPools==0 || unknownPools!=0)
            return false;
        if(draws.truncated || draws.nullEntries!=0 || draws.missingGeometry!=0)
            return false;
        if(alpha.groupsTruncated || alpha.invalidGroups!=0 ||
           alpha.draws.truncated || alpha.draws.nullEntries!=0 || alpha.draws.missingGeometry!=0)
            return false;
        if(faces.truncated || faces.nullEntries!=0 || faces.missingGeometry!=0)
            return false;
        if(!certifiedPassesComplete)
            return false;
        if((certifiedFrame!=0 && certifiedFrame!=frame) ||
           (certifiedEpoch!=0 && certifiedEpoch!=epoch))
            return false;
        const std::uint32_t mandatory=required|Ui|Hud|PostEffects;
        if((certifiedPassesMask&~knownCoverage)!=0u || (mandatory&~certifiedPassesMask)!=0u)
            return false;
        return true;
    }
    void apply(AdmissionInput& input) const
    {
        input.inventoryFrame=frame; input.inventoryEpoch=epoch;
        input.inventoryComplete=complete(); input.required=required;
        // Never overwrite caller's resource readiness or supported coverage.
    }
};
template<class Pool> inline void observeSpecialPool(PoolInventory& out,unsigned type,bool facePool,std::uint64_t listed)
{
    unsigned slot=6;
    switch(type) {
    case Pool::POOL_TERRAIN: slot=0; break;
    case Pool::POOL_AVATAR: slot=1; break;
    case Pool::POOL_CONTROL_AV: slot=2; break;
    case Pool::POOL_SKY: slot=3; break;
    case Pool::POOL_WL_SKY: slot=4; break;
    case Pool::POOL_TREE: slot=5; break;
    default: break;
    }
    auto& s=out.special[slot];
    ++s.pools; s.facePools+=facePool;
    if(facePool) { s.listed+=listed; s.nonempty+=listed!=0; }
}
// Template uses actual LLDrawPool enum names in the viewer, with a matching
// symbolic fixture in offline tests; no duplicated numeric pool IDs.
template<class Pool> inline void observePool(PoolInventory& out,unsigned type)
{
    ++out.enabledPools;
    switch(type) {
    case Pool::POOL_SIMPLE: case Pool::POOL_FULLBRIGHT: case Pool::POOL_BUMP:
    case Pool::POOL_MATERIALS: out.required|=Opaque; break;
    case Pool::POOL_ALPHA_MASK: case Pool::POOL_FULLBRIGHT_ALPHA_MASK:
    case Pool::POOL_GRASS: case Pool::POOL_TREE: out.required|=Opaque|Alpha; break;
    case Pool::POOL_GLTF_PBR: out.required|=Opaque|Pbr; break;
    case Pool::POOL_GLTF_PBR_ALPHA_MASK: out.required|=Opaque|Alpha|Pbr; break;
    case Pool::POOL_ALPHA: case Pool::POOL_ALPHA_PRE_WATER:
    case Pool::POOL_ALPHA_POST_WATER: out.required|=Alpha; break;
    case Pool::POOL_TERRAIN: out.required|=Terrain; break;
    case Pool::POOL_AVATAR: case Pool::POOL_CONTROL_AV: out.required|=Avatar; break;
    case Pool::POOL_SKY: case Pool::POOL_WL_SKY: out.required|=Sky; break;
    case Pool::POOL_WATER: case Pool::POOL_VOIDWATER:
    case Pool::POOL_WATEREXCLUSION: out.required|=Water; break;
    case Pool::POOL_GLOW: out.required|=PostEffects; break;
    default: ++out.unknownPools; break;
    }
}
// Main/render-thread access only. Frame identity must be checked before use;
// reflection/shadow/snapshot passes must not overwrite the main-view sample.
inline PoolInventory& mainViewPoolInventory()
{
    static PoolInventory inventory;
    return inventory;
}
}
