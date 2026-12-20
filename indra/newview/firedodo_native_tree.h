// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include "firedodo_native_sky_texture.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class TreeCheck { Ready, Missing, InvalidIdentity, Unsupported, Limit, InvalidData };

struct TreeIdentity
{
    Id frame=0, epoch=0, resource=0, revision=0;
    bool valid() const { return frame && epoch && resource && revision; }
};

struct TreeVertex
{
    std::array<float,3> position{};
    std::array<float,3> normal{};
    std::array<float,2> uv{};
};

// OpenGL exposes column-major matrices while the native HLSL contracts use
// explicit row-major storage.  Keeping the conversion at capture prevents a
// later renderer from silently reinterpreting region or texture transforms.
inline std::array<float,16> treeMatrixFromOpenGL(const std::array<float,16>& source)
{
    std::array<float,16> output{};
    for(unsigned row=0;row<4;++row)
        for(unsigned column=0;column<4;++column)
            output[row*4+column]=source[column*4+row];
    return output;
}

inline std::array<float,16> treeClipFromOpenGL(const std::array<float,16>& source)
{
    auto output=treeMatrixFromOpenGL(source);
    // OpenGL NDC z is [-1,1], D3D is [0,1].  Replace row 2 with
    // 0.5*(row 2 + row 3) while preserving the captured w row.
    for(unsigned column=0;column<4;++column)
        output[8+column]=.5f*(output[8+column]+output[12+column]);
    return output;
}

inline std::array<float,12> treeNormalFromOpenGL(const std::array<float,9>& source)
{
    std::array<float,12> output{};
    for(unsigned row=0;row<3;++row)
        for(unsigned column=0;column<3;++column)
            output[row*4+column]=source[column*3+row];
    return output;
}

struct TreeDrawMatrices
{
    std::array<float,16> modelViewProjection{};
    std::array<float,16> modelView{};
    std::array<float,12> normalTransform{};
    bool valid() const
    {
        for(float value:modelViewProjection) if(!std::isfinite(value)) return false;
        for(float value:modelView) if(!std::isfinite(value)) return false;
        for(float value:normalTransform) if(!std::isfinite(value)) return false;
        return true;
    }
};

struct TreeFrameView
{
    std::uint32_t width=0,height=0;
    std::array<float,4> clear{{0,0,0,0}};
    std::vector<TreeDrawMatrices> matrices;
    bool valid(std::size_t drawCount) const
    {
        if(!width || !height || width>4096 || height>4096 || !drawCount ||
           matrices.size()!=drawCount) return false;
        for(float value:clear) if(!std::isfinite(value)) return false;
        for(const auto& value:matrices) if(!value.valid()) return false;
        return true;
    }
};

struct TreeDrawSource
{
    Id resource=0, revision=0;
    const TreeVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::array<float,16> model{};
    std::array<float,16> previousModel{};
    bool historyValid=false;
};

struct TreeDraw
{
    Id resource=0, revision=0;
    std::uint32_t firstVertex=0, vertexCount=0;
    std::uint32_t firstIndex=0, indexCount=0;
    std::array<float,16> model{};
    std::array<float,16> previousModel{};
    bool historyValid=false;
};

class TreeGeometrySnapshot
{
public:
    static constexpr std::size_t maxDraws=2048;
    static constexpr std::size_t maxVertices=1048576;
    static constexpr std::size_t maxIndices=3145728;

    TreeCheck capture(const TreeIdentity& identity,const TreeDrawSource* sources,
                      std::size_t sourceCount)
    {
        clear();
        if(!identity.valid()) return TreeCheck::InvalidIdentity;
        if(!sources || !sourceCount) return TreeCheck::Missing;
        if(sourceCount>maxDraws) return TreeCheck::Limit;

        std::size_t totalVertices=0,totalIndices=0;
        for(std::size_t draw=0;draw<sourceCount;++draw)
        {
            const auto& source=sources[draw];
            if(!source.resource || !source.revision || !source.vertices || !source.indices ||
               !source.vertexCount || !source.indexCount) return TreeCheck::Missing;
            if(source.indexCount%3) return TreeCheck::InvalidData;
            if(source.vertexCount>maxVertices-totalVertices ||
               source.indexCount>maxIndices-totalIndices) return TreeCheck::Limit;
            for(float value:source.model) if(!std::isfinite(value)) return TreeCheck::InvalidData;
            for(float value:source.previousModel) if(!std::isfinite(value)) return TreeCheck::InvalidData;
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex)
            {
                for(float value:source.vertices[vertex].position)
                    if(!std::isfinite(value)) return TreeCheck::InvalidData;
                for(float value:source.vertices[vertex].normal)
                    if(!std::isfinite(value)) return TreeCheck::InvalidData;
                for(float value:source.vertices[vertex].uv)
                    if(!std::isfinite(value)) return TreeCheck::InvalidData;
            }
            for(std::size_t index=0;index<source.indexCount;++index)
                if(source.indices[index]>=source.vertexCount) return TreeCheck::InvalidData;
            totalVertices+=source.vertexCount;
            totalIndices+=source.indexCount;
        }

