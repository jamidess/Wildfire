// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water_underwater.h"

#include "firedodo_native_water_sampling.h"

#include "firedodo_native_frame.h"
#include "firedodo_native_sky_texture.h"
#include "firedodo_native_water_precision.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class WaterCheck { Ready, Missing, InvalidIdentity, Unsupported, Limit, InvalidData };

enum class WaterSceneCheck { Ready, Missing, InvalidIdentity, Limit, InvalidData };

enum class WaterShadowCheck { Ready, Missing, InvalidIdentity, Limit, InvalidData };

struct WaterShadowCascade
{
    std::uint32_t width=0,height=0;
    std::vector<float> depth;
};

// Exact inputs consumed by sampleDirectionalShadow in the production water
// shader.  The four depth cascades remain separate because each has an
// independent transform and transition range.
class WaterShadowSnapshot
{
public:
    static constexpr std::uint32_t maxDimension=4096;
    static constexpr std::uint64_t maxValues=4ull*maxDimension*maxDimension;
    WaterShadowCheck capture(Id frame,Id revision,
        std::array<WaterShadowCascade,4> cascades,
        std::array<std::array<float,16>,4> matrices,
        const std::array<float,4>& clip,const std::array<float,3>& sunDirection,
        const std::array<float,3>& moonDirection,const std::array<float,2>& resolution,
        float bias,float offset,bool sunUp,bool contactShadows,bool replaceShadows,
        float penumbra,const std::array<float,16>& projection,
        const std::array<float,16>& inverseProjection)
    {
        return captureImpl(true,frame,revision,std::move(cascades),std::move(matrices),clip,
            sunDirection,moonDirection,resolution,bias,offset,sunUp,contactShadows,
            replaceShadows,penumbra,projection,inverseProjection);
    }
    WaterShadowCheck captureParameters(Id frame,Id revision,std::array<Extent,4> extents,
        std::array<std::array<float,16>,4> matrices,
        const std::array<float,4>& clip,const std::array<float,3>& sunDirection,
        const std::array<float,3>& moonDirection,const std::array<float,2>& resolution,
        float bias,float offset,bool sunUp,bool contactShadows,bool replaceShadows,
        float penumbra,const std::array<float,16>& projection,
        const std::array<float,16>& inverseProjection)
    {
        std::array<WaterShadowCascade,4> cascades{};
        for(unsigned index=0;index<4;++index)
        {
            cascades[index].width=extents[index].width;
            cascades[index].height=extents[index].height;
        }
        return captureImpl(false,frame,revision,std::move(cascades),std::move(matrices),clip,
            sunDirection,moonDirection,resolution,bias,offset,sunUp,contactShadows,
            replaceShadows,penumbra,projection,inverseProjection);
    }
private:
    WaterShadowCheck captureImpl(bool hasDepth,Id frame,Id revision,
        std::array<WaterShadowCascade,4> cascades,
        std::array<std::array<float,16>,4> matrices,
        const std::array<float,4>& clip,const std::array<float,3>& sunDirection,
        const std::array<float,3>& moonDirection,const std::array<float,2>& resolution,
        float bias,float offset,bool sunUp,bool contactShadows,bool replaceShadows,
        float penumbra,const std::array<float,16>& projection,
        const std::array<float,16>& inverseProjection)
    {
        clear();
        if(!frame || !revision) return WaterShadowCheck::InvalidIdentity;
        std::uint64_t values=0;
        for(const auto& cascade:cascades)
        {
            const std::uint64_t pixels=std::uint64_t(cascade.width)*cascade.height;
            if(!cascade.width || !cascade.height || cascade.width>maxDimension ||
               cascade.height>maxDimension || (hasDepth?pixels!=cascade.depth.size():!cascade.depth.empty()) ||
               pixels>maxValues-values) return WaterShadowCheck::Limit;
            for(float value:cascade.depth)
                if(!std::isfinite(value) || value<0.f || value>1.f)
                    return WaterShadowCheck::InvalidData;
            values+=pixels;
        }
        const auto finite=[](const auto& valuesToCheck) {
            for(float value:valuesToCheck) if(!std::isfinite(value)) return false;
            return true;
        };
        for(const auto& matrix:matrices) if(!finite(matrix)) return WaterShadowCheck::InvalidData;
        if(!finite(clip) || !finite(sunDirection) || !finite(moonDirection) ||
           !finite(resolution) || !finite(projection) || !finite(inverseProjection) ||
           !std::isfinite(bias) ||
           !std::isfinite(offset) || !std::isfinite(penumbra) ||
           resolution[0]<=0.f || resolution[1]<=0.f || penumbra<0.f)
            return WaterShadowCheck::InvalidData;
        mFrame=frame; mRevision=revision; mCascades=std::move(cascades);
        mMatrices=matrices; mClip=clip; mSunDirection=sunDirection;
        mMoonDirection=moonDirection; mResolution=resolution; mBias=bias;
        mOffset=offset; mPenumbra=penumbra; mProjection=projection;
        mInverseProjection=inverseProjection;
        mSunUp=sunUp; mContactShadows=contactShadows; mReplaceShadows=replaceShadows;
        mHasDepth=hasDepth;
        return WaterShadowCheck::Ready;
    }
public:
    void clear()
    {
        mFrame=mRevision=0; mCascades={}; mMatrices={}; mClip={};
        mSunDirection={}; mMoonDirection={}; mResolution={}; mBias=mOffset=mPenumbra=0.f;
        mProjection={}; mInverseProjection={};
        mSunUp=mContactShadows=mReplaceShadows=mHasDepth=false;
    }
    bool ready() const
    {
        if(!mFrame || !mRevision) return false;
        for(const auto& cascade:mCascades)
            if(!cascade.width || !cascade.height || (mHasDepth?cascade.depth.size()!=
               std::size_t(cascade.width)*cascade.height:!cascade.depth.empty())) return false;
        return true;
    }
    bool hasDepth() const { return ready() && mHasDepth; }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    const std::array<WaterShadowCascade,4>& cascades() const { return mCascades; }
    const std::array<std::array<float,16>,4>& matrices() const { return mMatrices; }
    const std::array<float,4>& clip() const { return mClip; }
    const std::array<float,3>& sunDirection() const { return mSunDirection; }
    const std::array<float,3>& moonDirection() const { return mMoonDirection; }
    const std::array<float,2>& resolution() const { return mResolution; }
    float bias() const { return mBias; }
    float offset() const { return mOffset; }
    float penumbra() const { return mPenumbra; }
    bool sunUp() const { return mSunUp; }
    bool contactShadows() const { return mContactShadows; }
    bool replaceShadows() const { return mReplaceShadows; }
    const std::array<float,16>& projection() const { return mProjection; }
    const std::array<float,16>& inverseProjection() const { return mInverseProjection; }
    std::uint64_t valueCount() const
    {
        std::uint64_t count=0; for(const auto& cascade:mCascades) count+=cascade.depth.size();
        return count;
    }
    std::uint64_t contentHash() const
    {
        std::uint64_t hash=1469598103934665603ull;
        const auto bytes=[&](const void* data,std::size_t count) {
            const auto* value=static_cast<const std::uint8_t*>(data);
            for(std::size_t i=0;i<count;++i) { hash^=value[i]; hash*=1099511628211ull; }
        };
        bytes(&mFrame,sizeof(mFrame)); bytes(&mRevision,sizeof(mRevision));
        for(const auto& cascade:mCascades)
        {
            bytes(&cascade.width,sizeof(cascade.width)); bytes(&cascade.height,sizeof(cascade.height));
            bytes(cascade.depth.data(),cascade.depth.size()*sizeof(float));
        }
        bytes(mMatrices.data(),sizeof(mMatrices)); bytes(mClip.data(),sizeof(mClip));
        bytes(mSunDirection.data(),sizeof(mSunDirection));
        bytes(mMoonDirection.data(),sizeof(mMoonDirection));
        bytes(mResolution.data(),sizeof(mResolution)); bytes(&mBias,sizeof(mBias));
        bytes(&mOffset,sizeof(mOffset)); bytes(&mPenumbra,sizeof(mPenumbra));
        bytes(mProjection.data(),sizeof(mProjection));
        bytes(mInverseProjection.data(),sizeof(mInverseProjection));
        bytes(&mSunUp,sizeof(mSunUp));
        bytes(&mContactShadows,sizeof(mContactShadows));
        bytes(&mReplaceShadows,sizeof(mReplaceShadows));
        // Preserve existing imported-depth hashes. Parameter-only packets have
        // a separate identity even though they retain the same shader fields.
        if(!mHasDepth) bytes(&mHasDepth,sizeof(mHasDepth));
        return hash;
    }
private:
    Id mFrame=0,mRevision=0;
    std::array<WaterShadowCascade,4> mCascades{};
    std::array<std::array<float,16>,4> mMatrices{};
    std::array<float,4> mClip{};
    std::array<float,3> mSunDirection{},mMoonDirection{};
    std::array<float,2> mResolution{};
    float mBias=0.f,mOffset=0.f,mPenumbra=0.f;
    std::array<float,16> mProjection{},mInverseProjection{};
    bool mSunUp=false,mContactShadows=false,mReplaceShadows=false,mHasDepth=false;
};

