// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include <algorithm>
#include <utility>

namespace firedodo_native
{
// POST_BUMP consumes two authored coordinate streams. Normals, tangents and
// colors are not shader inputs and therefore are neither invented nor required.
struct PostBumpVertex
{
    std::array<float,3> position{};
    std::array<float,2> uv0{},uv1{};
    std::array<float,4> weights{};
};

struct PostBumpDrawState
{
    bool depthTest=true,depthWrite=false,cullEnabled=true,blendEnabled=true;
    std::uint32_t depthFunction=0x0203,cullFace=0x0405,frontFace=0x0901;
    std::uint32_t blendSource=0x0306,blendDestination=0x0300;
    std::uint32_t alphaBlendSource=0x0306,alphaBlendDestination=0x0300;
    std::uint32_t blendEquationRgb=0x8006,blendEquationAlpha=0x8006;
    std::uint8_t colorWriteMask=7;
    std::array<std::array<std::uint32_t,4>,2> textureSwizzles{{
        {{6403,6404,6405,6406}},{{6403,6404,6405,6406}}}};
    bool polygonOffsetFill=true;
    float polygonOffsetFactor=-1;
    std::int32_t polygonOffsetUnits=-1;
    std::uint32_t polygonOffsetDepthBits=24;
    // Measured on the source GL D24 implementation, not a D32 hardware unit.
    float polygonOffsetDepthUnit=0;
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
            !validEquation(blendEquationRgb) || !validEquation(blendEquationAlpha) ||
            !std::isfinite(polygonOffsetFactor) || std::abs(polygonOffsetFactor)>65536.f ||
            !std::isfinite(polygonOffsetDepthUnit)) return false;
        if(polygonOffsetFill && (polygonOffsetDepthBits!=24 ||
            polygonOffsetDepthUnit<.5f/16777215.f ||
            polygonOffsetDepthUnit>16.f/16777215.f)) return false;
        for(const auto& swizzle:textureSwizzles) for(auto value:swizzle)
            if(value!=0 && value!=1 && (value<6403 || value>6406)) return false;
        return true;
    }
};

struct PostBumpDrawSource
{
    Id resource=0,revision=0;
    const PostBumpVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::array<const SkyTextureSnapshot*,2> textures{};
    std::array<float,16> model{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    PostBumpDrawState state;
    bool skinned=false;
};
struct PostBumpDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    std::array<std::uint32_t,2> textureIndices{},samplerIndices{};
    std::array<float,16> model{},textureMatrix{};
    bool skinned=false;
};

inline bool samePostBumpTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
        a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip ||
        a.mips.size()!=b.mips.size()) return false;
    for(std::size_t at=0;at<a.mips.size();++at)
        if(a.mips[at].width!=b.mips[at].width || a.mips[at].height!=b.mips[at].height ||
            a.mips[at].bytes!=b.mips[at].bytes) return false;
    return true;
}
inline bool samePostBumpSampler(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    return a.u==b.u && a.v==b.v && a.filter==b.filter &&
        (!skyTextureUsesMips(a.filter) || a.mips.size()==b.mips.size());
}

