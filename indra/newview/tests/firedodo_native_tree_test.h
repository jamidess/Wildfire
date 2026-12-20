// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_tree.h"

#include <limits>

static void testNativeTree()
{
    using namespace firedodo_native;
    const std::array<float,16> glMatrix{{1,2,3,4, 5,6,7,8, 9,10,11,12, 13,14,15,16}};
    require(treeMatrixFromOpenGL(glMatrix)==
        std::array<float,16>{{1,5,9,13, 2,6,10,14, 3,7,11,15, 4,8,12,16}},
        "tree capture converts OpenGL column-major matrices to explicit HLSL rows");
    const auto clip=treeClipFromOpenGL(glMatrix);
    require(clip[8]==3.5f && clip[9]==7.5f && clip[10]==11.5f && clip[11]==15.5f,
        "tree capture converts OpenGL clip depth to Direct3D clip depth");
    TreeFrameView view; view.width=view.height=16; view.matrices.resize(2);
    require(view.valid(2) && !view.valid(1),"tree view requires one finite matrix packet per draw");
    view.matrices[0].normalTransform[0]=std::numeric_limits<float>::quiet_NaN();
    require(!view.valid(2),"tree view rejects nonfinite captured matrices");
    TreeGeometrySnapshot snapshot;
    TreeIdentity identity{71,4,900,2};
    std::vector<TreeVertex> first(4),second(3);
    first[1].position={1.f,2.f,3.f}; first[1].normal={0.f,0.f,1.f}; first[1].uv={.2f,.7f};
    second[2].position={4.f,5.f,6.f}; second[2].normal={0.f,1.f,0.f}; second[2].uv={.8f,.1f};
    const std::uint32_t firstIndices[]={0,1,2,0,2,3};
    const std::uint32_t secondIndices[]={0,1,2};
    TreeDrawSource sources[2];
    sources[0].resource=901; sources[0].revision=11;
    sources[0].vertices=first.data(); sources[0].vertexCount=first.size();
    sources[0].indices=firstIndices; sources[0].indexCount=6;
    sources[0].model[0]=sources[0].model[5]=sources[0].model[10]=sources[0].model[15]=1.f;
    sources[0].previousModel=sources[0].model; sources[0].previousModel[12]=-.25f;
    sources[0].historyValid=true;
    sources[1].resource=902; sources[1].revision=12;
    sources[1].vertices=second.data(); sources[1].vertexCount=second.size();
    sources[1].indices=secondIndices; sources[1].indexCount=3;
    sources[1].model[0]=sources[1].model[5]=sources[1].model[10]=sources[1].model[15]=1.f;
    sources[1].previousModel=sources[1].model;

    require(snapshot.capture(identity,sources,2)==TreeCheck::Ready && snapshot.readyFor(71,4),
        "tree snapshot owns a valid frame/epoch-scoped draw collection");
    require(snapshot.vertices().size()==7 && snapshot.indices()==
        std::vector<std::uint32_t>({0,1,2,0,2,3,4,5,6}) &&
        snapshot.draws()[1].firstVertex==4 && snapshot.draws()[1].firstIndex==6,
        "tree snapshot packs and rebases complete indexed triangle draws");
    require(snapshot.draws()[0].historyValid && snapshot.draws()[0].previousModel[12]==-.25f,
        "tree snapshot preserves explicit transform history");
    first[1].position[0]=99.f;
    require(snapshot.vertices()[1].position[0]==1.f,
        "tree snapshot remains independent of producer geometry mutation");

    auto badIdentity=identity; badIdentity.epoch=0;
    require(snapshot.capture(badIdentity,sources,2)==TreeCheck::InvalidIdentity && !snapshot.ready(),
        "tree snapshot rejects missing identity and clears old readiness");
    auto bad=sources[0]; bad.indexCount=5;
    require(snapshot.capture(identity,&bad,1)==TreeCheck::InvalidData,
        "tree snapshot rejects incomplete triangles");
    const std::uint32_t escaped[]={0,1,4}; bad=sources[0];
    bad.indices=escaped; bad.indexCount=3;
    require(snapshot.capture(identity,&bad,1)==TreeCheck::InvalidData,
        "tree snapshot rejects indices outside the owned vertex source");
    bad=sources[0]; bad.model[3]=std::numeric_limits<float>::infinity();
    require(snapshot.capture(identity,&bad,1)==TreeCheck::InvalidData,
        "tree snapshot rejects nonfinite transforms");
    first[0].uv[0]=std::numeric_limits<float>::quiet_NaN(); bad=sources[0];
    require(snapshot.capture(identity,&bad,1)==TreeCheck::InvalidData,
        "tree snapshot rejects nonfinite vertex attributes");
    first[0].uv[0]=0.f;
    std::vector<TreeDrawSource> tooMany(TreeGeometrySnapshot::maxDraws+1,sources[1]);
    require(snapshot.capture(identity,tooMany.data(),tooMany.size())==TreeCheck::Limit,
        "tree snapshot enforces bounded draw ownership");

    require(snapshot.capture(identity,sources,2)==TreeCheck::Ready,"restore tree geometry fixture");
    SkyTextureSnapshot texture; texture.resource=77; texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::SRGBA8; texture.u=texture.v=SkyTextureWrap::Repeat;
    texture.filter=SkyTextureFilter::Linear;
    texture.mips={{2,2,std::vector<std::uint8_t>(16,127)}};
    texture.revision=skyTextureContentRevision(texture);
    TreeMaterialState material;
    TreeSnapshot complete;
    require(complete.capture(identity,material,texture,snapshot)==TreeCheck::Ready &&
        complete.ready() && complete.vertices().size()==7 && complete.texture().mips[0].bytes[0]==127,
        "complete tree snapshot owns certified geometry, sampled texture and alpha material state");
    texture.mips[0].bytes[0]=255;
    require(complete.texture().mips[0].bytes[0]==127,
        "complete tree snapshot survives texture producer mutation");
    auto wrongRole=complete.texture(); wrongRole.role=SkyTextureRole::CloudCurrent;
    wrongRole.revision=skyTextureContentRevision(wrongRole);
    require(complete.capture(identity,material,wrongRole,snapshot)==TreeCheck::Unsupported && !complete.ready(),
        "tree packet rejects texture semantics from another special source");
    material.alphaCutoff=std::numeric_limits<float>::quiet_NaN();
    require(complete.capture(identity,material,texture,snapshot)==TreeCheck::InvalidData,
        "tree packet rejects nonfinite alpha state");
    std::cout<<"[PASS] Native tree contract: owned indexed geometry, transforms, identity, limits and failure clearing"<<std::endl;
}