class WaterSceneInputSnapshot
{
public:
    static constexpr std::size_t maxPixels=16777216;
    WaterSceneCheck capture(Id frame,Id revision,std::uint32_t width,std::uint32_t height,
        std::vector<float> color,std::vector<float> depth,std::vector<float> exclusion,
        WaterSceneSampling sampling={})
    {
        clear();
        if(!frame || !revision) return WaterSceneCheck::InvalidIdentity;
        if(!sampling.valid()) return WaterSceneCheck::InvalidData;
        const std::size_t pixels=std::size_t(width)*height;
        if(!width || !height || pixels>maxPixels) return WaterSceneCheck::Limit;
        if(color.size()!=pixels*4 || depth.size()!=pixels || exclusion.size()!=pixels)
            return WaterSceneCheck::Missing;
        for(float value:color) if(!std::isfinite(value)) return WaterSceneCheck::InvalidData;
        for(float value:depth) if(!std::isfinite(value) || value<0.f || value>1.f)
            return WaterSceneCheck::InvalidData;
        for(float value:exclusion) if(!std::isfinite(value) || value<0.f || value>1.f)
            return WaterSceneCheck::InvalidData;
        mFrame=frame; mRevision=revision; mWidth=width; mHeight=height;
        mColor=std::move(color); mDepth=std::move(depth); mExclusion=std::move(exclusion);
        mSampling=sampling;
        return WaterSceneCheck::Ready;
    }
    void clear()
    {
        mFrame=mRevision=0; mWidth=mHeight=0;
        mColor.clear(); mDepth.clear(); mExclusion.clear();
        mSampling={};
    }
    bool ready() const { return mFrame && mRevision && mWidth && mHeight &&
        mColor.size()==std::size_t(mWidth)*mHeight*4 &&
        mDepth.size()==std::size_t(mWidth)*mHeight && mExclusion.size()==mDepth.size(); }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    std::uint32_t width() const { return mWidth; }
    std::uint32_t height() const { return mHeight; }
    const std::vector<float>& color() const { return mColor; }
    const std::vector<float>& depth() const { return mDepth; }
    const std::vector<float>& exclusion() const { return mExclusion; }
    const WaterSceneSampling& sampling() const { return mSampling; }
private:
    Id mFrame=0,mRevision=0;
    std::uint32_t mWidth=0,mHeight=0;
    std::vector<float> mColor,mDepth,mExclusion;
    WaterSceneSampling mSampling;
};

