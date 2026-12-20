// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "lldrawpool.h"
#include "llspatialpartition.h"
#include "llvoavatar.h"
#include "pipeline.h"

#include <limits>

namespace firedodo_native
{
// Candidate routing only: this does not upload palettes, change culling/binds,
// submit a native draw, or establish that the avatar contributes any pixels.
struct AvatarPoolCandidateCounts
{
    U64 draws=0,indices=0,selfDraws=0,controlDraws=0,otherAvatarDraws=0;
    U64 noAvatarDraws=0,missingSkinInfo=0,nullDraws=0,emptyDraws=0;

    void observe(const LLDrawInfo* draw)
    {
        if(!draw) { ++nullDraws; return; }
        if(!draw->mCount) { ++emptyDraws; return; }
        ++draws; indices+=draw->mCount;
        if(draw->mAvatar.isNull()) ++noAvatarDraws;
        else if(draw->mAvatar->isSelf()) ++selfDraws;
        else if(draw->mAvatar->isControlAvatar()) ++controlDraws;
        else ++otherAvatarDraws;
        if(draw->mSkinInfo.isNull()) ++missingSkinInfo;
    }
};

inline void logNativeAvatarPoolCoverageOnce(LLPipeline& pipeline,U64 frame)
{
    static U64 lastFrame=std::numeric_limits<U64>::max();
    if(lastFrame==frame) return;
    lastFrame=frame;

    struct Route { U32 type,pool; const char* name; bool supported; };
    const Route routes[]={
        {LLRenderPass::PASS_SIMPLE_RIGGED,LLDrawPool::POOL_SIMPLE,"PASS_SIMPLE_RIGGED",true},
        {LLRenderPass::PASS_ALPHA_MASK_RIGGED,LLDrawPool::POOL_ALPHA_MASK,"PASS_ALPHA_MASK_RIGGED",true},
        {LLRenderPass::PASS_GLTF_PBR_RIGGED,LLDrawPool::POOL_GLTF_PBR,"PASS_GLTF_PBR_RIGGED",true},
        {LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED,LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK,"PASS_GLTF_PBR_ALPHA_MASK_RIGGED",true},
        {LLRenderPass::PASS_MATERIAL_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_MATERIAL_RIGGED",true},
        {LLRenderPass::PASS_MATERIAL_ALPHA_MASK_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_MATERIAL_ALPHA_MASK_RIGGED",true},
        {LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_MATERIAL_ALPHA_EMISSIVE_RIGGED",true},
        {LLRenderPass::PASS_SPECMAP_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_SPECMAP_RIGGED",true},
        {LLRenderPass::PASS_SPECMAP_MASK_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_SPECMAP_MASK_RIGGED",true},
        {LLRenderPass::PASS_SPECMAP_EMISSIVE_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_SPECMAP_EMISSIVE_RIGGED",true},
        {LLRenderPass::PASS_NORMMAP_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_NORMMAP_RIGGED",true},
        {LLRenderPass::PASS_NORMMAP_MASK_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_NORMMAP_MASK_RIGGED",true},
        {LLRenderPass::PASS_NORMMAP_EMISSIVE_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_NORMMAP_EMISSIVE_RIGGED",true},
        {LLRenderPass::PASS_NORMSPEC_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_NORMSPEC_RIGGED",true},
        {LLRenderPass::PASS_NORMSPEC_MASK_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_NORMSPEC_MASK_RIGGED",true},
        {LLRenderPass::PASS_NORMSPEC_EMISSIVE_RIGGED,LLDrawPool::POOL_MATERIALS,"PASS_NORMSPEC_EMISSIVE_RIGGED",true},
        {LLRenderPass::PASS_FULLBRIGHT_RIGGED,LLDrawPool::POOL_FULLBRIGHT,"PASS_FULLBRIGHT_RIGGED",true},
        {LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED,LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK,"PASS_FULLBRIGHT_ALPHA_MASK_RIGGED",true},
        {LLRenderPass::PASS_FULLBRIGHT_SHINY_RIGGED,LLDrawPool::POOL_BUMP,"PASS_FULLBRIGHT_SHINY_RIGGED",true},
        {LLRenderPass::PASS_SHINY_RIGGED,LLDrawPool::POOL_BUMP,"PASS_SHINY_RIGGED",false},
        {LLRenderPass::PASS_BUMP_RIGGED,LLDrawPool::POOL_BUMP,"PASS_BUMP_RIGGED",true}};

    const auto log=[&](const Route& route,const AvatarPoolCandidateCounts& counts,const char* source)
    {
        LL_INFOS("Firedodo") << "NativeAvatarPoolCoverage frame=" << frame
            << " pass=" << route.name << " nativePath=" << (route.supported?"supported":"missing")
            << " source=" << source << " candidatesOnly=1"
            << " passEnabled=" << pipeline.hasRenderType(route.type)
            << " poolEnabled=" << pipeline.hasRenderType(route.pool)
            << " draws=" << counts.draws << " indices=" << counts.indices
            << " selfDraws=" << counts.selfDraws << " controlDraws=" << counts.controlDraws
            << " otherAvatarDraws=" << counts.otherAvatarDraws
            << " noAvatarDraws=" << counts.noAvatarDraws
            << " missingSkinInfo=" << counts.missingSkinInfo
            << " nullDraws=" << counts.nullDraws << " emptyDraws=" << counts.emptyDraws
            << LL_ENDL;
    };
    for(const auto& route:routes)
    {
        AvatarPoolCandidateCounts counts;
        auto* end=pipeline.endRenderMap(route.type);
        for(auto* it=pipeline.beginRenderMap(route.type);it!=end;)
        {
            counts.observe(*it);
            LLCullResult::increment_iterator(it,end);
        }
        log(route,counts,"render-map");
    }

    // Alpha batches live in per-group draw maps, not the global render map.
    // find() preserves that map and observes both water-side candidates before
    // the alpha renderer's later visibility/depth/palette tests.
    AvatarPoolCandidateCounts alpha;
    const auto groupEnd=pipeline.endRiggedAlphaGroups();
    for(auto it=pipeline.beginRiggedAlphaGroups();it!=groupEnd;++it)
    {
        auto* group=*it;
        if(!group || group->isDead()) continue;
        const auto found=group->mDrawMap.find(LLRenderPass::PASS_ALPHA_RIGGED);
        if(found==group->mDrawMap.end()) continue;
        for(const auto& draw:found->second) alpha.observe(draw.get());
    }
    log({LLRenderPass::PASS_ALPHA_RIGGED,LLDrawPool::POOL_ALPHA,"PASS_ALPHA_RIGGED",false},
        alpha,"rigged-alpha-groups");
}
}
