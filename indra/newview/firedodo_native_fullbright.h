// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_fullbright_shiny.h"
#include <algorithm>
#include <utility>

namespace firedodo_native
{
// The ordinary fullbright source consumes position, UV and authored byte color.
// It does not fetch normals, tangents or reflection-material parameters.
struct FullbrightVertex
{
    std::array<float,3> position{};
    std::array<float,2> uv{};
    std::array<std::uint8_t,4> color{};
    std::array<float,4> weights{};
};
struct FullbrightDrawState:FullbrightShinyDrawState
{
    bool alphaMask=false;
    float minimumAlpha=0;
    bool valid() const {
        return FullbrightShinyDrawState::valid() && std::isfinite(minimumAlpha) &&
            minimumAlpha>=0 && minimumAlpha<=1;
    }
};
struct FullbrightDrawSource
{
    Id resource=0,revision=0;
    const FullbrightVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    const SkyTextureSnapshot* texture=nullptr;
    std::array<float,16> model{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    FullbrightDrawState state;
    bool skinned=false;
};
struct FullbrightDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    std::uint32_t textureIndex=0,samplerIndex=0;
    std::array<float,16> model{},textureMatrix{};
    bool skinned=false;
};
enum class FullbrightCaptureOrder { BaseStaticThenRigged,ImpostorAlphaRiggedThenStatic };
inline bool sameFullbrightTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
        a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip ||
        a.mips.size()!=b.mips.size()) return false;
    for(std::size_t at=0;at<a.mips.size();++at)
        if(a.mips[at].width!=b.mips[at].width || a.mips[at].height!=b.mips[at].height ||
            a.mips[at].bytes!=b.mips[at].bytes) return false;
    return true;
}
inline bool sameFullbrightSampler(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    return a.u==b.u && a.v==b.v && a.filter==b.filter &&
        (!skyTextureUsesMips(a.filter) || a.mips.size()==b.mips.size());
}
class FullbrightSnapshot
{
    GrassIdentity mIdentity;
    std::vector<FullbrightVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<FullbrightDraw> mDraws;
    std::vector<FullbrightDrawState> mStates;
    std::vector<SkyTextureSnapshot> mTextures;
    std::vector<std::uint32_t> mSamplerTextureIndices;
    std::uint64_t mTextureBytes=0;
    FullbrightCaptureOrder mOrder=FullbrightCaptureOrder::BaseStaticThenRigged;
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
        mOrder=FullbrightCaptureOrder::BaseStaticThenRigged;
    }
    bool ready() const {
        return mIdentity.valid() && !mVertices.empty() && !mIndices.empty() &&
            !mDraws.empty() && mDraws.size()==mStates.size() && !mTextures.empty() &&
            !mSamplerTextureIndices.empty();
    }
    const GrassIdentity& identity() const { return mIdentity; }
    FullbrightCaptureOrder captureOrder() const { return mOrder; }
    const std::vector<FullbrightVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<FullbrightDraw>& draws() const { return mDraws; }
    const std::vector<FullbrightDrawState>& states() const { return mStates; }
    const std::vector<SkyTextureSnapshot>& textures() const { return mTextures; }
    const std::vector<std::uint32_t>& samplerTextureIndices() const { return mSamplerTextureIndices; }
    std::uint64_t textureBytes() const { return ready()?mTextureBytes:0; }
    GrassCheck capture(const GrassIdentity& identity,const FullbrightDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr,
        FullbrightCaptureOrder order=FullbrightCaptureOrder::BaseStaticThenRigged)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        if(order!=FullbrightCaptureOrder::BaseStaticThenRigged && order!=FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic)return GrassCheck::Unsupported;
        std::size_t totalVertices=0,totalIndices=0; bool maskSeen=false,weightedSeen=false,staticSeen=false;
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
                !source.vertexCount || !source.indexCount || !source.texture) return GrassCheck::Missing;
            if(source.indexCount%3) return invalid("fullbright-triangle-index-count");
            if(!source.state.valid()) return invalid("fullbright-state");
            if(order==FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic) {
                if(!source.state.alphaMask || !source.state.blendEnabled || source.state.colorWriteMask!=15)
                    return invalid("impostor-alpha-source-mask-blend-state");
                if(staticSeen && source.skinned)return invalid("impostor-alpha-rigged-after-static");
                staticSeen|=!source.skinned;
            } else {
                if(maskSeen && !source.state.alphaMask) return invalid("fullbright-ordinary-after-mask");
                if(!maskSeen && source.state.alphaMask) { maskSeen=true; weightedSeen=false; }
                if(weightedSeen && !source.skinned) return invalid("fullbright-static-after-weighted");
                weightedSeen|=source.skinned;
            }
            if(source.vertexCount>maxVertices-totalVertices || source.indexCount>maxIndices-totalIndices)
                return GrassCheck::Limit;
            if(!finite(source.model,"model",0) || !finite(source.textureMatrix,"texture-matrix",0))
                return GrassCheck::InvalidData;
            const auto textureCheck=source.texture->validate();
            if(textureCheck==SkyTextureCheck::Missing) return GrassCheck::Missing;
            if(textureCheck==SkyTextureCheck::Limit) return GrassCheck::Limit;
            if(textureCheck==SkyTextureCheck::InvalidIdentity) return GrassCheck::InvalidIdentity;
            if(textureCheck!=SkyTextureCheck::Ready || source.texture->role!=SkyTextureRole::Environment)
                return GrassCheck::Unsupported;
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex) {
                const auto& value=source.vertices[vertex];
                if(!finite(value.position,"position",vertex) || !finite(value.uv,"uv",vertex) ||
                    !finite(value.weights,"weights",vertex)) return GrassCheck::InvalidData;
                if(source.skinned && !validSkinWeights(value.weights,SkinPalette::maxJoints))
                    return invalid("skin-weights",vertex);
            }
            for(std::size_t corner=0;corner<source.indexCount;++corner)
                if(source.indices[corner]>=source.vertexCount)
                    return invalid("index",corner,0,static_cast<float>(source.indices[corner]));
            totalVertices+=source.vertexCount; totalIndices+=source.indexCount;
        }
        try {
            FullbrightSnapshot candidate;
            candidate.mVertices.reserve(totalVertices); candidate.mIndices.reserve(totalIndices);
            candidate.mDraws.reserve(count); candidate.mStates.reserve(count);
            for(std::size_t at=0;at<count;++at) {
                const auto& source=sources[at]; FullbrightDraw draw;
                draw.resource=source.resource; draw.revision=source.revision; draw.skinned=source.skinned;
                draw.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
                draw.vertexCount=static_cast<std::uint32_t>(source.vertexCount);
                draw.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
                draw.indexCount=static_cast<std::uint32_t>(source.indexCount);
                draw.model=source.model; draw.textureMatrix=source.textureMatrix;
                const auto& texture=*source.texture; std::size_t image=0;
                for(;image<candidate.mTextures.size();++image)
                    if(sameFullbrightTexture(texture,candidate.mTextures[image])) break;
                if(image==candidate.mTextures.size()) {
                    if(image>=maxTextures) {
                        if(diagnostic) *diagnostic={at,0,0,"fullbright-texture-limit",0};
                        return GrassCheck::Limit;
                    }
                    for(const auto& mip:texture.mips) {
                        if(mip.bytes.size()>maxTextureBytes-candidate.mTextureBytes) {
                            if(diagnostic) *diagnostic={at,0,0,"fullbright-texture-byte-limit",0};
                            return GrassCheck::Limit;
                        }
                        candidate.mTextureBytes+=mip.bytes.size();
                    }
                    candidate.mTextures.push_back(texture);
                }
                draw.textureIndex=static_cast<std::uint32_t>(image);
                std::size_t sampler=0;
                for(;sampler<candidate.mSamplerTextureIndices.size();++sampler)
                    if(sameFullbrightSampler(texture,candidate.mTextures[candidate.mSamplerTextureIndices[sampler]])) break;
                if(sampler==candidate.mSamplerTextureIndices.size()) {
                    if(sampler>=maxSamplers) {
                        if(diagnostic) *diagnostic={at,0,0,"fullbright-sampler-limit",0};
                        return GrassCheck::Limit;
                    }
                    candidate.mSamplerTextureIndices.push_back(static_cast<std::uint32_t>(image));
                }
                draw.samplerIndex=static_cast<std::uint32_t>(sampler);
                candidate.mVertices.insert(candidate.mVertices.end(),source.vertices,source.vertices+source.vertexCount);
                for(std::size_t corner=0;corner<source.indexCount;++corner)
                    candidate.mIndices.push_back(draw.firstVertex+source.indices[corner]);
                candidate.mDraws.push_back(draw); candidate.mStates.push_back(source.state);
            }
            candidate.mIdentity=identity;candidate.mOrder=order; *this=std::move(candidate); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};