struct WaterIdentity
{
    Id frame=0,epoch=0,resource=0,revision=0;
    bool valid() const { return frame && epoch && resource && revision; }
};

struct WaterVertex
{
    std::array<float,3> position{};
    std::array<float,3> normal{};
    std::array<float,2> uv{};
};

struct WaterDrawMatrices
{
    std::array<float,16> modelViewProjection{};
    std::array<float,16> modelView{};
    std::array<float,12> normalTransform{};
    // Optional original GL clip matrix, row-major. Never inferred by reversing
    // the already rounded D3D depth-row conversion; isolated reference controls only.
    std::array<float,16> glModelViewProjection{};
    bool glClipCaptured=false;
    bool validReferenceClip() const
    {
        if(!glClipCaptured) return false;
        for(float value:glModelViewProjection) if(!std::isfinite(value)) return false;
        for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
            const auto index=row*4+column;
            const float expected=row==2?.5f*(glModelViewProjection[index]+glModelViewProjection[12+column]):
                glModelViewProjection[index];
            if(!std::isfinite(expected) || modelViewProjection[index]!=expected) return false;
        }
        return true;
    }
    bool valid() const
    {
        for(float value:modelViewProjection) if(!std::isfinite(value)) return false;
        for(float value:modelView) if(!std::isfinite(value)) return false;
        for(float value:normalTransform) if(!std::isfinite(value)) return false;
        if(glClipCaptured && !validReferenceClip()) return false;
        return true;
    }
};

