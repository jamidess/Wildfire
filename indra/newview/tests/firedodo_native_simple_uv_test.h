// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_simple.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_cloud_readback.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace firedodo_native_test
{
namespace simple_uv_test_detail
{
inline std::vector<firedodo_native::GrassVertex> vertices(std::size_t count)
{
    std::vector<firedodo_native::GrassVertex> result(count);
    for(std::size_t n=0;n<count;++n)
    {
        auto& vertex=result[n];
        vertex.position={{static_cast<float>(n),static_cast<float>(n%3),.25f}};
        vertex.normal={{0,0,1}}; vertex.uv={{1.5f,-0.f}};
        vertex.color={{37,73,149,255}}; vertex.weights={{.5f,0,0,0}};
    }
    return result;
}

inline bool sameBytes(const std::vector<firedodo_native::GrassVertex>& a,
    const std::vector<firedodo_native::GrassVertex>& b)
{
    return a.size()==b.size() &&
        (a.empty() || std::memcmp(a.data(),b.data(),a.size()*sizeof(a[0]))==0);
}

inline firedodo_native::SkyTextureSnapshot texture()
{
    using namespace firedodo_native;
    SkyTextureSnapshot result; result.resource=1601; result.role=SkyTextureRole::Environment;
    result.format=SkyTextureFormat::SRGBA8; result.u=result.v=SkyTextureWrap::Clamp;
    result.filter=SkyTextureFilter::Point;
    result.mips={{2,2,{255,32,16,255, 16,255,32,255,
                      32,16,255,255, 255,192,32,0}}};
    result.revision=skyTextureContentRevision(result);
    return result;
}

inline firedodo_native::GrassDrawSource source(
    const std::vector<firedodo_native::GrassVertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const firedodo_native::SkyTextureSnapshot& texture,bool skinned)
{
    firedodo_native::GrassDrawSource result;
    result.resource=1613; result.revision=1;
    result.vertices=vertices.data(); result.vertexCount=vertices.size();
    result.indices=indices.data(); result.indexCount=indices.size();
    result.texture=&texture; result.skinned=skinned; result.alphaCutoff=.5f;
    return result;
}

struct Raster
{
    std::array<std::vector<float>,4> targets;
    std::vector<float> depth;
};

inline Raster raster(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::GrassSnapshot& snapshot,const firedodo_native::GrassFrameView& view,
    firedodo_native::TexturedMeshMode mode)
{
    using namespace firedodo_native;
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
    GrassRenderer renderer; std::string diagnostics;
    require(SUCCEEDED(renderer.create(device,queue,config,snapshot,&diagnostics,mode)),
        "collapsed-UV GPU four-MRT pipeline creation");
    require(SUCCEEDED(renderer.record(snapshot,view)),"collapsed-UV GPU geometry record");
    std::array<CloudReadback,4> reads; CloudReadback depth;
    for(unsigned n=0;n<reads.size();++n)
        require(SUCCEEDED(reads[n].create(device,renderer.output(n),view.width,view.height)) &&
            SUCCEEDED(reads[n].record(renderer.readbackCommands(),renderer.output(n))),
            "collapsed-UV GPU MRT readback");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),view.width,view.height)) &&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())) &&
        SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),
        "collapsed-UV GPU depth readback and fence retirement");
    Raster result;
    for(unsigned n=0;n<reads.size();++n)
        require(SUCCEEDED(reads[n].copyRgba32f(result.targets[n])),"collapsed-UV copy MRT pixels");
    require(SUCCEEDED(depth.copyR32f(result.depth)),"collapsed-UV copy depth pixels");
    return result;
}

inline bool sameRaster(const Raster& a,const Raster& b)
{
    const auto same=[](const std::vector<float>& first,const std::vector<float>& second)
    {
        return first.size()==second.size() && (first.empty() ||
            std::memcmp(first.data(),second.data(),first.size()*sizeof(float))==0);
    };
    for(unsigned n=0;n<a.targets.size();++n) if(!same(a.targets[n],b.targets[n])) return false;
    return same(a.depth,b.depth);
}
}

