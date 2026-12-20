// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_simple.h"
#include "firedodo_native_simple_uv_test.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace firedodo_native_test
{
inline void runSimpleUVRecovery()
{
    using namespace firedodo_native;
    using namespace simple_uv_test_detail;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const float inf=std::numeric_limits<float>::infinity();
    SimpleUVRecoveryStats stats; GrassCaptureDiagnostic diagnostic;
    const auto count=[&](std::size_t vertices,std::size_t components,
        std::size_t neighbors,std::size_t zeros)
    {
        require(stats.repairedVertices==vertices && stats.repairedComponents==components &&
            stats.neighborComponents==neighbors && stats.zeroFallbackComponents==zeros,
            "general UV recovery statistics distinguish original-neighbor and explicit-zero components");
    };

    // The last reported failure was drawable, so the previous collapse-only
    // proof could not repair it. This fixture checks the new policy on a real
    // noncollapsed triangle, without claiming to reproduce the unknown asset.
    auto triangle=vertices(3);
    triangle[0].position={{0,0,.25f}}; triangle[1].position={{1,0,.25f}};
    triangle[2].position={{0,1,.25f}};
    triangle[0].uv={{nan,.2f}}; triangle[1].uv={{1,2}}; triangle[2].uv={{3,4}};
    const std::vector<std::uint32_t> indices{0,1,2};
    const auto before=triangle; const auto originalIndices=indices;
    diagnostic.attribute="stale";
    require(recoverSimpleInvalidUVs(triangle,indices,stats,&diagnostic)==GrassCheck::Ready &&
        std::strcmp(diagnostic.attribute,"none")==0,
        "drawable noncollapsed NaN UV recovers before strict snapshot validation");
    count(1,1,1,0);
    auto expected=before; expected[0].uv[0]=2;
    require(sameBytes(triangle,expected) && indices==originalIndices,
        "only invalid UV component changes; positions, normals, colors, weights and topology stay exact");
    stats={99,99,99,99};
    require(recoverSimpleInvalidUVs(triangle,indices,stats)==GrassCheck::Ready &&
        sameBytes(triangle,expected),"general UV recovery is idempotent");
    count(0,0,0,0);

    auto partial=vertices(3);
    partial[0].uv={{nan,-0.f}}; partial[1].uv={{2.5f,inf}}; partial[2].uv={{4,6}};
    const auto partialBefore=partial;
    require(recoverSimpleInvalidUVs(partial,indices,stats)==GrassCheck::Ready,
        "partial NaN and positive infinity recover independently per UV component");
    count(2,2,2,0);
    auto partialExpected=partialBefore; partialExpected[0].uv[0]=3.25f; partialExpected[1].uv[1]=3;
    require(sameBytes(partial,partialExpected) && std::signbit(partial[0].uv[1]) &&
        partial[1].uv[0]==2.5f,
        "signed zero and finite UV outside unit range are preserved bit-for-bit");

    auto islands=vertices(6);
    for(unsigned n=0;n<3;++n) islands[n].uv={{nan,-inf}};
    islands[3].uv={{3,4}}; islands[4].uv={{7,8}}; islands[5].uv={{11,12}};
    const std::vector<std::uint32_t> islandIndices{0,1,2,3,4,5};
    const auto islandBefore=islands;
    require(recoverSimpleInvalidUVs(islands,islandIndices,stats)==GrassCheck::Ready,
        "fully undefined UV island receives a finite fallback");
    count(3,6,0,6);
    auto islandExpected=islandBefore;
    for(unsigned n=0;n<3;++n) islandExpected[n].uv={{0,0}};
    require(sameBytes(islands,islandExpected),
        "disconnected finite island cannot donate UV to undefined island");

    auto chain=vertices(4);
    chain[0].uv={{nan,.25f}}; chain[1].uv={{nan,.5f}};
    chain[2].uv={{1,.75f}}; chain[3].uv={{3,1}};
    const std::vector<std::uint32_t> chainIndices{0,1,1,1,2,3};
    const auto chainBefore=chain;
    require(recoverSimpleInvalidUVs(chain,chainIndices,stats)==GrassCheck::Ready,
        "UV chain uses only the original finite seed components");
    count(2,2,1,1);
    auto chainExpected=chainBefore; chainExpected[0].uv[0]=0; chainExpected[1].uv[0]=2;
    require(sameBytes(chain,chainExpected),"repaired neighbor never cascades into an earlier undefined vertex");
    auto reverseChain=chainBefore;
    require(recoverSimpleInvalidUVs(reverseChain,{1,2,3,0,1,1},stats)==GrassCheck::Ready &&
        sameBytes(reverseChain,chainExpected),"triangle order does not change original-seed UV recovery");

    auto repeated=vertices(3);
    repeated[0].uv={{nan,inf}}; repeated[1].uv={{1,2}}; repeated[2].uv={{5,6}};
    const auto repeatedBefore=repeated;
    require(recoverSimpleInvalidUVs(repeated,{0,1,2,0,1,1},stats)==GrassCheck::Ready,
        "repeated triangle-edge seed contributions remain explicitly weighted");
    count(1,2,2,0);
    auto repeatedExpected=repeatedBefore; repeatedExpected[0].uv={{2,3}};
    require(sameBytes(repeated,repeatedExpected),
        "incident-edge average counts the repeated finite corner twice instead of borrowing globally");
    auto reversed=repeatedBefore;
    require(recoverSimpleInvalidUVs(reversed,{0,1,1,0,1,2},stats)==GrassCheck::Ready &&
        sameBytes(reversed,repeatedExpected),"reversed triangle order preserves exact weighted result");

    auto extreme=vertices(3); const float maximum=std::numeric_limits<float>::max();
    extreme[0].uv={{nan,inf}}; extreme[1].uv={{maximum,-maximum}};
    extreme[2].uv={{maximum,-maximum}};
    const auto extremeBefore=extreme;
    require(recoverSimpleInvalidUVs(extreme,indices,stats)==GrassCheck::Ready,
        "finite float UV extrema average in double precision without overflow");
    count(1,2,2,0);
    auto extremeExpected=extremeBefore; extremeExpected[0].uv={{maximum,-maximum}};
    require(sameBytes(extreme,extremeExpected),"finite UV extrema survive the recovery boundary");

    // Recovery occurs after texture-run compaction. A NaN source vertex that
    // was unreferenced disappears in compaction, and another texture's island
    // cannot supply a donor even when the positions coincide.
    auto grouped=vertices(7);
    for(unsigned n=0;n<3;++n) grouped[n].uv={{nan,inf}};
    grouped[3].uv={{3,4}}; grouped[4].uv={{5,6}}; grouped[5].uv={{7,8}};
    grouped[6].position[0]=inf; grouped[6].uv={{nan,nan}};
    const std::vector<std::uint32_t> groupedIndices{0,1,2,3,4,5};
    const std::vector<std::uint32_t> textures{0,0,0,1,1,1,0};
    std::vector<SimpleTextureBatch> groups;
    require(splitSimpleTextureBatch(grouped,groupedIndices,textures,2,groups)==GrassCheck::Ready &&
        groups.size()==2 && groups[0].vertices.size()==3 && groups[1].vertices.size()==3,
        "texture compaction retains draws and referenced triangles before UV recovery");
    require(recoverSimpleInvalidUVs(groups[0].vertices,groups[0].indices,stats)==GrassCheck::Ready,
        "compacted undefined texture group recovers without inspecting unreferenced source garbage");
    count(3,6,0,6);
    for(const auto& vertex:groups[0].vertices)
        require(vertex.uv==std::array<float,2>{{0,0}},"other texture group is not a recovery donor");
    const auto finiteGroup=groups[1].vertices;
    require(recoverSimpleInvalidUVs(groups[1].vertices,groups[1].indices,stats)==GrassCheck::Ready &&
        sameBytes(groups[1].vertices,finiteGroup),"finite texture group remains byte-identical");
    count(0,0,0,0);

    const auto rejects=[&](std::vector<GrassVertex> input,const std::vector<std::uint32_t>& inputIndices,
        GrassCheck result,const char* attribute,const char* message)
    {
        const auto untouched=input; const auto untouchedIndices=inputIndices;
        stats={99,99,99,99}; diagnostic.attribute="stale";
        require(recoverSimpleInvalidUVs(input,inputIndices,stats,&diagnostic)==result &&
            sameBytes(input,untouched) && inputIndices==untouchedIndices,message);
        count(0,0,0,0);
        if(attribute) require(std::strcmp(diagnostic.attribute,attribute)==0,
            "atomic UV rejection identifies the actual invalid source attribute");
    };
    auto bad=before; bad[2].position[2]=inf;
    rejects(bad,indices,GrassCheck::InvalidData,"position","invalid later position leaves earlier NaN UV untouched");
    rejects(before,{0,1,99},GrassCheck::InvalidData,"index","out-of-range later index rejects UV recovery atomically");
    rejects(before,{0,1},GrassCheck::InvalidData,"triangle-index-count","incomplete triangle rejects before any UV changes");
    rejects({},indices,GrassCheck::Missing,nullptr,"empty vertex source resets UV statistics");
    rejects(before,{},GrassCheck::Missing,nullptr,"empty triangle source resets UV statistics");
    {
        auto oversized=vertices(GrassSnapshot::maxVertices+1); oversized[0].uv[0]=nan;
        rejects(std::move(oversized),{0,0,0},GrassCheck::Limit,nullptr,
            "vertex limit is enforced before allocation or recovery");
    }
    {
        std::vector<std::uint32_t> oversized(GrassSnapshot::maxIndices+3,0);
        rejects(before,oversized,GrassCheck::Limit,nullptr,"index limit rejects atomically before UV recovery");
    }

    const auto tex=texture(); const auto rawSource=source(before,indices,tex,false); GrassSnapshot strict;
    require(strict.capture({1753,1759,1777,1783},&rawSource,1,&diagnostic)==GrassCheck::InvalidData &&
        !strict.ready() && std::strcmp(diagnostic.attribute,"uv")==0,
        "strict Grass snapshot still rejects unrecovered drawable NaN UV");
    std::cout<<"[PASS] Native Simple general UV recovery: drawable triangles, partial NaN/Inf, signed zero/extrema, original incident-edge seeds, no cascading, disconnected/texture-run isolation, atomic rejection, limits and strict snapshots"<<std::endl;
}

inline void runSimpleUVRecoveryGpu(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    using namespace simple_uv_test_detail;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const auto tex=texture(); const std::vector<std::uint32_t> indices{0,1,2};
    const auto decode=[](float value)
        { return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f); };
    const std::array<std::array<unsigned,4>,4> rgba{{
        {{255,32,16,255}},{{16,255,32,255}},{{32,16,255,255}},{{255,192,32,0}}}};
    const std::array<float,4> tint{{128.f/255,1,192.f/255,128.f/255}};
    for(unsigned scenario=0;scenario<2;++scenario)
    {
        const bool skinned=scenario!=0;
        auto recovered=vertices(3);
        if(skinned)
        {
            // These identical rest positions become distinct GPU positions:
            // the differing joint indices must survive recovery unchanged.
            recovered[0].position=recovered[1].position={{0,0,.25f}};
            recovered[2].position={{0,1.5f,.25f}};
            recovered[1].weights={{1.5f,0,0,0}};
        }
        else
        {
            recovered[0].position={{-.875f,-.875f,.25f}};
            recovered[1].position={{ .875f,-.875f,.25f}};
            recovered[2].position={{-.875f, .875f,.25f}};
        }
        recovered[0].uv={{0,1}}; recovered[1].uv={{1,1}}; recovered[2].uv={{nan,0}};
        for(auto& vertex:recovered) { vertex.color={{128,255,192,128}}; vertex.normal={{.6f,0,.8f}}; }
        const auto raw=recovered;
        // Independently specified expected coordinates: the missing top U is
        // the mean of the two original incident corner U values, (0+1)/2.
        auto finiteOracle=raw; finiteOracle[2].uv[0]=.5f;
        SimpleUVRecoveryStats stats;
        require(recoverSimpleInvalidUVs(recovered,indices,stats)==GrassCheck::Ready &&
            stats.repairedVertices==1 && stats.repairedComponents==1 && stats.neighborComponents==1 &&
            stats.zeroFallbackComponents==0 && sameBytes(recovered,finiteOracle),
            "visible static/rigged UV recovery matches independent finite corner oracle");
        const auto recoveredSource=source(recovered,indices,tex,skinned);
        const auto oracleSource=source(finiteOracle,indices,tex,skinned);
        GrassSnapshot recoveredSnapshot,oracleSnapshot;
        require(recoveredSnapshot.capture({1787,1789,1801,1811},&recoveredSource,1)==GrassCheck::Ready &&
            oracleSnapshot.capture({1787,1789,1801,1811},&oracleSource,1)==GrassCheck::Ready &&
            recoveredSnapshot.draws().size()==1 && recoveredSnapshot.vertices().size()==3 &&
            recoveredSnapshot.indices()==indices,
            "drawable recovery retains every draw, vertex, index and independently owned snapshot");
        // Destroy caller geometry after snapshot capture; GPU checks must use
        // its owned copy and the producer fence, not our temporary vectors.
        recovered.clear(); finiteOracle.clear();
        GrassFrameView view; view.width=view.height=32; view.clear={{-2,-2,-2,-2}};
        view.matrices.resize(1); auto& matrix=view.matrices[0];
        matrix.modelView=matrix.modelViewProjection={{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
        matrix.normalTransform={{1,0,0,0, 0,1,0,0, 0,0,1,0}};
        if(skinned) matrix.skin.joints={{{1,0,0,-.75f, 0,1,0,-.75f, 0,0,1,0}},
                                      {{1,0,0, .75f, 0,1,0,-.75f, 0,0,1,0}}};
        std::size_t opaquePixels=0,maskedPixels=0;
        for(const auto mode:{TexturedMeshMode::OpaqueSimple,TexturedMeshMode::AlphaMask})
        {
            const auto actual=raster(device,queue,recoveredSnapshot,view,mode);
            const auto expected=raster(device,queue,oracleSnapshot,view,mode);
            require(sameRaster(actual,expected),
                "visible recovered UV produces byte-identical four MRTs and depth to independent finite draw");
            const bool mask=mode==TexturedMeshMode::AlphaMask;
            std::size_t visible=0,scalarSamples=0,holes=0;
            const double lower=skinned?-.75:-.875,span=skinned?1.5:1.75;
            for(unsigned y=0;y<32;++y) for(unsigned x=0;x<32;++x)
            {
                const auto pixel=y*32+x,offset=pixel*4;
                if(actual.depth[pixel]!=1) ++visible;
                // Independent screen-space barycentric interpolation, away
                // from raster and texture boundaries to avoid tie rounding.
                const double ndcX=(double(x)+.5)/16-1,ndcY=1-(double(y)+.5)/16;
                const double b=(ndcX-lower)/span,c=(ndcY-lower)/span,a=1-b-c;
                if(a<.04 || b<.04 || c<.04) continue;
                const double u=b+.5*c,v=a+b;
                if(std::fabs(u-.5)<.02 || std::fabs(v-.5)<.02) continue;
                ++scalarSamples;
                const unsigned texel=(v>=.5?2u:0u)+(u>=.5?1u:0u);
                if(mask && rgba[texel][3]==0)
                {
                    ++holes; require(actual.depth[pixel]==1,"recovered alpha mask preserves native depth holes");
                    for(const auto& target:actual.targets) for(unsigned component=0;component<4;++component)
                        require(target[offset+component]==-2,"discarded recovered UV leaves every MRT untouched");
                    continue;
                }
                require(actual.depth[pixel]==.25f,"visible recovered geometry keeps exact native depth");
                for(unsigned component=0;component<3;++component)
                    require(std::fabs(actual.targets[0][offset+component]-
                        decode(rgba[texel][component]/255.f)*tint[component])<.006f,
                        "recovered UV interpolation samples scalar-oracle 2x2 sRGB color and vertex tint");
                require(actual.targets[0][offset+3]==0,"Simple/AlphaMask diffuse alpha follows original pool semantics");
                for(unsigned component=0;component<4;++component)
                {
                    require(std::fabs(actual.targets[1][offset+component]-(mask?0:tint[3]))<.0001f,
                        "recovered UV preserves Simple and AlphaMask specular semantics");
                    require(actual.targets[3][offset+component]==0,"recovered UV preserves emissive MRT");
                }
                const std::array<float,4> normal{{.6f/std::sqrt(14.4f)+.5f,.5f,mask?0:tint[3],.34f}};
                for(unsigned component=0;component<4;++component)
                    require(std::fabs(actual.targets[2][offset+component]-normal[component])<.0001f,
                        "recovered UV preserves normal/environment/atmosphere MRT");
            }
            require(visible>80 && scalarSamples>80 && (!mask || holes>10),
                "recovery renders a substantial textured triangle including genuine alpha-mask holes");
            if(mask) maskedPixels=visible; else opaquePixels=visible;
        }
        require(maskedPixels<opaquePixels,
            "Simple remains opaque while recovered AlphaMask discards transparent texels");
    }
    std::cout<<"[PASS] Native Simple/AlphaMask drawable UV GPU: independent finite UV and scalar barycentric texture oracle, four MRTs/depth, genuine mask holes, differing-bone rest-pose inflation, owned geometry and fence retirement"<<std::endl;
}
}
