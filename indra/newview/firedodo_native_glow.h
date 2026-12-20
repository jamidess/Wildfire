// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_blend.h"

namespace firedodo_native
{
// Only the alpha channel of the native HDR target carries stock glow energy.
// COLOR0 is the actual TYPE_EMISSIVE stream, not ordinary diffuse vertex color.
struct GlowDrawState
{
    AlphaBlendDrawState raster;
    std::uint8_t colorWriteMask=15;
    bool polygonOffsetFill=false;
    float polygonOffsetFactor=0;
    std::int32_t polygonOffsetUnits=0;
    std::uint32_t polygonOffsetDepthBits=24;
    float polygonOffsetDepthUnit=0;
    bool pbr=false;
    float minimumAlpha=0;
    std::array<float,3> emissiveColor{{1,1,1}};
    std::array<std::array<float,8>,2> textureTransforms{{
        {{1,1,0,0,0,0,0,0}},{{1,1,0,0,0,0,0,0}}}};
    std::array<std::array<std::uint32_t,4>,2> textureSwizzles{{
        {{6403,6404,6405,6406}},{{6403,6404,6405,6406}}}};
    GlowDrawState()
    {
        raster.minimumAlpha=0; raster.blendSource=0; raster.blendDestination=1;
        raster.alphaBlendSource=1; raster.alphaBlendDestination=1;
    }
    bool valid() const
    {
        if(!raster.valid() || colorWriteMask>15 || !(colorWriteMask&8) ||
            !std::isfinite(polygonOffsetFactor) || std::abs(polygonOffsetFactor)>65536.f ||
            !std::isfinite(polygonOffsetDepthUnit) ||
            (polygonOffsetFill && (polygonOffsetDepthBits!=24 || !std::isfinite(polygonOffsetDepthUnit) ||
                polygonOffsetDepthUnit<.5f/16777215.f || polygonOffsetDepthUnit>16.f/16777215.f)) ||
            !std::isfinite(minimumAlpha) ||
            minimumAlpha< -1 || minimumAlpha>1) return false;
        // Alpha-pool glow preserves RGB by blending. Opaque glow instead
        // disables every RGB write, so its actual blend may replace alpha.
        if((colorWriteMask&7) && (!raster.blendEnabled || raster.blendSource!=0 ||
            raster.blendDestination!=1 || raster.alphaBlendSource!=1 ||
            raster.alphaBlendDestination!=1 || raster.blendEquationRgb!=0x8006 ||
            raster.blendEquationAlpha!=0x8006)) return false;
        for(float value:emissiveColor) if(!std::isfinite(value)) return false;
        for(const auto& transform:textureTransforms)
            for(float value:transform) if(!std::isfinite(value)) return false;
        for(const auto& swizzle:textureSwizzles) for(auto selector:swizzle)
            if(selector!=0 && selector!=1 && (selector<6403 || selector>6406)) return false;
        return true;
    }
};
struct GlowDrawSource
{
    GrassDrawSource geometry;
    GlowDrawState state;
    const SkyTextureSnapshot* emissiveTexture=nullptr;
};
struct GlowDraw
{
    std::array<std::uint32_t,2> textureIndices{},samplerIndices{};
};

inline bool sameGlowSampler(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    return a.filter==b.filter && a.u==b.u && a.v==b.v &&
        (!skyTextureUsesMips(a.filter) || a.mips.size()==b.mips.size());
}

// Geometry and base images use the shared strict owned mesh representation.
// Additional emissive images are owned separately, without duplicating a base
// image or inventing pixels for an absent PBR binding.
class GlowSnapshot
{
    GrassSnapshot mGeometry;
    std::vector<GlowDrawState> mStates;
    std::vector<GlowDraw> mDraws;
    std::vector<SkyTextureSnapshot> mEmissiveTextures;
    std::vector<std::uint32_t> mSamplerTextures;
    std::uint64_t mTextureBytes=0;
public:
    static constexpr std::size_t maxDraws=GrassSnapshot::maxDraws;
    static constexpr std::size_t maxVertices=GrassSnapshot::maxVertices;
    static constexpr std::size_t maxIndices=GrassSnapshot::maxIndices;
    static constexpr std::size_t maxTextures=GrassSnapshot::maxCaptureTextures;
    static constexpr std::size_t maxSamplers=512;
    static constexpr std::uint64_t maxTextureBytes=512ull*1024*1024;
    void clear() { mGeometry.clear(); mStates.clear(); mDraws.clear();
        mEmissiveTextures.clear(); mSamplerTextures.clear(); mTextureBytes=0; }
    bool ready() const { return mGeometry.ready() && mStates.size()==mGeometry.draws().size() &&
        mDraws.size()==mStates.size() && !mSamplerTextures.empty(); }
    const GrassIdentity& identity() const { return mGeometry.identity(); }
    const GrassSnapshot& geometry() const { return mGeometry; }
    const std::vector<GlowDrawState>& states() const { return mStates; }
    const std::vector<GlowDraw>& draws() const { return mDraws; }
    std::uint64_t textureBytes() const { return mTextureBytes; }
    std::size_t textureCount() const { return mGeometry.textures().size()+mEmissiveTextures.size(); }
    const SkyTextureSnapshot& texture(std::size_t index) const
    {
        const auto baseCount=mGeometry.textures().size();
        return index<baseCount?mGeometry.textures()[index]:mEmissiveTextures[index-baseCount];
    }
    const std::vector<std::uint32_t>& samplerTextureIndices() const { return mSamplerTextures; }

