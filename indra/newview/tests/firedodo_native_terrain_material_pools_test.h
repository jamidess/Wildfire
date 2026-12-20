// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_resources_test.h"
#include "../firedodo_native_terrain_renderer.h"

namespace firedodo_native_test
{
inline TerrainDrawMatrices terrainPoolMatrices()
{
    TerrainDrawMatrices matrices;
    matrices.modelViewProjection=matrices.modelView=matrices.normalTransform=
        {{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    return matrices;
}

inline TerrainSnapshot terrainPoolFixture(bool second,float depth=.6f,
    float halfWidth=1.f,float planeOffset=-1.f,bool changedTexture=false,Id frame=511)
{
    TerrainMaterialState material;
    material.objectPlaneS={{0,0,0,planeOffset<0?(second?.75f:.25f):planeOffset}};
    material.objectPlaneT={{0,0,0,.5f}};
    std::array<TerrainTexture,5> textures;
    const TerrainTextureRole roles[]={TerrainTextureRole::LegacyDetail0,
        TerrainTextureRole::LegacyDetail1,TerrainTextureRole::LegacyDetail2,
        TerrainTextureRole::LegacyDetail3,TerrainTextureRole::AlphaRamp};
    for(unsigned index=0;index<textures.size();++index)
    {
        auto& texture=textures[index]; texture.resource=600+(second?10:0)+index;
        texture.role=roles[index]; texture.filter=TerrainTextureFilter::Point;
        TerrainTextureMip mip; mip.height=1;
        if(index<4)
        {
            mip.width=2;
            // Distinct textures AND constant object-plane coordinates make
            // accidental reuse of either first-pool input visibly wrong.
            if(second) mip.bytes={0,255,0,255, 0,0,255,255};
            else mip.bytes={255,0,0,255, 0,255,255,255};
            if(second && changedTexture) mip.bytes={0,255,0,255, 255,255,0,255};
        }
        else
        {
            mip.width=1; mip.bytes={255,0,0,0};
            texture.u=texture.v=TerrainTextureWrap::Clamp;
            texture.swizzle={{TerrainTextureComponent::Zero,TerrainTextureComponent::Zero,
                TerrainTextureComponent::Zero,TerrainTextureComponent::Red}};
        }
        texture.mips.push_back(std::move(mip));
        texture.revision=terrainTextureContentRevision(texture);
    }
    std::array<TerrainVertex,4> vertices;
    vertices[0].position={{-halfWidth,-1,depth}};
    vertices[1].position={{-halfWidth,1,depth}};
    vertices[2].position={{halfWidth,-1,depth}};
    vertices[3].position={{halfWidth,1,depth}};
    for(auto& vertex:vertices) vertex.uv1={{.5f,.5f}};
    const std::array<std::uint32_t,6> indices{{0,1,2,2,1,3}};
    TerrainDrawSource draw; draw.resource=700+(second?1:0); draw.revision=1;
    draw.vertices=vertices.data(); draw.vertexCount=vertices.size();
    draw.indices=indices.data(); draw.indexCount=indices.size();
    draw.selectedIndexCount=static_cast<std::uint32_t>(indices.size());
    TerrainSnapshot snapshot;
    require(snapshot.capture({frame,1,800,1},material,textures.data(),textures.size(),&draw,1)
        ==TerrainCheck::Ready,"two-material terrain fixture captures owned input");
    return snapshot;
}

inline TerrainSnapshot terrainPoolAggregate(float secondOffset=-1.f,bool changedTexture=false)
{
    auto first=terrainPoolFixture(false);
    auto second=terrainPoolFixture(true,.2f,.5f,secondOffset,changedTexture);
    require(first.appendMaterialPools(second)==TerrainCheck::Ready,
        "native terrain includes independently owned incompatible material pool");
    second.clear();
    require(first.materialBatchCount()==2 && first.draws().size()==2 &&
        first.draws()[0].materialBatch==0 && first.draws()[1].materialBatch==1 &&
        first.texturesAt(1)[0].mips[0].bytes[7]==255 &&
        first.materialAt(1).objectPlaneS[3]==(secondOffset<0?.75f:secondOffset),
        "combined terrain owns every material input after producer destruction");
    return first;
}

inline void runTerrainMaterialPools(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto initial=terrainPoolAggregate();
    const auto draws=initial.draws().size(),vertices=initial.vertices().size();
    const auto bytes=initial.textureBytes();
    auto stale=terrainPoolFixture(true,.2f,.5f,-1.f,false,512);
    require(initial.appendMaterialPools(stale)==TerrainCheck::InvalidIdentity &&
        initial.ready() && initial.draws().size()==draws &&
        initial.vertices().size()==vertices && initial.textureBytes()==bytes,
        "stale terrain append preserves the prior complete generation atomically");
    auto bounded=terrainPoolFixture(false);
    const auto extra=terrainPoolFixture(true);
    for(std::size_t batch=1;batch<TerrainSnapshot::maxMaterialBatches;++batch)
        require(bounded.appendMaterialPools(extra)==TerrainCheck::Ready,
            "bounded terrain material batch append");
    require(bounded.appendMaterialPools(extra)==TerrainCheck::Limit && bounded.ready() &&
        bounded.materialBatchCount()==TerrainSnapshot::maxMaterialBatches &&
        bounded.draws().size()==TerrainSnapshot::maxMaterialBatches,
        "terrain material limit rejects overflow without dropping prior pools");
    bounded.clear();

    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    TerrainRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,initial)),
        "native terrain multi-material renderer creation");
    const auto render=[&](TerrainSnapshot source,std::array<float,3> center,float centerDepth,
        bool checkOutside,unsigned builds)
    {
        TerrainFrameView view; view.width=view.height=16;
        view.matrices.assign(source.draws().size(),terrainPoolMatrices());
        require(SUCCEEDED(renderer.record(source,view)),
            "multi-material terrain records exact per-draw bindings");
        CloudReadback color,depth;
        require(SUCCEEDED(color.create(device,renderer.output(0),16,16)) &&
            SUCCEEDED(color.record(renderer.readbackCommands(),renderer.output(0))) &&
            SUCCEEDED(depth.create(device,renderer.depthOutput(),16,16)) &&
            SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),
            "multi-material terrain typed readback commands");
        source.clear();
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),
            "multi-material terrain retires after all caller packets are destroyed");
        std::vector<float> colors,depths;
        require(SUCCEEDED(color.copyRgba32f(colors)) && SUCCEEDED(depth.copyR32f(depths)),
            "multi-material terrain exact color and depth readback");
        const std::size_t pixel=8*16+8;
        for(unsigned component=0;component<3;++component)
            require(std::abs(colors[pixel*4+component]-center[component])<1e-6f,
                "each terrain material uses its own texture and object-plane transform");
        require(colors[pixel*4+3]==0 && std::abs(depths[pixel]-centerDepth)<1e-6f,
            "terrain material pools share exact nearest/equal depth testing");
        if(checkOutside)
        {
            const std::size_t outside=8*16+2;
            require(colors[outside*4]==1 && colors[outside*4+1]==0 &&
                colors[outside*4+2]==0 && std::abs(depths[outside]-.6f)<1e-6f,
                "first region remains rendered outside nearer second-region overlap");
        }
        require(renderer.resourceBuilds()==builds && renderer.targetGenerations()==1,
            "all-batch content cache refreshes without rebuilding shared targets");
    };
    initial.clear();
    render(terrainPoolAggregate(),{{0,0,1}},.2f,true,1);
    render(terrainPoolAggregate(),{{0,0,1}},.2f,true,1);
    render(terrainPoolAggregate(.25f),{{0,1,0}},.2f,true,2);
    render(terrainPoolAggregate(-1.f,true),{{1,1,0}},.2f,true,3);

    auto equal=terrainPoolFixture(false,.4f);
    const auto equalSecond=terrainPoolFixture(true,.4f);
    require(equal.appendMaterialPools(equalSecond)==TerrainCheck::Ready,
        "equal-depth two-material aggregation");
    render(std::move(equal),{{0,0,1}},.4f,false,4);
    auto reverse=equalSecond;
    const auto equalFirst=terrainPoolFixture(false,.4f);
    require(reverse.appendMaterialPools(equalFirst)==TerrainCheck::Ready,
        "reversed equal-depth terrain aggregation");
    render(std::move(reverse),{{1,0,0}},.4f,false,5);
    auto fartherLast=terrainPoolFixture(true,.2f);
    const auto farther=terrainPoolFixture(false,.6f);
    require(fartherLast.appendMaterialPools(farther)==TerrainCheck::Ready,
        "farther region appended after nearer region");
    render(std::move(fartherLast),{{0,0,1}},.2f,false,6);
    std::cout<<"[PASS] Native terrain material pools: owned incompatible textures/object planes, all regions, nearest/equal-depth draw order, producer destruction, per-batch cache refresh and atomic limits"<<std::endl;
}
}
