// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_inventory.h"
#include "../firedodo_native_inventory_report.h"
static void testNativeInventory()
{
    using namespace firedodo_native;
    FaceInventory faces;
    require(faces.observe(true,6,4,true) && faces.observe(false,99,99,true)
        && faces.observe(true,0,0,false),"face metadata observations");
    require(faces.candidates==3 && faces.nullEntries==1 && faces.empty==1
        && faces.missingGeometry==1 && faces.indices==6 && faces.vertices==4,"face null entries do not invent geometry");
    while(faces.candidates<FaceInventory::limit) require(faces.observe(true,0,0,true),"face budget");
    require(!faces.observe(true,99,99,true) && faces.truncated && faces.indices==6,"face overflow bounded");
    AlphaInventory alpha;
    require(!alpha.observeGroup(false,true,false,false) && alpha.invalidGroups==1,"alpha null/dead/partitionless group refused");
    require(!alpha.observeGroup(true,false,false,false) && alpha.skippedGroups==1,"alpha non-group renderer skipped");
    require(alpha.observeGroup(true,true,true,true) && alpha.particleGroups==1 && alpha.riggedGroups==1,"alpha source partition and rigged list recorded");
    while(alpha.groups<AlphaInventory::groupLimit) require(alpha.observeGroup(true,true,false,false),"alpha group budget");
    require(!alpha.observeGroup(true,true,true,true) && alpha.groupsTruncated && alpha.particleGroups==1,"alpha group overflow bounded");
    require(alpha.draws.candidates==0,"group count does not invent draw calls");
    DrawInventory draws;
    DrawFacts facts; facts.indices=6; facts.vertexBuffer=true;
    facts.pbr=facts.normal=facts.specular=facts.rigged=facts.normalTransform=true;
    facts.textureSlots=3; facts.shaderMask=5; facts.alphaMode=2;
    require(draws.observe(&facts) && draws.observe(nullptr),"draw candidates and null entries observed");
    DrawFacts empty; require(draws.observe(&empty),"empty candidate observed");
    require(draws.candidates==3 && draws.nullEntries==1 && draws.empty==1 && draws.missingGeometry==1 && draws.indices==6,
        "candidate counts do not invent geometry for null entries");
    require(draws.pbr==1 && draws.normal==1 && draws.specular==1 && draws.rigged==1 && draws.multiTexture==1
        && draws.transformed==1 && draws.nonzeroAlphaMode==1 && draws.shaderMaskUnion==5,"material facts retained");
    while(draws.candidates<DrawInventory::limit) require(draws.observe(&facts),"bounded inventory fills");
    const auto count=draws.indices;
    require(!draws.observe(&facts) && draws.truncated && draws.indices==count,"bounded overflow marked without counting unseen candidates");
    struct Pools {
        enum { POOL_SIMPLE,POOL_FULLBRIGHT,POOL_BUMP,POOL_MATERIALS,
            POOL_ALPHA_MASK,POOL_FULLBRIGHT_ALPHA_MASK,POOL_GRASS,POOL_TREE,
            POOL_GLTF_PBR,POOL_GLTF_PBR_ALPHA_MASK,POOL_ALPHA,POOL_ALPHA_PRE_WATER,
            POOL_ALPHA_POST_WATER,POOL_TERRAIN,POOL_AVATAR,POOL_CONTROL_AV,
            POOL_SKY,POOL_WL_SKY,POOL_WATER,POOL_VOIDWATER,POOL_WATEREXCLUSION,POOL_GLOW };
    };
    const std::uint32_t expected[]={Opaque,Opaque,Opaque,Opaque,Opaque|Alpha,Opaque|Alpha,
        Opaque|Alpha,Opaque|Alpha,Opaque|Pbr,Opaque|Alpha|Pbr,Alpha,Alpha,Alpha,Terrain,
        Avatar,Avatar,Sky,Sky,Water,Water,Water,PostEffects};
    for(unsigned type=0;type<22;++type) {
        PoolInventory one; observePool<Pools>(one,type);
        require(one.enabledPools==1 && !one.unknownPools && one.required==expected[type],"viewer pool symbolic mapping");
        require(!one.complete(),"pool presence never certifies full frame");
    }
    PoolInventory inventory; inventory.frame=7;
    const unsigned specialTypes[]={Pools::POOL_TERRAIN,Pools::POOL_AVATAR,Pools::POOL_CONTROL_AV,
        Pools::POOL_SKY,Pools::POOL_WL_SKY,Pools::POOL_TREE,999};
    for(unsigned i=0;i<7;++i) {
        observeSpecialPool<Pools>(inventory,specialTypes[i],true,3);
        observeSpecialPool<Pools>(inventory,specialTypes[i],true,0);
        observeSpecialPool<Pools>(inventory,specialTypes[i],false,99);
        const auto& s=inventory.special[i];
        require(s.pools==3 && s.facePools==2 && s.nonempty==1 && s.listed==3,
            "special source mapping includes empty and non-face pools without invented entries");
    }
    require(!inventory.complete(),"special source presence never certifies coverage");
    observePool<Pools>(inventory,Pools::POOL_SIMPLE);
    observePool<Pools>(inventory,Pools::POOL_ALPHA);
    observePool<Pools>(inventory,999);
    require(inventory.enabledPools==3 && inventory.unknownPools==1 && inventory.required==(Opaque|Alpha),"unknown pool counted without invented coverage");
    AdmissionInput in; in.requested=true; in.frame=7; in.epoch=2;
    in.config={{640,360},{1280,720}}; in.supported=knownCoverage;
    in.sessionReady=in.resourcesReady=in.dlssReady=true;
    inventory.apply(in);
    require(in.supported==knownCoverage && in.resourcesReady,"inventory preserves caller capability evidence");
    require(admit(in).reason==AdmissionReason::StaleInventory,"unbound viewer session remains ineligible");
    inventory.epoch=2; inventory.apply(in);
    require(admit(in).reason==AdmissionReason::IncompleteInventory,"even matching pool snapshot cannot admit native");
    inventory.draws.truncated=true; inventory.alpha.groupsTruncated=true;
    inventory.faces=faces;
    const auto report=inventoryReport(inventory);
    require(report.find("poolSource=wlSky pools=3 facePools=2 nonemptyLists=1 listed=3")!=std::string::npos
        && report.find("specialCoverage=uncertified")!=std::string::npos,"special uncertainty reported");
    require(report.find("NativeInventory v1 frame=7 epoch=2")!=std::string::npos
        && report.find("requiredPoolClasses=opaque,alpha")!=std::string::npos
        && report.find("unknownPools=1")!=std::string::npos,"inventory report identity and coverage");
    require(report.find("complete=false takeover=blocked")!=std::string::npos
        && report.find("truncated=1")!=std::string::npos
        && report.find("candidate-occurrences-not-unique-or-executed-draws")!=std::string::npos,
        "inventory report preserves uncertainty and truncation");
    require(report.find("faceLists pools=0 emptyPools=0 listed=0 candidates=4096 truncated=1")!=std::string::npos
        && report.find("metadataIndices=6 metadataVertices=4")!=std::string::npos,"separate face metadata report");
    std::cout<<"[PASS] Viewer pool inventory: 22 mappings, unknown pools, session identity and incomplete-coverage gate"<<std::endl;
}
