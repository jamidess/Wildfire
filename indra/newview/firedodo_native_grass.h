// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include "firedodo_native_sky_texture.h"
#include "firedodo_native_skinning.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace firedodo_native
{
// Shared textured-mesh resources; the PSO selects the original draw-pool semantics.
enum class TexturedMeshMode { GrassMask, OpaqueSimple, AlphaMask };
inline bool validTexturedMeshMode(TexturedMeshMode mode)
{
    return mode==TexturedMeshMode::GrassMask || mode==TexturedMeshMode::OpaqueSimple ||
        mode==TexturedMeshMode::AlphaMask;
}
enum class GrassCheck { Ready, Missing, InvalidIdentity, Unsupported, Limit, InvalidData };

struct GrassIdentity
{
    Id frame=0,epoch=0,resource=0,revision=0;
    bool valid() const { return frame && epoch && resource && revision; }
};

struct GrassVertex
{
    std::array<float,3> position{};
    std::array<float,3> normal{};
    std::array<float,2> uv{};
    std::array<std::uint8_t,4> color{};
    std::array<float,4> weights{};
};

struct GrassDrawMatrices
{
    std::array<float,16> modelViewProjection{};
    std::array<float,16> modelView{};
    std::array<float,12> normalTransform{};
    // With a palette, modelViewProjection holds the converted projection;
    // HLSL applies modelView after skinning. Empty means a static draw.
    SkinPalette skin;
    bool valid() const
    {
        for(float value:modelViewProjection) if(!std::isfinite(value)) return false;
        for(float value:modelView) if(!std::isfinite(value)) return false;
        for(float value:normalTransform) if(!std::isfinite(value)) return false;
        return skin.valid();
    }
};

struct GrassFrameView
{
    std::uint32_t width=0,height=0;
    std::array<float,4> clear{{0,0,0,0}};
    std::vector<GrassDrawMatrices> matrices;
    bool valid(std::size_t drawCount) const
    {
        if(!width || !height || width>4096 || height>4096 || !drawCount ||
           matrices.size()!=drawCount) return false;
        for(float value:clear) if(!std::isfinite(value)) return false;
        for(const auto& value:matrices) if(!value.valid()) return false;
        return true;
    }
};

struct GrassDrawSource
{
    Id resource=0,revision=0;
    const GrassVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::array<float,16> model{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    float alphaCutoff=.5f;
    const SkyTextureSnapshot* texture=nullptr;
    bool skinned=false;
};

struct GrassDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    std::uint32_t textureIndex=0;
    std::array<float,16> model{};
    std::array<float,16> textureMatrix{};
    float alphaCutoff=.5f;
    bool skinned=false;
};

struct GrassCaptureDiagnostic
{
    std::size_t sourceDraw=0,element=0,component=0;
    const char* attribute="none";
    float value=0;
};

class GrassSnapshot
{
public:
    static constexpr std::size_t maxDraws=2048;
    static constexpr std::size_t maxVertices=1048576;
    static constexpr std::size_t maxIndices=3145728;
    static constexpr std::size_t maxTextures=512;
    // Larger opaque Simple scenes may explicitly admit one image per draw.
    // The shared D3D12 resource set has one shader-visible sampler per image.
    static constexpr std::size_t maxCaptureTextures=maxDraws;

    GrassCheck capture(const GrassIdentity& identity,const GrassDrawSource* sources,
        std::size_t sourceCount,GrassCaptureDiagnostic* diagnostics=nullptr,
        std::size_t textureLimit=maxTextures,
        std::uint64_t textureByteLimit=(std::numeric_limits<std::uint64_t>::max)())
    {
        clear();
        if(diagnostics) *diagnostics={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !sourceCount) return GrassCheck::Missing;
        if(!textureLimit || textureLimit>maxCaptureTextures) return GrassCheck::Limit;
        if(sourceCount>maxDraws) return GrassCheck::Limit;
        std::size_t totalVertices=0,totalIndices=0;
        for(std::size_t draw=0;draw<sourceCount;++draw)
        {
            const auto& source=sources[draw];
            const auto invalid=[&](const char* attribute,std::size_t element,
                std::size_t component,float value)
            {
                if(diagnostics) *diagnostics={draw,element,component,attribute,value};
                return GrassCheck::InvalidData;
            };
            const auto finite=[&](const auto& values,const char* attribute,std::size_t element)
            {
                for(std::size_t component=0;component<values.size();++component)
                    if(!std::isfinite(values[component]))
                    {
                        invalid(attribute,element,component,values[component]);
                        return false;
                    }
                return true;
            };
            if(!source.resource || !source.revision || !source.vertices || !source.indices ||
               !source.vertexCount || !source.indexCount || !source.texture)
                return GrassCheck::Missing;
            if(source.indexCount%3)
                return invalid("triangle-index-count",0,0,static_cast<float>(source.indexCount));
            if(!std::isfinite(source.alphaCutoff) || source.alphaCutoff<0.f || source.alphaCutoff>1.f)
                return invalid("alpha-cutoff",0,0,source.alphaCutoff);
            const auto textureCheck=source.texture->validate();
            if(textureCheck==SkyTextureCheck::Missing) return GrassCheck::Missing;
            if(textureCheck==SkyTextureCheck::Limit) return GrassCheck::Limit;
            if(textureCheck==SkyTextureCheck::InvalidIdentity)
                return GrassCheck::InvalidIdentity;
            if(textureCheck!=SkyTextureCheck::Ready ||
               source.texture->role!=SkyTextureRole::Environment)
                return GrassCheck::Unsupported;
            if(source.vertexCount>maxVertices-totalVertices ||
               source.indexCount>maxIndices-totalIndices) return GrassCheck::Limit;
            if(!finite(source.model,"model",0) || !finite(source.textureMatrix,"texture-matrix",0))
                return GrassCheck::InvalidData;
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex)
            {
                const auto& input=source.vertices[vertex];
                if(!finite(input.position,"position",vertex) || !finite(input.normal,"normal",vertex) ||
                   !finite(input.uv,"uv",vertex) || !finite(input.weights,"weights",vertex))
                    return GrassCheck::InvalidData;
                if(source.skinned && !validSkinWeights(source.vertices[vertex].weights,SkinPalette::maxJoints))
                {
                    float sum=0;
                    for(float packed:input.weights) sum+=packed-std::floor(packed);
                    return invalid("skin-weights",vertex,4,sum);
                }
            }
            for(std::size_t index=0;index<source.indexCount;++index)
                if(source.indices[index]>=source.vertexCount)
                    return invalid("index",index,0,static_cast<float>(source.indices[index]));
            totalVertices+=source.vertexCount; totalIndices+=source.indexCount;
        }
        try
        {
            std::vector<GrassVertex> vertices;
            std::vector<std::uint32_t> indices;
            std::vector<GrassDraw> draws;
            std::vector<SkyTextureSnapshot> textures;
            std::uint64_t textureBytes=0;
            vertices.reserve(totalVertices); indices.reserve(totalIndices);
            draws.reserve(sourceCount);
            for(std::size_t draw=0;draw<sourceCount;++draw)
            {
                const auto& source=sources[draw];
                std::size_t textureIndex=0;
                for(;textureIndex<textures.size();++textureIndex)
                    if(textures[textureIndex].resource==source.texture->resource &&
                       textures[textureIndex].revision==source.texture->revision) break;
                if(textureIndex==textures.size())
                {
                    if(textures.size()>=textureLimit)
                    {
                        if(diagnostics) *diagnostics={draw,0,0,"unique-texture-limit",
                            static_cast<float>(textures.size())};
                        return GrassCheck::Limit;
                    }
                    for(const auto& mip:source.texture->mips)
                    {
                        if(mip.bytes.size()>textureByteLimit-textureBytes)
                        {
                            if(diagnostics) *diagnostics={draw,0,0,"texture-byte-limit",
                                static_cast<float>(mip.bytes.size())};
                            return GrassCheck::Limit;
                        }
                        textureBytes+=mip.bytes.size();
                    }
                    textures.push_back(*source.texture);
                }
                GrassDraw output;
                output.resource=source.resource; output.revision=source.revision;
                output.firstVertex=static_cast<std::uint32_t>(vertices.size());
                output.vertexCount=static_cast<std::uint32_t>(source.vertexCount);
                output.firstIndex=static_cast<std::uint32_t>(indices.size());
                output.indexCount=static_cast<std::uint32_t>(source.indexCount);
                output.textureIndex=static_cast<std::uint32_t>(textureIndex);
                output.model=source.model; output.textureMatrix=source.textureMatrix;
                output.alphaCutoff=source.alphaCutoff;
                output.skinned=source.skinned;
                vertices.insert(vertices.end(),source.vertices,source.vertices+source.vertexCount);
                for(std::size_t index=0;index<source.indexCount;++index)
                    indices.push_back(output.firstVertex+source.indices[index]);
                draws.push_back(output);
            }
            mIdentity=identity; mVertices=std::move(vertices); mIndices=std::move(indices);
            mDraws=std::move(draws); mTextures=std::move(textures);
        }
        catch(...)
        {
            clear(); throw;
        }
        return GrassCheck::Ready;
    }

    void clear()
    {
        mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear(); mTextures.clear();
    }
    bool ready() const
    {
        return mIdentity.valid() && !mVertices.empty() && !mIndices.empty() &&
            !mDraws.empty() && !mTextures.empty();
    }
    const GrassIdentity& identity() const { return mIdentity; }
    const std::vector<GrassVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<GrassDraw>& draws() const { return mDraws; }
    const std::vector<SkyTextureSnapshot>& textures() const { return mTextures; }
private:
    GrassIdentity mIdentity;
    std::vector<GrassVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<GrassDraw> mDraws;
    std::vector<SkyTextureSnapshot> mTextures;
};
}