class PostBumpSnapshot
{
    GrassIdentity mIdentity;
    std::vector<PostBumpVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<PostBumpDraw> mDraws;
    std::vector<PostBumpDrawState> mStates;
    std::vector<SkyTextureSnapshot> mTextures;
    std::vector<std::uint32_t> mSamplerTextureIndices;
    std::uint64_t mTextureBytes=0;
public:
    static constexpr std::size_t maxDraws=GrassSnapshot::maxDraws;
    static constexpr std::size_t maxVertices=GrassSnapshot::maxVertices;
    static constexpr std::size_t maxIndices=GrassSnapshot::maxIndices;
    static constexpr std::size_t maxTextures=GrassSnapshot::maxCaptureTextures;
    static constexpr std::size_t maxSamplers=512;
    static constexpr std::uint64_t maxTextureBytes=512ull*1024*1024;
    void clear() {
        mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear(); mStates.clear();
        mTextures.clear(); mSamplerTextureIndices.clear(); mTextureBytes=0;
    }
    bool ready() const {
        return mIdentity.valid() && !mVertices.empty() && !mIndices.empty() &&
            !mDraws.empty() && mDraws.size()==mStates.size() && !mTextures.empty() &&
            !mSamplerTextureIndices.empty();
    }
    const GrassIdentity& identity() const { return mIdentity; }
    const std::vector<PostBumpVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<PostBumpDraw>& draws() const { return mDraws; }
    const std::vector<PostBumpDrawState>& states() const { return mStates; }
    const std::vector<SkyTextureSnapshot>& textures() const { return mTextures; }
    const std::vector<std::uint32_t>& samplerTextureIndices() const { return mSamplerTextureIndices; }
    std::uint64_t textureBytes() const { return ready()?mTextureBytes:0; }
    GrassCheck capture(const GrassIdentity& identity,const PostBumpDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        std::size_t totalVertices=0,totalIndices=0; bool weightedSeen=false;
        for(std::size_t at=0;at<count;++at) {
            const auto& source=sources[at];
            const auto invalid=[&](const char* attribute,std::size_t element=0,
                std::size_t component=0,float value=0) {
                if(diagnostic) *diagnostic={at,element,component,attribute,value};
                return GrassCheck::InvalidData;
            };
            const auto finite=[&](const auto& values,const char* attribute,std::size_t element) {
                for(std::size_t lane=0;lane<values.size();++lane)
                    if(!std::isfinite(values[lane])) {
                        invalid(attribute,element,lane,values[lane]); return false;
                    }
                return true;
            };
            if(!source.resource || !source.revision || !source.vertices || !source.indices ||
                !source.vertexCount || !source.indexCount || !source.textures[0] || !source.textures[1])
                return GrassCheck::Missing;
            if(source.indexCount%3) return invalid("post-bump-triangle-index-count");
            if(!source.state.valid()) return invalid("post-bump-state");
            if(weightedSeen && !source.skinned) return invalid("post-bump-static-after-weighted");
            weightedSeen|=source.skinned;
            if(source.vertexCount>maxVertices-totalVertices || source.indexCount>maxIndices-totalIndices)
                return GrassCheck::Limit;
            if(!finite(source.model,"model",0) || !finite(source.textureMatrix,"texture-matrix",0))
                return GrassCheck::InvalidData;
            for(std::size_t role=0;role<2;++role) {
                const auto check=source.textures[role]->validate();
                if(check==SkyTextureCheck::Missing) return GrassCheck::Missing;
                if(check==SkyTextureCheck::Limit) return GrassCheck::Limit;
                if(check==SkyTextureCheck::InvalidIdentity) return GrassCheck::InvalidIdentity;
                if(check!=SkyTextureCheck::Ready || source.textures[role]->role!=SkyTextureRole::Environment)
                    return GrassCheck::Unsupported;
            }
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex) {
                const auto& value=source.vertices[vertex];
                if(!finite(value.position,"position",vertex) || !finite(value.uv0,"uv0",vertex) ||
                    !finite(value.uv1,"uv1",vertex) || !finite(value.weights,"weights",vertex))
                    return GrassCheck::InvalidData;
                if(source.skinned && !validSkinWeights(value.weights,SkinPalette::maxJoints))
                    return invalid("skin-weights",vertex);
            }
            for(std::size_t corner=0;corner<source.indexCount;++corner)
                if(source.indices[corner]>=source.vertexCount)
                    return invalid("index",corner,0,static_cast<float>(source.indices[corner]));
            totalVertices+=source.vertexCount; totalIndices+=source.indexCount;
        }
        try {
            PostBumpSnapshot candidate;
            candidate.mVertices.reserve(totalVertices); candidate.mIndices.reserve(totalIndices);
            candidate.mDraws.reserve(count); candidate.mStates.reserve(count);
            for(std::size_t at=0;at<count;++at) {
                const auto& source=sources[at]; PostBumpDraw draw;
                draw.resource=source.resource; draw.revision=source.revision; draw.skinned=source.skinned;
                draw.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
                draw.vertexCount=static_cast<std::uint32_t>(source.vertexCount);
                draw.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
                draw.indexCount=static_cast<std::uint32_t>(source.indexCount);
                draw.model=source.model; draw.textureMatrix=source.textureMatrix;
                for(std::size_t role=0;role<2;++role) {
                    const auto& texture=*source.textures[role]; std::size_t image=0;
                    for(;image<candidate.mTextures.size();++image)
                        if(samePostBumpTexture(texture,candidate.mTextures[image])) break;
                    if(image==candidate.mTextures.size()) {
                        if(image>=maxTextures) {
                            if(diagnostic) *diagnostic={at,role,0,"post-bump-texture-limit",0};
                            return GrassCheck::Limit;
                        }
                        for(const auto& mip:texture.mips) {
                            if(mip.bytes.size()>maxTextureBytes-candidate.mTextureBytes) {
                                if(diagnostic) *diagnostic={at,role,0,"post-bump-texture-byte-limit",0};
                                return GrassCheck::Limit;
                            }
                            candidate.mTextureBytes+=mip.bytes.size();
                        }
                        candidate.mTextures.push_back(texture);
                    }
                    draw.textureIndices[role]=static_cast<std::uint32_t>(image);
                    std::size_t sampler=0;
                    for(;sampler<candidate.mSamplerTextureIndices.size();++sampler)
                        if(samePostBumpSampler(texture,candidate.mTextures[candidate.mSamplerTextureIndices[sampler]])) break;
                    if(sampler==candidate.mSamplerTextureIndices.size()) {
                        if(sampler>=maxSamplers) {
                            if(diagnostic) *diagnostic={at,role,0,"post-bump-sampler-limit",0};
                            return GrassCheck::Limit;
                        }
                        candidate.mSamplerTextureIndices.push_back(static_cast<std::uint32_t>(image));
                    }
                    draw.samplerIndices[role]=static_cast<std::uint32_t>(sampler);
                }
                candidate.mVertices.insert(candidate.mVertices.end(),source.vertices,source.vertices+source.vertexCount);
                for(std::size_t corner=0;corner<source.indexCount;++corner)
                    candidate.mIndices.push_back(draw.firstVertex+source.indices[corner]);
                candidate.mDraws.push_back(draw); candidate.mStates.push_back(source.state);
            }
            candidate.mIdentity=identity; *this=std::move(candidate); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};

// Stable first-referenced compaction. Failure leaves both caller streams intact.
inline GrassCheck compactPostBumpIndexedVertices(std::vector<PostBumpVertex>& vertices,
    std::vector<std::uint32_t>& indices)
{
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>PostBumpSnapshot::maxVertices || indices.size()>PostBumpSnapshot::maxIndices)
        return GrassCheck::Limit;
    if(indices.size()%3) return GrassCheck::InvalidData;
    for(auto index:indices) if(index>=vertices.size()) return GrassCheck::InvalidData;
    try {
        std::vector<std::uint32_t> remap(vertices.size(),(std::numeric_limits<std::uint32_t>::max)());
        std::vector<PostBumpVertex> compact; std::vector<std::uint32_t> rewritten;
        compact.reserve((std::min)(vertices.size(),indices.size())); rewritten.reserve(indices.size());
        for(auto index:indices) {
            auto& mapped=remap[index];
            if(mapped==(std::numeric_limits<std::uint32_t>::max)()) {
                mapped=static_cast<std::uint32_t>(compact.size()); compact.push_back(vertices[index]);
            }
            rewritten.push_back(mapped);
        }
        vertices=std::move(compact); indices=std::move(rewritten); return GrassCheck::Ready;
    }
    catch(...) { return GrassCheck::Limit; }
}