inline void runSimpleDegenerateUVRepair()
{
    using namespace firedodo_native;
    using namespace simple_uv_test_detail;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const float inf=std::numeric_limits<float>::infinity();
    SimpleDegenerateUVRepairStats stats; GrassCaptureDiagnostic diagnostic;

    // Synthetic shape of the reported element-54 failure. Source coordinates
    // were not logged; this does not claim to reproduce the unknown asset.
    auto liveShape=vertices(55);
    liveShape[52].position=liveShape[54].position;
    liveShape[54].uv={{nan,inf}};
    const std::vector<std::uint32_t> liveIndices{51,52,54,54,53,53};
    const auto originalLive=liveShape; const auto originalLiveIndices=liveIndices;
    diagnostic.attribute="stale";
    require(repairSimpleDegenerateUVs(liveShape,liveIndices,false,stats,&diagnostic)==GrassCheck::Ready &&
        stats.repairedVertices==1 && stats.repairedComponents==2 &&
        std::strcmp(diagnostic.attribute,"none")==0,
        "element-54 NaN/Inf UV is canonicalized only across collapsed incident triangles");
    auto expectedLive=originalLive; expectedLive[54].uv={{0,0}};
    require(sameBytes(liveShape,expectedLive) && liveIndices==originalLiveIndices,
        "collapsed UV repair preserves finite UV bits and every other attribute/index");
    stats={99,99};
    require(repairSimpleDegenerateUVs(liveShape,liveIndices,false,stats)==GrassCheck::Ready &&
        stats.repairedVertices==0 && stats.repairedComponents==0 && sameBytes(liveShape,expectedLive),
        "collapsed UV repair is idempotent and resets statistics");

    auto partial=vertices(5);
    partial[1].position=partial[2].position; partial[3].position=partial[4].position;
    partial[0].uv={{nan,-0.f}}; partial[3].uv={{2.5f,-inf}};
    const std::vector<std::uint32_t> partialIndices{0,1,2,3,4,1};
    const auto originalPartial=partial;
    require(repairSimpleDegenerateUVs(partial,partialIndices,false,stats)==GrassCheck::Ready &&
        stats.repairedVertices==2 && stats.repairedComponents==2,
        "duplicate pair at the other corners proves a partially invalid vertex is collapsed");
    auto expectedPartial=originalPartial; expectedPartial[0].uv[0]=0; expectedPartial[3].uv[1]=0;
    require(sameBytes(partial,expectedPartial) && std::signbit(partial[0].uv[1]) && partial[3].uv[0]==2.5f,
        "partial NaN/negative Inf repair preserves signed zero and finite UV outside unit range");

    const auto rejects=[&](std::vector<GrassVertex> input,const std::vector<std::uint32_t>& indices,
        bool skinned,GrassCheck expected,const char* message)
    {
        const auto before=input; const auto beforeIndices=indices;
        stats={99,99}; diagnostic.attribute="stale";
        require(repairSimpleDegenerateUVs(input,indices,skinned,stats,&diagnostic)==expected &&
            stats.repairedVertices==0 && stats.repairedComponents==0 && sameBytes(input,before) &&
            indices==beforeIndices,message);
    };

    auto drawable=vertices(4); drawable[0].uv[0]=nan;
    drawable[0].position={{0,0,.25f}}; drawable[1].position={{0,1,.25f}};
    drawable[2].position={{1,0,.25f}}; drawable[3].position={{1,1,.25f}};
    rejects(drawable,{0,1,1,0,2,3},false,GrassCheck::InvalidData,
        "one drawable incident triangle prevents an earlier collapsed triangle repairing NaN UV");
    auto late=vertices(4); late[0].uv[0]=nan; late[3].uv[1]=inf;
    late[0].position={{0,0,0}}; late[1].position={{1,0,0}};
    late[2].position={{0,1,0}}; late[3].position={{1,1,0}};
    rejects(late,{0,1,1,1,2,3},false,GrassCheck::InvalidData,
        "later drawable UV failure leaves an earlier repair candidate unchanged atomically");
    auto unreferenced=vertices(4); unreferenced[3].uv[0]=nan;
    rejects(unreferenced,{0,1,1},false,GrassCheck::InvalidData,
        "unreferenced invalid UV has no incident collapse proof");
    auto collinear=vertices(3);
    for(unsigned n=0;n<3;++n) collinear[n].position={{static_cast<float>(n),0,0}};
    collinear[0].uv[0]=nan;
    rejects(collinear,{0,1,2},false,GrassCheck::InvalidData,
        "three distinct collinear positions are conservatively rejected");

    auto extreme=vertices(3); extreme[0].position={{1e30f,1e30f,0}};
    extreme[1].position={{1e-30f,0,0}}; extreme[2].position={{0,1e-30f,0}};
    const double abx=double(extreme[1].position[0])-extreme[0].position[0];
    const double aby=double(extreme[1].position[1])-extreme[0].position[1];
    const double acx=double(extreme[2].position[0])-extreme[0].position[0];
    const double acy=double(extreme[2].position[1])-extreme[0].position[1];
    require(abx*acy-aby*acx==0,"extreme fixture exposes rounded cross-product false zero");
    extreme[0].uv[0]=nan;
    rejects(extreme,{0,1,2},false,GrassCheck::InvalidData,
        "rounded zero cross product cannot justify canonicalizing visible UV data");

    auto rigged=vertices(3); rigged[1].position=rigged[0].position; rigged[0].uv[0]=nan;
    const auto originalRigged=rigged;
    require(repairSimpleDegenerateUVs(rigged,{0,1,2},true,stats)==GrassCheck::Ready &&
        stats.repairedVertices==1 && stats.repairedComponents==1,
        "bit-identical positions and packed weights remain collapsed under GPU skinning");
    auto changedWeights=originalRigged; changedWeights[1].weights={{1.5f,0,0,0}};
    rejects(changedWeights,{0,1,2},true,GrassCheck::InvalidData,
        "matching rest-pose positions with different bones may inflate and must reject");
    auto signedPosition=originalRigged; signedPosition[0].position={{0,0,0}};
    signedPosition[1].position={{-0.f,0,0}};
    rejects(signedPosition,{0,1,2},false,GrassCheck::InvalidData,
        "numerically equal signed-zero positions do not satisfy bit-identical input proof");
    auto signedWeights=originalRigged; signedWeights[1].weights[1]=-0.f;
    rejects(signedWeights,{0,1,2},true,GrassCheck::InvalidData,
        "numerically equal signed-zero packed weights do not satisfy rigged input proof");
    auto repeated=originalRigged; repeated[1].weights={{1.5f,0,0,0}};
    require(repairSimpleDegenerateUVs(repeated,{0,0,1},true,stats)==GrassCheck::Ready &&
        stats.repairedVertices==1,"repeated index proves collapse even with distinct other-corner weights");

    auto bad=originalRigged; bad[2].position[2]=inf;
    rejects(bad,{0,1,2},false,GrassCheck::InvalidData,"non-finite position rejects UV repair atomically");
    bad=originalRigged; bad[2].weights[3]=nan;
    rejects(bad,{0,1,2},true,GrassCheck::InvalidData,"non-finite skin weights reject UV repair atomically");
    rejects(originalRigged,{0,1,9},false,GrassCheck::InvalidData,"invalid index rejects UV repair atomically");
    rejects(originalRigged,{0,1},false,GrassCheck::InvalidData,"incomplete triangle rejects UV repair atomically");
    rejects({}, {0,0,0},false,GrassCheck::Missing,"empty vertex source clears UV repair statistics");
    rejects(originalRigged,{},false,GrassCheck::Missing,"empty triangle source clears UV repair statistics");

    {
        auto maximum=vertices(GrassSnapshot::maxVertices);
        require(repairSimpleDegenerateUVs(maximum,{0,0,0},false,stats)==GrassCheck::Ready &&
            stats.repairedVertices==0,"exact vertex limit admits finite data");
        maximum.emplace_back();
        rejects(std::move(maximum),{0,0,0},false,GrassCheck::Limit,"vertex overflow rejects before repair");
    }
    {
        auto one=vertices(1); one[0].uv={{nan,inf}};
        std::vector<std::uint32_t> maximum(GrassSnapshot::maxIndices,0);
        require(repairSimpleDegenerateUVs(one,maximum,false,stats)==GrassCheck::Ready &&
            stats.repairedVertices==1 && stats.repairedComponents==2,
            "exact index limit permits collapsed-UV canonicalization");
        maximum.insert(maximum.end(),3,0); one[0].uv={{nan,inf}};
        rejects(one,maximum,false,GrassCheck::Limit,"index overflow rejects before repair");
    }

    auto raw=vertices(3); raw[1].position=raw[0].position; raw[0].uv[0]=nan;
    const std::vector<std::uint32_t> rawIndices{0,1,2}; const auto tex=texture();
    const auto rawSource=source(raw,rawIndices,tex,false); GrassSnapshot strict;
    require(strict.capture({1621,1627,1637,1657},&rawSource,1,&diagnostic)==GrassCheck::InvalidData &&
        !strict.ready() && std::strcmp(diagnostic.attribute,"uv")==0 && diagnostic.element==0,
        "strict snapshot still rejects raw NaN UV on collapsed geometry");
    std::cout<<"[PASS] Native Simple UV boundary: element-54 shape, proven collapse, partial NaN/Inf, bit preservation, all incidents, rigged weights, signed zeros, extreme cross-product near miss, limits and atomic rejection"<<std::endl;
}

