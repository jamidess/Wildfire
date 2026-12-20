// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_grass.h"

#include <limits>

inline void testNativeGrass()
{
    using namespace firedodo_native;
    std::array<GrassVertex,4> vertices{};
    vertices[0].position={{-1.f,-1.f,0.f}}; vertices[0].normal={{0,0,1}};
    vertices[1].position={{-1.f, 1.f,0.f}}; vertices[1].normal={{0,0,1}};
    vertices[2].position={{ 1.f,-1.f,0.f}}; vertices[2].normal={{0,0,1}};
    vertices[3].position={{ 1.f, 1.f,0.f}}; vertices[3].normal={{0,0,1}};
    for(auto& vertex:vertices) vertex.color={{64,128,192,255}};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot texture; texture.resource=71; texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::SRGBA8; texture.u=texture.v=SkyTextureWrap::Clamp;
    texture.filter=SkyTextureFilter::Point; texture.mips={{1,1,{32,64,128,255}}};
    texture.revision=skyTextureContentRevision(texture);
    GrassDrawSource sources[2];
    for(unsigned draw=0;draw<2;++draw)
    {
        sources[draw].resource=81+draw; sources[draw].revision=91+draw;
        sources[draw].vertices=vertices.data(); sources[draw].vertexCount=vertices.size();
        sources[draw].indices=indices.data(); sources[draw].indexCount=indices.size();
        sources[draw].texture=&texture;
    }
    GrassSnapshot snapshot;
    require(snapshot.capture({101,102,103,104},sources,2)==GrassCheck::Ready &&
        snapshot.ready() && snapshot.draws().size()==2 && snapshot.vertices().size()==8 &&
        snapshot.indices().size()==12 && snapshot.textures().size()==1 &&
        snapshot.draws()[0].textureIndex==0 && snapshot.draws()[1].textureIndex==0,
        "native grass deep ownership and texture deduplication");
    GrassFrameView view; view.width=640; view.height=480; view.matrices.resize(2);
    require(view.valid(2) && !view.valid(1),
        "native grass view requires one finite matrix packet per draw");
    view.matrices[0].normalTransform[0]=std::numeric_limits<float>::infinity();
    require(!view.valid(2),"native grass view rejects nonfinite matrices");
    auto invalid=sources[0]; invalid.indices=indices.data(); invalid.indexCount=5;
    require(snapshot.capture({101,102,103,104},&invalid,1)==GrassCheck::InvalidData &&
        !snapshot.ready(),"native grass failure clears prior publication");
    std::cout<<"[PASS] Native grass contract: owned colored geometry, indexed draws, materials and texture deduplication"
        <<std::endl;
}
