// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include <algorithm>
#include <utility>

namespace firedodo_native
{
struct WaterExclusionVertex
{
    std::array<float,3> position{};
};

// The linked simpleNoAtmosV/simpleColorF pass consumes position, its actual
// MVP and uniform color only. It has no skinning, texture or water-clip input.
struct WaterExclusionDrawState
{
    std::array<float,16> modelViewProjection{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    float value=1;
    bool depthTest=true,depthWrite=true,depthClamp=false,cullEnabled=false;
    std::uint32_t depthFunction=0x0203,cullFace=0x0405,frontFace=0x0901;
    bool valid() const
    {
        for(float component:modelViewProjection) if(!std::isfinite(component)) return false;
        return (value==0 || value==1) && depthFunction>=0x0200 && depthFunction<=0x0207 &&
            (cullFace==0x0404 || cullFace==0x0405 || cullFace==0x0408) &&
            (frontFace==0x0900 || frontFace==0x0901);
    }
};

struct WaterExclusionDrawSource
{
    Id resource=0,revision=0;
    const WaterExclusionVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    WaterExclusionDrawState state;
};
struct WaterExclusionDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    WaterExclusionDrawState state;
};

// A complete empty invocation is a valid clear-white mask. Deep ownership of
// every actual draw preserves duplicated water-plane invocations and the
// following black PASS_INVISIBLE tape without scene image/depth readback.
class WaterExclusionSnapshot
{
    GrassIdentity mIdentity;
    Extent mExtent;
    std::vector<WaterExclusionVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<WaterExclusionDraw> mDraws;
    GrassCaptureDiagnostic mDiagnostic;
    bool mReady=false;
public:
    static constexpr std::size_t maxDraws=32768,maxVertices=4194304,maxIndices=12582912;
    GrassCheck capture(GrassIdentity identity,Extent extent,const WaterExclusionDrawSource* source,
        std::size_t count)
    {
        *this={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!extent.valid() || extent.width>4096 || extent.height>4096) return GrassCheck::InvalidData;
        if(count && !source) return GrassCheck::Missing;
        if(count>maxDraws) { mDiagnostic={0,count,0,"water-exclusion-draw-limit",float(maxDraws)}; return GrassCheck::Limit; }
        WaterExclusionSnapshot candidate; candidate.mIdentity=identity; candidate.mExtent=extent;
        try
        {
            candidate.mDraws.reserve(count);
            for(std::size_t draw=0;draw<count;++draw)
            {
                const auto& input=source[draw];
                if(!input.resource || !input.revision) return GrassCheck::InvalidIdentity;
                if(!input.vertices || !input.indices) return GrassCheck::Missing;
                if(!input.vertexCount || !input.indexCount || input.indexCount%3 || !input.state.valid())
                    return GrassCheck::InvalidData;
                if(input.vertexCount>maxVertices-candidate.mVertices.size())
                    { mDiagnostic={draw,input.vertexCount,0,"water-exclusion-vertex-limit",float(maxVertices)}; return GrassCheck::Limit; }
                if(input.indexCount>maxIndices-candidate.mIndices.size())
                    { mDiagnostic={draw,input.indexCount,0,"water-exclusion-index-limit",float(maxIndices)}; return GrassCheck::Limit; }
                for(std::size_t vertex=0;vertex<input.vertexCount;++vertex)
                    for(unsigned component=0;component<3;++component)
                        if(!std::isfinite(input.vertices[vertex].position[component]))
                        {
                            mDiagnostic={draw,vertex,component,"water-exclusion-position",input.vertices[vertex].position[component]};
                            return GrassCheck::InvalidData;
                        }
                for(std::size_t index=0;index<input.indexCount;++index)
                    if(input.indices[index]>=input.vertexCount)
                    {
                        mDiagnostic={draw,index,0,"water-exclusion-index",float(input.indices[index])};
                        return GrassCheck::InvalidData;
                    }
                WaterExclusionDraw owned; owned.resource=input.resource; owned.revision=input.revision;
                owned.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
                owned.vertexCount=static_cast<std::uint32_t>(input.vertexCount);
                owned.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
                owned.indexCount=static_cast<std::uint32_t>(input.indexCount); owned.state=input.state;
                candidate.mVertices.insert(candidate.mVertices.end(),input.vertices,input.vertices+input.vertexCount);
                candidate.mIndices.insert(candidate.mIndices.end(),input.indices,input.indices+input.indexCount);
                candidate.mDraws.push_back(std::move(owned));
            }
        }
        catch(...) { return GrassCheck::Limit; }
        candidate.mReady=true; *this=std::move(candidate); return GrassCheck::Ready;
    }
    bool ready() const { return mReady; }
    const GrassIdentity& identity() const { return mIdentity; }
    Extent extent() const { return mExtent; }
    const std::vector<WaterExclusionVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<WaterExclusionDraw>& draws() const { return mDraws; }
    const GrassCaptureDiagnostic& diagnostic() const { return mDiagnostic; }
};
}
