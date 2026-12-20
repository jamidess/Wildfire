// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include <cstdint>
#include <vector>

namespace firedodo_native
{
// Actual post-deferred fullbright-shiny draw state. Vertex color alpha is the
// authored environment strength; diffuse texture alpha is not transparency.
// Main-view post-deferred GL normally writes RGB while preserving glow alpha.
struct FullbrightShinyDrawState
{
    bool depthTest=true,depthWrite=true,cullEnabled=true,blendEnabled=true;
    std::uint32_t depthFunction=0x0203,cullFace=0x0405,frontFace=0x0901;
    std::uint32_t blendSource=0x0302,blendDestination=0x0303;
    std::uint32_t alphaBlendSource=0,alphaBlendDestination=0x0303;
    std::uint32_t blendEquationRgb=0x8006,blendEquationAlpha=0x8006;
    std::uint8_t colorWriteMask=7;
    std::array<std::uint32_t,4> textureSwizzle{{6403,6404,6405,6406}};
    static bool validFactor(std::uint32_t value) {
        return value<=1 || (value>=0x0300 && value<=0x0308);
    }
    static bool validEquation(std::uint32_t value) {
        return value==0x8006 || value==0x8007 || value==0x8008 ||
            value==0x800A || value==0x800B;
    }
    bool valid() const {
        if(depthFunction<0x0200 || depthFunction>0x0207 ||
            (cullFace!=0x0404 && cullFace!=0x0405) ||
            (frontFace!=0x0900 && frontFace!=0x0901) || colorWriteMask>15 ||
            !validFactor(blendSource) || !validFactor(blendDestination) ||
            !validFactor(alphaBlendSource) || !validFactor(alphaBlendDestination) ||
            !validEquation(blendEquationRgb) || !validEquation(blendEquationAlpha)) return false;
        for(auto value:textureSwizzle)
            if(value!=0 && value!=1 && (value<6403 || value>6406)) return false;
        return true;
    }
};
struct FullbrightShinyDrawSource
{
    GrassDrawSource geometry;
    FullbrightShinyDrawState state;
};

// One owned static/rigged generation, without source GL objects or images of
// the rendered scene. Capture preserves raw ordered vertices/colors/indices,
// texture transforms and the per-draw hardware state. No alpha cutoff is used.
class FullbrightShinySnapshot
{
    GrassSnapshot mGeometry;
    std::vector<FullbrightShinyDrawState> mStates;
    std::uint64_t mTextureBytes=0;
public:
    static constexpr std::size_t maxDraws=GrassSnapshot::maxDraws;
    static constexpr std::size_t maxVertices=GrassSnapshot::maxVertices;
    static constexpr std::size_t maxIndices=GrassSnapshot::maxIndices;
    static constexpr std::size_t maxTextures=GrassSnapshot::maxCaptureTextures;
    static constexpr std::uint64_t maxTextureBytes=512ull*1024*1024;
    void clear() { mGeometry.clear(); mStates.clear(); mTextureBytes=0; }
    bool ready() const { return mGeometry.ready() && mStates.size()==mGeometry.draws().size(); }
    const GrassIdentity& identity() const { return mGeometry.identity(); }
    const GrassSnapshot& geometry() const { return mGeometry; }
    const std::vector<FullbrightShinyDrawState>& states() const { return mStates; }
    std::uint64_t textureBytes() const { return ready()?mTextureBytes:0; }
    GrassCheck capture(const GrassIdentity& identity,const FullbrightShinyDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        try {
            std::vector<GrassDrawSource> geometry;
            std::vector<FullbrightShinyDrawState> states;
            geometry.reserve(count); states.reserve(count);
            for(std::size_t at=0;at<count;++at) {
                if(!sources[at].state.valid()) {
                    if(diagnostic) *diagnostic={at,0,0,"fullbright-shiny-state",0};
                    return GrassCheck::InvalidData;
                }
                geometry.push_back(sources[at].geometry); states.push_back(sources[at].state);
            }
            GrassSnapshot candidate;
            const auto checked=candidate.capture(identity,geometry.data(),geometry.size(),diagnostic,
                maxTextures,maxTextureBytes);
            if(checked!=GrassCheck::Ready) return checked;
            std::uint64_t bytes=0;
            for(const auto& texture:candidate.textures())
                for(const auto& mip:texture.mips) bytes+=mip.bytes.size();
            mGeometry=std::move(candidate); mStates=std::move(states); mTextureBytes=bytes;
            return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};

// Source BUMP enables blending around shiny draws. Alpha output is one and
// RGB-only writes preserve the shared glow channel; texture alpha is unused.
inline bool probeFullbrightShinySourceState(const FullbrightShinyDrawState& state)
{
    return state.valid() && state.depthTest && state.depthWrite && state.depthFunction==0x0203 &&
        state.cullEnabled && state.cullFace==0x0405 && state.frontFace==0x0901 && state.colorWriteMask==7 &&
        state.blendEnabled && state.blendSource==0x0302 && state.blendDestination==0x0303 &&
        state.blendEquationRgb==0x8006;
}
inline bool probeFullbrightShinySourceOrder(const FullbrightShinySnapshot& source)
{
    const auto& geometry=source.geometry();
    if(source.states().size()!=geometry.draws().size())return false;
    bool rigged=false;
    for(std::size_t index=0;index<geometry.draws().size();++index)
    {
        const auto& draw=geometry.draws()[index];
        if(!probeFullbrightShinySourceState(source.states()[index]) || (rigged && !draw.skinned))return false;
        rigged|=draw.skinned;
    }
    return true;
}
inline bool probeFullbrightShinySourceInputEmpty(const FullbrightShinySnapshot& source,const GrassFrameView& view)
{
    const auto& geometry=source.geometry();const auto& id=source.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision && source.states().empty() &&
        geometry.vertices().empty() && geometry.indices().empty() && geometry.draws().empty() &&
        geometry.textures().empty() && !view.width && !view.height && view.matrices.empty() &&
        view.clear==std::array<float,4>{};
}
inline bool probeFullbrightShinySourceGeometryValid(const FullbrightShinySnapshot& source,const GrassFrameView& view,
    Id frame,Extent extent)
{
    const auto& geometry=source.geometry();
    if(!frame || frame==invalidCompletion || !extent.valid() || !source.ready() ||
        source.identity().frame!=frame || !view.valid(geometry.draws().size()) ||
        view.width!=extent.width || view.height!=extent.height || !probeFullbrightShinySourceOrder(source))return false;
    for(std::size_t index=0;index<geometry.draws().size();++index)
    {
        const auto& draw=geometry.draws()[index];const auto& pose=view.matrices[index];
        if(draw.skinned!=!pose.skin.joints.empty() || !draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
            draw.firstVertex>geometry.vertices().size() || draw.vertexCount>geometry.vertices().size()-draw.firstVertex ||
            draw.firstIndex>geometry.indices().size() || draw.indexCount>geometry.indices().size()-draw.firstIndex ||
            draw.textureIndex>=geometry.textures().size())return false;
        for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
            if(geometry.indices()[at]<draw.firstVertex || geometry.indices()[at]-draw.firstVertex>=draw.vertexCount)return false;
        if(draw.skinned)for(std::size_t at=draw.firstVertex;at<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++at)
            if(!validSkinWeights(geometry.vertices()[at].weights,pose.skin.joints.size()))return false;
    }
    return true;
}
inline bool probeShinySourceState(const FullbrightShinyDrawState& state)
{return probeFullbrightShinySourceState(state);}
inline bool probeShinySourceOrder(const FullbrightShinySnapshot& source)
{return probeFullbrightShinySourceOrder(source);}
inline bool probeShinySourceInputEmpty(const FullbrightShinySnapshot& source,const GrassFrameView& view)
{return probeFullbrightShinySourceInputEmpty(source,view);}
inline bool probeShinySourceGeometryValid(const FullbrightShinySnapshot& source,const GrassFrameView& view,
    Id frame,Extent extent)
{return probeFullbrightShinySourceGeometryValid(source,view,frame,extent);}
}
