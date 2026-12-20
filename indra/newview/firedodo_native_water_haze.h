// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_water_sampling.h"
#include <algorithm>
#include <utility>

namespace firedodo_native
{
inline bool waterHazeMatrixValid(const std::array<float,16>& values)
{
    double matrix[4][4]{};
    for(unsigned row=0;row<4;++row) {
        double scale=0;
        for(unsigned column=0;column<4;++column) {
            const float value=values[row*4+column]; if(!std::isfinite(value)) return false;
            scale=(std::max)(scale,std::abs(double(value))); matrix[row][column]=value;
        }
        if(scale==0) return false;
        for(double& value:matrix[row]) value/=scale;
    }
    for(unsigned column=0;column<4;++column) {
        unsigned pivot=column;
        for(unsigned row=column+1;row<4;++row)
            if(std::abs(matrix[row][column])>std::abs(matrix[pivot][column])) pivot=row;
        if(std::abs(matrix[pivot][column])<1e-12) return false;
        for(unsigned at=column;at<4;++at) std::swap(matrix[column][at],matrix[pivot][at]);
        for(unsigned row=column+1;row<4;++row) {
            const double factor=matrix[row][column]/matrix[column][column];
            for(unsigned at=column+1;at<4;++at) matrix[row][at]-=factor*matrix[column][at];
        }
    }
    return true;
}

// Exact effective waterHazeF/waterFogF uniforms. Both matrices below use
// row-major storage with COLUMN-vector multiplication. inverseProjection is
// the GL inverse (NDC z -1..1), not an inverse of a D3D depth-remapped matrix.
struct WaterHazeParameters
{
    bool enabled=true;
    int aboveWater=1;
    std::array<float,16> inverseProjection{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    std::array<float,4> waterPlane{},fogColor{};
    float density=0,ks=1;
    WaterSceneSampler depthSampler{},exclusionSampler{};
    bool valid() const
    {
        if(aboveWater!=1 && aboveWater!=-1) return false;
        for(float value:inverseProjection) if(!std::isfinite(value)) return false;
        for(float value:waterPlane) if(!std::isfinite(value)) return false;
        for(float value:fogColor) if(!std::isfinite(value)) return false;
        for(unsigned i=0;i<3;++i) if(fogColor[i]<0 || fogColor[i]>65504.f) return false;
        float planeLength=0; for(unsigned i=0;i<3;++i) planeLength+=waterPlane[i]*waterPlane[i];
        return std::isfinite(density) && density>=0 && density<=100000.f &&
            std::isfinite(ks) && ks>=0 && ks<=100000.f && depthSampler.valid() && exclusionSampler.valid() &&
            (!enabled || (waterHazeMatrixValid(inverseProjection) &&
                std::isfinite(planeLength) && std::abs(planeLength-1.f)<=.001f));
    }
};
struct WaterHazeVertex { std::array<float,3> position{}; };
struct WaterHazeDrawState
{
    // Above water: actual GL MVP converted to D3D NDC. Below water the
    // linked vertex shader consumes the raw fullscreen GL clip position.
    std::array<float,16> mvp{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    bool cullEnabled=false,depthClamp=false;
    std::uint32_t cullFace=0x0405,frontFace=0x0901;
    bool valid(bool above) const
    {
        for(float value:mvp) if(!std::isfinite(value)) return false;
        return (!above || waterHazeMatrixValid(mvp)) &&
            (cullFace==0x0404 || cullFace==0x0405 || cullFace==0x0408) &&
            (frontFace==0x0900 || frontFace==0x0901);
    }
};
struct WaterHazeDrawSource
{
    Id resource=0,revision=0;
    const WaterHazeVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    WaterHazeDrawState state;
};
struct WaterHazeDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    WaterHazeDrawState state;
};

// Own the actual raw haze face tape once. It is separate from the exclusion
// tape and the optical water vertex shader. Disabled/empty invocations are
// explicit valid packets and never manufacture water patches.
class WaterHazeSnapshot
{
    GrassIdentity mIdentity;
    Extent mExtent;
    WaterHazeParameters mParameters;
    std::vector<WaterHazeVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<WaterHazeDraw> mDraws;
    GrassCaptureDiagnostic mDiagnostic;
    bool mReady=false;
public:
    static constexpr std::size_t maxDraws=32768,maxVertices=4194304,maxIndices=12582912;
    GrassCheck capture(GrassIdentity identity,Extent extent,const WaterHazeParameters& parameters,
        const WaterHazeDrawSource* sources,std::size_t count)
    {
        *this={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!extent.valid() || extent.width>4096 || extent.height>4096 || !parameters.valid() ||
            (!parameters.enabled && count)) return GrassCheck::InvalidData;
        if(count && !sources) return GrassCheck::Missing;
        if(count>maxDraws) { mDiagnostic={0,count,0,"water-haze-draw-limit",float(maxDraws)}; return GrassCheck::Limit; }
        WaterHazeSnapshot candidate; candidate.mIdentity=identity; candidate.mExtent=extent;
        candidate.mParameters=parameters;
        try {
            candidate.mDraws.reserve(count);
            for(std::size_t draw=0;draw<count;++draw) {
                const auto& input=sources[draw];
                if(!input.resource || !input.revision) return GrassCheck::InvalidIdentity;
                if(!input.vertices || !input.indices) return GrassCheck::Missing;
                if(!input.vertexCount || !input.indexCount || input.indexCount%3 ||
                    !input.state.valid(parameters.aboveWater>0)) return GrassCheck::InvalidData;
                if(input.vertexCount>maxVertices-candidate.mVertices.size()) {
                    mDiagnostic={draw,input.vertexCount,0,"water-haze-vertex-limit",float(maxVertices)}; return GrassCheck::Limit;
                }
                if(input.indexCount>maxIndices-candidate.mIndices.size()) {
                    mDiagnostic={draw,input.indexCount,0,"water-haze-index-limit",float(maxIndices)}; return GrassCheck::Limit;
                }
                for(std::size_t vertex=0;vertex<input.vertexCount;++vertex)
                    for(unsigned component=0;component<3;++component)
                        if(!std::isfinite(input.vertices[vertex].position[component])) {
                            mDiagnostic={draw,vertex,component,"water-haze-position",input.vertices[vertex].position[component]};
                            return GrassCheck::InvalidData;
                        }
                for(std::size_t index=0;index<input.indexCount;++index)
                    if(input.indices[index]>=input.vertexCount) {
                        mDiagnostic={draw,index,0,"water-haze-index",float(input.indices[index])}; return GrassCheck::InvalidData;
                    }
                WaterHazeDraw owned; owned.resource=input.resource; owned.revision=input.revision;
                owned.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
                owned.vertexCount=static_cast<std::uint32_t>(input.vertexCount);
                owned.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
                owned.indexCount=static_cast<std::uint32_t>(input.indexCount); owned.state=input.state;
                candidate.mVertices.insert(candidate.mVertices.end(),input.vertices,input.vertices+input.vertexCount);
                candidate.mIndices.insert(candidate.mIndices.end(),input.indices,input.indices+input.indexCount);
                candidate.mDraws.push_back(std::move(owned));
            }
        } catch(...) { return GrassCheck::Limit; }
        candidate.mReady=true; *this=std::move(candidate); return GrassCheck::Ready;
    }
    bool ready() const { return mReady; }
    const GrassIdentity& identity() const { return mIdentity; }
    Extent extent() const { return mExtent; }
    const WaterHazeParameters& parameters() const { return mParameters; }
    const std::vector<WaterHazeVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<WaterHazeDraw>& draws() const { return mDraws; }
    const GrassCaptureDiagnostic& diagnostic() const { return mDiagnostic; }
};
}