    GrassCheck capture(const GrassIdentity& identity,const GlowDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        try
        {
            GlowSnapshot candidate;
            std::vector<GrassDrawSource> geometry; geometry.reserve(count);
            for(std::size_t index=0;index<count;++index)
            {
                if(!sources[index].state.valid())
                {
                    if(diagnostic) *diagnostic={index,0,0,"glow-state",sources[index].state.minimumAlpha};
                    return GrassCheck::InvalidData;
                }
                if(sources[index].state.pbr && !sources[index].emissiveTexture) return GrassCheck::Missing;
                geometry.push_back(sources[index].geometry);
            }
            const auto checked=candidate.mGeometry.capture(identity,geometry.data(),count,diagnostic,
                maxTextures,maxTextureBytes);
            if(checked!=GrassCheck::Ready) return checked;
            for(const auto& texture:candidate.mGeometry.textures())
                for(const auto& mip:texture.mips) candidate.mTextureBytes+=mip.bytes.size();
            std::vector<std::uint32_t> textureSamplers;
            const auto addSampler=[&](std::size_t image,std::uint32_t& slot) {
                std::size_t sampler=0;
                for(;sampler<candidate.mSamplerTextures.size();++sampler)
                    if(sameGlowSampler(candidate.texture(candidate.mSamplerTextures[sampler]),candidate.texture(image))) break;
                if(sampler==candidate.mSamplerTextures.size())
                {
                    if(sampler>=maxSamplers) return false;
                    candidate.mSamplerTextures.push_back(static_cast<std::uint32_t>(image));
                }
                slot=static_cast<std::uint32_t>(sampler); return true;
            };
            for(std::size_t image=0;image<candidate.mGeometry.textures().size();++image)
            {
                std::uint32_t sampler=0; if(!addSampler(image,sampler)) return GrassCheck::Limit;
                textureSamplers.push_back(sampler);
            }
            for(std::size_t index=0;index<count;++index)
            {
                const auto& source=sources[index]; GlowDraw draw;
                draw.textureIndices[0]=candidate.mGeometry.draws()[index].textureIndex;
                draw.textureIndices[1]=draw.textureIndices[0];
                if(source.state.pbr)
                {
                    const auto* image=source.emissiveTexture;
                    const auto checkedImage=image->validate();
                    if(checkedImage==SkyTextureCheck::Limit) return GrassCheck::Limit;
                    if(checkedImage!=SkyTextureCheck::Ready || image->role!=SkyTextureRole::Environment)
                        return GrassCheck::InvalidData;
                    std::size_t imageIndex=0;
                    for(;imageIndex<candidate.textureCount();++imageIndex)
                        if(candidate.texture(imageIndex).resource==image->resource &&
                            candidate.texture(imageIndex).revision==image->revision) break;
                    if(imageIndex==candidate.textureCount())
                    {
                        if(imageIndex>=maxTextures) return GrassCheck::Limit;
                        std::uint64_t bytes=0;
                        for(const auto& mip:image->mips) bytes+=mip.bytes.size();
                        if(bytes>maxTextureBytes-candidate.mTextureBytes) return GrassCheck::Limit;
                        candidate.mTextureBytes+=bytes; candidate.mEmissiveTextures.push_back(*image);
                        std::uint32_t sampler=0; if(!addSampler(imageIndex,sampler)) return GrassCheck::Limit;
                        textureSamplers.push_back(sampler);
                    }
                    draw.textureIndices[1]=static_cast<std::uint32_t>(imageIndex);
                }
                for(unsigned role=0;role<2;++role) draw.samplerIndices[role]=textureSamplers[draw.textureIndices[role]];
                candidate.mStates.push_back(source.state); candidate.mDraws.push_back(draw);
            }
            *this=std::move(candidate); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};
}