inline void runSimpleDegenerateUVGpu(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    using namespace simple_uv_test_detail;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const float inf=std::numeric_limits<float>::infinity();
    const auto tex=texture();
    std::size_t opaquePixels=0,maskPixels=0;
    for(unsigned scenario=0;scenario<3;++scenario)
    {
        const bool skinned=scenario==2;
        auto repaired=vertices(5);
        repaired[0].position={{-.875f,-.875f,.25f}}; repaired[0].uv={{0,1}};
        repaired[1].position={{ .875f,-.875f,.25f}}; repaired[1].uv={{1,1}};
        repaired[2].position={{-.875f, .875f,.25f}}; repaired[2].uv={{0,0}};
        repaired[3].position=repaired[1].position; repaired[3].uv={{nan,-0.f}};
        repaired[4].position=repaired[0].position; repaired[4].uv={{inf,nan}};
        for(auto& vertex:repaired) { vertex.color={{255,255,255,255}}; vertex.normal={{.6f,0,.8f}}; }
        const std::vector<std::uint32_t> indices{0,1,2,0,1,3,4,4,0};
        const auto originalIndices=indices;
        auto canonical=repaired; canonical[3].uv[0]=0; canonical[4].uv={{0,0}};
        // Unrelated finite values on the retained collapsed vertices make
        // raster parity independent of the repair's chosen canonical zeros.
        auto baseline=repaired; baseline[3].uv[0]=.73f; baseline[4].uv={{-.3f,2.1f}};
        SimpleDegenerateUVRepairStats stats;
        require(repairSimpleDegenerateUVs(repaired,indices,skinned,stats)==GrassCheck::Ready &&
            stats.repairedVertices==2 && stats.repairedComponents==3 && sameBytes(repaired,canonical) &&
            indices==originalIndices,"GPU source repairs collapsed UV without altering visible geometry");
        const auto repairedSource=source(repaired,indices,tex,skinned);
        const auto baselineSource=source(baseline,indices,tex,skinned);
        GrassSnapshot repairedSnapshot,baselineSnapshot;
        require(repairedSnapshot.capture({1663,1667,1669,1693},&repairedSource,1)==GrassCheck::Ready &&
            baselineSnapshot.capture({1663,1667,1669,1693},&baselineSource,1)==GrassCheck::Ready,
            "repaired and finite baseline snapshots admit identical triangle counts");
        require(repairedSnapshot.vertices().size()==5 && repairedSnapshot.indices().size()==9,
            "collapsed triangle and duplicate vertices are retained in owned GPU source");
        GrassFrameView view; view.width=view.height=32; view.clear={{-2,-2,-2,-2}};
        view.matrices.resize(1); auto& matrices=view.matrices[0];
        matrices.modelView={{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
        matrices.modelViewProjection=matrices.modelView;
        matrices.normalTransform={{1,0,0,0, 0,1,0,0, 0,0,1,0}};
        if(scenario)
        {
            matrices.modelViewProjection={{.75f,.125f,0,0, 0,.75f,0,0, 0,0,.5f,.125f,
                                           .125f,0,0,1}};
            matrices.modelView={{.75f,.125f,0,.0625f, 0,.625f,0,-.0625f, 0,0,.5f,.25f,
                                0,0,0,1}};
            matrices.normalTransform={{1.25f,0,0,0, 0,.75f,0,0, 0,0,1.5f,0}};
        }
        if(skinned) matrices.skin.joints={{{1,.125f,0,.0625f, 0,1,0,0, 0,0,.75f,.125f}}};
        for(const auto mode:{TexturedMeshMode::OpaqueSimple,TexturedMeshMode::AlphaMask})
        {
            const auto actual=raster(device,queue,repairedSnapshot,view,mode);
            const auto expected=raster(device,queue,baselineSnapshot,view,mode);
            require(sameRaster(actual,expected),
                "repaired collapsed UV produces byte-identical four MRTs and depth to finite baseline");
            std::size_t pixels=0; bool red=false,blue=false;
            for(std::size_t n=0;n<actual.depth.size();++n) if(actual.depth[n]!=1)
            {
                ++pixels; const auto offset=n*4;
                red|=actual.targets[0][offset]>.5f && actual.targets[0][offset+1]<.1f;
                blue|=actual.targets[0][offset+2]>.5f && actual.targets[0][offset]<.1f;
            }
            require(pixels>40 && red && blue,"nontrivial colored 2x2 texture remains visible after repair");
            if(!scenario)
            {
                if(mode==TexturedMeshMode::OpaqueSimple) opaquePixels=pixels; else maskPixels=pixels;
            }
        }
    }
    require(maskPixels>0 && maskPixels<opaquePixels,"alpha-mask 2x2 texture preserves real depth holes");

    // Identical rest positions can become a visible triangle when their bone
    // inputs differ. This is a real GPU counterexample to rest-pose filtering.
    auto inflated=vertices(3);
    inflated[0].position=inflated[1].position={{0,0,.25f}};
    inflated[2].position={{0,1.5f,.25f}};
    inflated[0].uv={{0,1}}; inflated[1].uv={{1,1}}; inflated[2].uv={{0,0}};
    for(auto& vertex:inflated) { vertex.color={{255,255,255,255}}; vertex.normal={{0,0,1}}; }
    inflated[1].weights={{1.5f,0,0,0}};
    const std::vector<std::uint32_t> inflatedIndices{0,1,2};
    auto invalid=inflated; invalid[0].uv[0]=nan; const auto invalidBefore=invalid;
    SimpleDegenerateUVRepairStats stats;
    require(repairSimpleDegenerateUVs(invalid,inflatedIndices,true,stats)==GrassCheck::InvalidData &&
        stats.repairedVertices==0 && sameBytes(invalid,invalidBefore),
        "rigged differing-weight invalid UV cannot be repaired as rest-pose collapse");
    const auto inflatedSource=source(inflated,inflatedIndices,tex,true); GrassSnapshot inflatedSnapshot;
    require(inflatedSnapshot.capture({1697,1699,1709,1721},&inflatedSource,1)==GrassCheck::Ready,
        "finite rigged inflation counterexample snapshot");
    GrassFrameView view; view.width=view.height=32; view.clear={{-2,-2,-2,-2}};
    view.matrices.resize(1); auto& matrices=view.matrices[0];
    matrices.modelView=matrices.modelViewProjection={{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    matrices.normalTransform={{1,0,0,0, 0,1,0,0, 0,0,1,0}};
    matrices.skin.joints={{{1,0,0,-.75f, 0,1,0,-.75f, 0,0,1,0}},
                          {{1,0,0, .75f, 0,1,0,-.75f, 0,0,1,0}}};
    const auto inflatedRaster=raster(device,queue,inflatedSnapshot,view,TexturedMeshMode::OpaqueSimple);
    std::size_t inflatedPixels=0;
    for(float z:inflatedRaster.depth) if(z!=1) { ++inflatedPixels; require(z==.25f,"inflated triangle native depth"); }
    require(inflatedPixels>100,"different bones inflate identical rest positions into real GPU pixels");
    std::cout<<"[PASS] Native Simple/AlphaMask UV GPU: 2x2 color and depth holes, static/nonuniform/projected/matching-weight skin, four-MRT/depth byte parity, retained triangles and differing-bone inflation counterexample"<<std::endl;
}
}