// Bounded probe sources admit only the stock ordinary post-lighting pools.
// renderDeferredLighting disables blending around these pools; BT_ALPHA only
// sets inactive factors here. Retain the observed factors and RGB-only writes.
inline bool probeFullbrightSourceState(const FullbrightDrawState& state,bool mask)
{
    return state.valid() && state.alphaMask==mask && state.depthTest && state.depthWrite &&
        state.depthFunction==0x0203 && state.cullEnabled && state.cullFace==0x0405 &&
        state.frontFace==0x0901 && state.colorWriteMask==7 && !state.blendEnabled;
}
inline bool probeFullbrightSourceOrder(const FullbrightSnapshot& geometry,bool mask)
{
    if(geometry.captureOrder()!=FullbrightCaptureOrder::BaseStaticThenRigged ||
        geometry.states().size()!=geometry.draws().size())return false;
    bool rigged=false;
    for(std::size_t index=0;index<geometry.draws().size();++index)
    {
        const auto& draw=geometry.draws()[index];
        if(!probeFullbrightSourceState(geometry.states()[index],mask) || (rigged && !draw.skinned))return false;
        rigged|=draw.skinned;
    }
    return true;
}
inline bool probeFullbrightSourceInputEmpty(const FullbrightSnapshot& geometry,const GrassFrameView& view)
{
    const auto& id=geometry.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision &&
        geometry.vertices().empty() && geometry.indices().empty() && geometry.draws().empty() &&
        geometry.states().empty() && geometry.textures().empty() && geometry.samplerTextureIndices().empty() &&
        geometry.captureOrder()==FullbrightCaptureOrder::BaseStaticThenRigged &&
        !view.width && !view.height && view.matrices.empty() && view.clear==std::array<float,4>{};
}
inline bool probeFullbrightSourceGeometryValid(const FullbrightSnapshot& geometry,const GrassFrameView& view,
    Id frame,Extent extent,bool mask)
{
    if(!frame || frame==invalidCompletion || !extent.valid() || !geometry.ready() ||
        geometry.identity().frame!=frame || !view.valid(geometry.draws().size()) ||
        view.width!=extent.width || view.height!=extent.height || !probeFullbrightSourceOrder(geometry,mask))return false;
    for(const auto texture:geometry.samplerTextureIndices())if(texture>=geometry.textures().size())return false;
    for(std::size_t index=0;index<geometry.draws().size();++index)
    {
        const auto& draw=geometry.draws()[index];const auto& pose=view.matrices[index];
        if(draw.skinned!=!pose.skin.joints.empty() || !draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
            draw.firstVertex>geometry.vertices().size() || draw.vertexCount>geometry.vertices().size()-draw.firstVertex ||
            draw.firstIndex>geometry.indices().size() || draw.indexCount>geometry.indices().size()-draw.firstIndex ||
            draw.textureIndex>=geometry.textures().size() || draw.samplerIndex>=geometry.samplerTextureIndices().size())return false;
        for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
            if(geometry.indices()[at]<draw.firstVertex || geometry.indices()[at]-draw.firstVertex>=draw.vertexCount)return false;
        if(draw.skinned)for(std::size_t at=draw.firstVertex;at<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++at)
            if(!validSkinWeights(geometry.vertices()[at].weights,pose.skin.joints.size()))return false;
    }
    return true;
}
inline GrassCheck compactFullbrightIndexedVertices(std::vector<FullbrightVertex>& vertices,
    std::vector<std::uint32_t>& indices)
{
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>FullbrightSnapshot::maxVertices || indices.size()>FullbrightSnapshot::maxIndices)
        return GrassCheck::Limit;
    if(indices.size()%3) return GrassCheck::InvalidData;
    for(auto index:indices) if(index>=vertices.size()) return GrassCheck::InvalidData;
    try {
        std::vector<std::uint32_t> remap(vertices.size(),(std::numeric_limits<std::uint32_t>::max)());
        std::vector<FullbrightVertex> compact; std::vector<std::uint32_t> rewritten;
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
}