struct WaterFrameView
{
    std::uint32_t width=0,height=0;
    std::array<float,4> clear{{0,0,0,0}};
    std::vector<WaterDrawMatrices> matrices;
    bool valid(std::size_t drawCount) const
    {
        if(!width || !height || width>4096 || height>4096 || !drawCount ||
           matrices.size()!=drawCount) return false;
        for(float value:clear) if(!std::isfinite(value)) return false;
        for(const auto& value:matrices) if(!value.valid()) return false;
        return true;
    }
};

struct WaterParameters
{
    bool underwater=false,transparent=true,normalMips=false,pbrFresnel=false,sunUp=false;
    WaterUnderwaterFogParameters underwaterFog;
    // Only the same-frame color comparison opts into the production optics port.
    bool productionOptics=false,shorelineFade=false,productionLighting=false;
    bool productionProbeSelection=false;
    std::uint32_t productionProbeLevel=0;
    WaterColorPrecision comparisonColorPrecision=WaterColorPrecision::Unspecified;
    float blendFactor=0.f,fogDensity=0.f,waterHeight=0.f,cameraHeight=0.f;
    float phaseTime=0.f,fresnelScale=0.f,fresnelOffset=0.f,blurMultiplier=0.f;
    float refScale=0.f,exposure=1.f,tonemapMix=0.f;
    std::uint32_t tonemapType=0;
    std::array<float,3> eye{},lightDirection{},specular{},normalScale{},lightNorm{},cameraLocal{};
    std::array<float,2> waveDirection1{},waveDirection2{};
    // Row-major view-to-environment rotation used by reflection sampling.
    std::array<float,9> environmentTransform{{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f}};

    bool valid() const
    {
        const float scalars[]={blendFactor,fogDensity,waterHeight,cameraHeight,phaseTime,
            fresnelScale,fresnelOffset,blurMultiplier,refScale,exposure,tonemapMix};
        for(float value:scalars) if(!std::isfinite(value)) return false;
        for(float value:eye) if(!std::isfinite(value)) return false;
        for(float value:lightDirection) if(!std::isfinite(value)) return false;
        for(float value:specular) if(!std::isfinite(value)) return false;
        for(float value:normalScale) if(!std::isfinite(value)) return false;
        for(float value:lightNorm) if(!std::isfinite(value)) return false;
        for(float value:cameraLocal) if(!std::isfinite(value)) return false;
        for(float value:waveDirection1) if(!std::isfinite(value)) return false;
        for(float value:waveDirection2) if(!std::isfinite(value)) return false;
        for(float value:environmentTransform) if(!std::isfinite(value)) return false;
        if(productionLighting) {
            float squared=0; for(float value:lightDirection) squared+=value*value;
            if(!std::isfinite(squared) || squared<=1e-12f) return false; }
        return blendFactor>=0.f && blendFactor<=1.f && fogDensity>=0.f &&
            blurMultiplier>=0.f && exposure>0.f &&
            (!productionOptics || (transparent && (!underwater ||
                (underwaterFog.valid() && !productionLighting && !productionProbeSelection)))) &&
            (!productionLighting || productionOptics) &&
            validWaterColorPrecision(comparisonColorPrecision) &&
            (comparisonColorPrecision==WaterColorPrecision::Unspecified || productionOptics) &&
            (!productionProbeSelection || (productionLighting && productionProbeLevel<=3));
    }
};

struct WaterDrawSource
{
    Id resource=0,revision=0;
    const WaterVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    bool edge=false;
};

struct WaterDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    bool edge=false;
};

class WaterSnapshot
{
public:
    static constexpr std::size_t maxDraws=1024;
    static constexpr std::size_t maxVertices=262144;
    static constexpr std::size_t maxIndices=786432;
    static constexpr std::size_t maxNormalTextures=2;