        try
        {
            std::vector<TreeVertex> vertices;
            std::vector<std::uint32_t> indices;
            std::vector<TreeDraw> draws;
            vertices.reserve(totalVertices); indices.reserve(totalIndices); draws.reserve(sourceCount);
            for(std::size_t draw=0;draw<sourceCount;++draw)
            {
                const auto& source=sources[draw];
                TreeDraw output;
                output.resource=source.resource; output.revision=source.revision;
                output.firstVertex=static_cast<std::uint32_t>(vertices.size());
                output.vertexCount=static_cast<std::uint32_t>(source.vertexCount);
                output.firstIndex=static_cast<std::uint32_t>(indices.size());
                output.indexCount=static_cast<std::uint32_t>(source.indexCount);
                output.model=source.model; output.previousModel=source.previousModel;
                output.historyValid=source.historyValid;
                vertices.insert(vertices.end(),source.vertices,source.vertices+source.vertexCount);
                for(std::size_t index=0;index<source.indexCount;++index)
                    indices.push_back(output.firstVertex+source.indices[index]);
                draws.push_back(output);
            }
            mIdentity=identity; mVertices=std::move(vertices); mIndices=std::move(indices);
            mDraws=std::move(draws);
        }
        catch(...)
        {
            clear();
            throw;
        }
        return TreeCheck::Ready;
    }

    void clear()
    {
        mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear();
    }
    bool ready() const
    {
        return mIdentity.valid() && !mVertices.empty() && !mIndices.empty() && !mDraws.empty();
    }
    bool readyFor(Id frame,Id epoch) const
    {
        return ready() && mIdentity.frame==frame && mIdentity.epoch==epoch;
    }
    const TreeIdentity& identity() const { return mIdentity; }
    const std::vector<TreeVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<TreeDraw>& draws() const { return mDraws; }

private:
    TreeIdentity mIdentity;
    std::vector<TreeVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<TreeDraw> mDraws;
};

struct TreeMaterialState
{
    std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    float alphaCutoff=.5f;
    bool valid() const
    {
        if(!std::isfinite(alphaCutoff) || alphaCutoff<0.f || alphaCutoff>1.f) return false;
        for(float value:textureMatrix) if(!std::isfinite(value)) return false;
        return true;
    }
};

class TreeSnapshot
{
public:
    TreeCheck capture(const TreeIdentity& identity,const TreeMaterialState& material,
                      const SkyTextureSnapshot& texture,const TreeGeometrySnapshot& geometry)
    {
        clear();
        if(!identity.valid() || !geometry.ready() ||
           identity.frame!=geometry.identity().frame || identity.epoch!=geometry.identity().epoch ||
           identity.resource!=geometry.identity().resource || identity.revision!=geometry.identity().revision)
            return TreeCheck::InvalidIdentity;
        if(!material.valid()) return TreeCheck::InvalidData;
        const auto textureCheck=texture.validate();
        if(textureCheck==SkyTextureCheck::Missing) return TreeCheck::Missing;
        if(textureCheck==SkyTextureCheck::Limit) return TreeCheck::Limit;
        if(textureCheck==SkyTextureCheck::InvalidIdentity) return TreeCheck::InvalidIdentity;
        if(textureCheck!=SkyTextureCheck::Ready || texture.role!=SkyTextureRole::Environment)
            return TreeCheck::Unsupported;
        try
        {
            mIdentity=identity; mMaterial=material; mTexture=texture; mGeometry=geometry;
        }
        catch(...)
        {
            clear();
            throw;
        }
        return TreeCheck::Ready;
    }
    void clear()
    {
        mIdentity={}; mMaterial={}; mTexture={}; mGeometry.clear();
    }
    bool ready() const
    {
        return mIdentity.valid() && mMaterial.valid() && mGeometry.ready() &&
            mTexture.role==SkyTextureRole::Environment &&
            mTexture.validate()==SkyTextureCheck::Ready;
    }
    const TreeIdentity& identity() const { return mIdentity; }
    const TreeMaterialState& material() const { return mMaterial; }
    const SkyTextureSnapshot& texture() const { return mTexture; }
    const std::vector<TreeVertex>& vertices() const { return mGeometry.vertices(); }
    const std::vector<std::uint32_t>& indices() const { return mGeometry.indices(); }
    const std::vector<TreeDraw>& draws() const { return mGeometry.draws(); }
private:
    TreeIdentity mIdentity;
    TreeMaterialState mMaterial;
    SkyTextureSnapshot mTexture;
    TreeGeometrySnapshot mGeometry;
};
}