// Stock post-deferred emboss multiplies the prior RGB by twice its scalar
// result. Its measured source D24 offset is reproduced in the pixel shader;
// it tests the shared depth without writing a new geometry generation.
inline bool probePostBumpSourceState(const PostBumpDrawState& state)
{
    return state.valid() && state.depthTest && !state.depthWrite && state.depthFunction==0x0203 &&
        state.cullEnabled && state.cullFace==0x0405 && state.frontFace==0x0901 && state.colorWriteMask==7 &&
        state.blendEnabled && state.blendSource==0x0306 && state.blendDestination==0x0300 &&
        state.blendEquationRgb==0x8006 && state.polygonOffsetFill &&
        state.polygonOffsetFactor==-1.f && state.polygonOffsetUnits==-1;
}
inline bool probePostBumpSourceOrder(const PostBumpSnapshot& source)
{
    if(source.states().size()!=source.draws().size())return false;
    bool rigged=false;
    for(std::size_t index=0;index<source.draws().size();++index)
    {
        const auto& draw=source.draws()[index];
        if((rigged && !draw.skinned) || !probePostBumpSourceState(source.states()[index]))return false;
        rigged|=draw.skinned;
    }
    return true;
}
inline bool probePostBumpSourceInputEmpty(const PostBumpSnapshot& source,const GrassFrameView& view)
{
    const auto& id=source.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision &&
        source.vertices().empty() && source.indices().empty() && source.draws().empty() &&
        source.states().empty() && source.textures().empty() && source.samplerTextureIndices().empty() &&
        !view.width && !view.height && view.matrices.empty() && view.clear==std::array<float,4>{};
}
inline bool probePostBumpSourceGeometryValid(const PostBumpSnapshot& source,const GrassFrameView& view,
    Id frame,Extent extent)
{
    if(!frame || frame==invalidCompletion || !extent.valid() || !source.ready() ||
        source.identity().frame!=frame || !view.valid(source.draws().size()) ||
        view.width!=extent.width || view.height!=extent.height || !probePostBumpSourceOrder(source))return false;
    for(const auto image:source.samplerTextureIndices())if(image>=source.textures().size())return false;
    for(std::size_t index=0;index<source.draws().size();++index)
    {
        const auto& draw=source.draws()[index];const auto& palette=view.matrices[index].skin.joints;
        if(draw.skinned!=!palette.empty() || !draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
            draw.firstVertex>source.vertices().size() || draw.vertexCount>source.vertices().size()-draw.firstVertex ||
            draw.firstIndex>source.indices().size() || draw.indexCount>source.indices().size()-draw.firstIndex)return false;
        for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
            if(source.indices()[at]<draw.firstVertex || source.indices()[at]-draw.firstVertex>=draw.vertexCount)return false;
        for(unsigned role=0;role<2;++role)
            if(draw.textureIndices[role]>=source.textures().size() ||
                draw.samplerIndices[role]>=source.samplerTextureIndices().size())return false;
        if(draw.skinned)for(std::size_t at=draw.firstVertex;
            at<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++at)
            if(!validSkinWeights(source.vertices()[at].weights,palette.size()))return false;
    }
    return true;
}
}