    WaterCheck capture(const WaterIdentity& identity,const WaterDrawSource* sources,
        std::size_t sourceCount,const SkyTextureSnapshot* normalTextures,
        std::size_t normalTextureCount,const WaterParameters& parameters)
    {
        clear();
        if(!identity.valid()) return WaterCheck::InvalidIdentity;
        if(!sources || !sourceCount || !normalTextures || !normalTextureCount)
            return WaterCheck::Missing;
        if(sourceCount>maxDraws || normalTextureCount>maxNormalTextures)
            return WaterCheck::Limit;
        if(!parameters.valid()) return WaterCheck::InvalidData;
        std::size_t totalVertices=0,totalIndices=0;
        for(std::size_t texture=0;texture<normalTextureCount;++texture)
        {
            const auto check=normalTextures[texture].validate();
            if(check==SkyTextureCheck::Missing) return WaterCheck::Missing;
            if(check==SkyTextureCheck::Limit) return WaterCheck::Limit;
            if(check==SkyTextureCheck::InvalidIdentity) return WaterCheck::InvalidIdentity;
            if(check!=SkyTextureCheck::Ready ||
               normalTextures[texture].role!=SkyTextureRole::Environment)
                return WaterCheck::Unsupported;
        }
        for(std::size_t draw=0;draw<sourceCount;++draw)
        {
            const auto& source=sources[draw];
            if(!source.resource || !source.revision || !source.vertices || !source.indices ||
               !source.vertexCount || !source.indexCount) return WaterCheck::Missing;
            if(source.indexCount%3 || source.vertexCount>maxVertices-totalVertices ||
               source.indexCount>maxIndices-totalIndices) return WaterCheck::Limit;
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex)
            {
                for(float value:source.vertices[vertex].position)
                    if(!std::isfinite(value)) return WaterCheck::InvalidData;
                for(float value:source.vertices[vertex].normal)
                    if(!std::isfinite(value)) return WaterCheck::InvalidData;
                for(float value:source.vertices[vertex].uv)
                    if(!std::isfinite(value)) return WaterCheck::InvalidData;
            }
            for(std::size_t index=0;index<source.indexCount;++index)
                if(source.indices[index]>=source.vertexCount) return WaterCheck::InvalidData;
            totalVertices+=source.vertexCount; totalIndices+=source.indexCount;
        }
        try
        {
            std::vector<WaterVertex> vertices; vertices.reserve(totalVertices);
            std::vector<std::uint32_t> indices; indices.reserve(totalIndices);
            std::vector<WaterDraw> draws; draws.reserve(sourceCount);
            for(std::size_t draw=0;draw<sourceCount;++draw)
            {
                const auto& source=sources[draw];
                WaterDraw output;
                output.resource=source.resource; output.revision=source.revision;
                output.firstVertex=static_cast<std::uint32_t>(vertices.size());
                output.vertexCount=static_cast<std::uint32_t>(source.vertexCount);
                output.firstIndex=static_cast<std::uint32_t>(indices.size());
                output.indexCount=static_cast<std::uint32_t>(source.indexCount);
                output.edge=source.edge;
                vertices.insert(vertices.end(),source.vertices,source.vertices+source.vertexCount);
                for(std::size_t index=0;index<source.indexCount;++index)
                    indices.push_back(output.firstVertex+source.indices[index]);
                draws.push_back(output);
            }
            mIdentity=identity; mParameters=parameters;
            mVertices=std::move(vertices); mIndices=std::move(indices);
            mDraws=std::move(draws);
            mNormalTextures.assign(normalTextures,normalTextures+normalTextureCount);
        }
        catch(...)
        {
            clear(); throw;
        }
        return WaterCheck::Ready;
    }

    void clear()
    {
        mIdentity={}; mParameters={}; mVertices.clear(); mIndices.clear();
        mDraws.clear(); mNormalTextures.clear();
    }
    bool ready() const
    {
        return mIdentity.valid() && mParameters.valid() && !mVertices.empty() &&
            !mIndices.empty() && !mDraws.empty() && !mNormalTextures.empty();
    }
    const WaterIdentity& identity() const { return mIdentity; }
    const WaterParameters& parameters() const { return mParameters; }
    const std::vector<WaterVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<WaterDraw>& draws() const { return mDraws; }
    const std::vector<SkyTextureSnapshot>& normalTextures() const { return mNormalTextures; }
private:
    WaterIdentity mIdentity;
    WaterParameters mParameters;
    std::vector<WaterVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<WaterDraw> mDraws;
    std::vector<SkyTextureSnapshot> mNormalTextures;
};
}
