// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace firedodo_native
{
struct SimpleTextureCaptureLimits
{
    static constexpr std::size_t maxTextures=GrassSnapshot::maxCaptureTextures;
    static constexpr std::uint64_t maxTextureBytes=1024ull*1024*1024;
};

// PASS_SIMPLE uses a flat integer texture index stored in position.w. Split
// batched triangles into compact indexed draws with one owned texture each.
// No OpenGL framebuffer, shared texture or presentation resource enters here.
struct SimpleTextureBatch
{
    std::uint32_t textureIndex=0;
    std::vector<GrassVertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct SimpleNormalRepairStats
{
    std::size_t repaired=0;
    std::size_t fallback=0;
};

struct SimpleDegenerateUVRepairStats
{
    std::size_t repairedVertices=0,repairedComponents=0;
};

struct SimpleUVRecoveryStats
{
    std::size_t repairedVertices=0,repairedComponents=0;
    std::size_t neighborComponents=0,zeroFallbackComponents=0;
};

// Undefined source UVs do not have an OpenGL/D3D12 visual parity guarantee.
// Recover only those components in the owned, texture-split capture: average
// original finite components at directly incident triangle corners, weighted
// by triangle-edge occurrence. Never propagate a recovered value to another
// vertex, search across disconnected triangles, match geometric positions or
// use another texture group. No UV seam unwrapping is inferred. A component
// with no finite incident donor receives an explicit zero fallback. Preserve finite
// UV bits (including signed zero and coordinates outside [0,1]) and every
// other vertex attribute/index. Validation, allocation and result validation
// finish before caller bytes change; the strict renderer contract is retained.
inline GrassCheck recoverSimpleInvalidUVs(std::vector<GrassVertex>& vertices,
    const std::vector<std::uint32_t>& indices,SimpleUVRecoveryStats& stats,
    GrassCaptureDiagnostic* diagnostic=nullptr)
{
    stats={};
    if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>GrassSnapshot::maxVertices || indices.size()>GrassSnapshot::maxIndices)
        return GrassCheck::Limit;
    const auto invalid=[&](const char* attribute,std::size_t element,
        std::size_t component,float value)
    {
        if(diagnostic) *diagnostic={0,element,component,attribute,value};
        return GrassCheck::InvalidData;
    };
    if(indices.size()%3)
        return invalid("triangle-index-count",0,0,static_cast<float>(indices.size()));
    bool needsRecovery=false;
    for(std::size_t n=0;n<vertices.size();++n)
    {
        for(std::size_t c=0;c<vertices[n].position.size();++c)
            if(!std::isfinite(vertices[n].position[c]))
                return invalid("position",n,c,vertices[n].position[c]);
        for(float value:vertices[n].uv) needsRecovery|=!std::isfinite(value);
    }
    for(std::size_t n=0;n<indices.size();++n)
        if(indices[n]>=vertices.size())
            return invalid("index",n,0,static_cast<float>(indices[n]));
    if(!needsRecovery) return GrassCheck::Ready;

    struct Neighbors
    {
        std::array<double,2> sums{};
        std::array<std::uint32_t,2> counts{};
    };
    std::vector<Neighbors> neighbors(vertices.size());
    std::vector<std::array<float,2>> recovered(vertices.size());
    for(std::size_t n=0;n<vertices.size();++n) recovered[n]=vertices[n].uv;
    for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
        for(unsigned corner=0;corner<3;++corner)
        {
            const auto target=indices[triangle+corner];
            for(std::size_t c=0;c<vertices[target].uv.size();++c)
            {
                if(std::isfinite(vertices[target].uv[c])) continue;
                for(unsigned donorCorner=0;donorCorner<3;++donorCorner)
                {
                    if(donorCorner==corner) continue;
                    const auto donor=indices[triangle+donorCorner];
                    const float value=vertices[donor].uv[c];
                    if(!std::isfinite(value)) continue;
                    neighbors[target].sums[c]+=static_cast<double>(value);
                    ++neighbors[target].counts[c];
                }
            }
        }

    SimpleUVRecoveryStats repaired;
    for(std::size_t n=0;n<vertices.size();++n)
    {
        bool repairedVertex=false;
        for(std::size_t c=0;c<vertices[n].uv.size();++c)
        {
            if(std::isfinite(vertices[n].uv[c])) continue;
            const auto count=neighbors[n].counts[c];
            const float value=count?static_cast<float>(neighbors[n].sums[c]/count):0.f;
            if(!std::isfinite(value)) return invalid("uv-neighbor-mean",n,c,value);
            recovered[n][c]=value;
            ++repaired.repairedComponents; repairedVertex=true;
            if(count) ++repaired.neighborComponents;
            else ++repaired.zeroFallbackComponents;
        }
        if(repairedVertex) ++repaired.repairedVertices;
    }
    for(std::size_t n=0;n<vertices.size();++n)
        for(std::size_t c=0;c<vertices[n].uv.size();++c)
            if(!std::isfinite(vertices[n].uv[c])) vertices[n].uv[c]=recovered[n][c];
    stats=repaired;
    return GrassCheck::Ready;
}

// A collapsed triangle with identical position inputs cannot rasterize pixels.
// Rigged inputs must also have identical packed weights: rest-pose degeneracy
// alone is insufficient. Canonicalize undefined UV components only when EVERY
// incident triangle is collapsed this way. Keep valid UV bits and all geometry
// unchanged; arbitrary collinearity is deliberately not inferred from rounded
// cross products. The renderer's strict finite-UV contract remains unchanged.
inline GrassCheck repairSimpleDegenerateUVs(std::vector<GrassVertex>& vertices,
    const std::vector<std::uint32_t>& indices,bool skinned,
    SimpleDegenerateUVRepairStats& stats,GrassCaptureDiagnostic* diagnostic=nullptr)
{
    stats={};
    if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>GrassSnapshot::maxVertices || indices.size()>GrassSnapshot::maxIndices)
        return GrassCheck::Limit;
    const auto invalid=[&](const char* attribute,std::size_t element,
        std::size_t component,float value)
    {
        if(diagnostic) *diagnostic={0,element,component,attribute,value};
        return GrassCheck::InvalidData;
    };
    if(indices.size()%3)
        return invalid("triangle-index-count",0,0,static_cast<float>(indices.size()));
    bool needsRepair=false;
    for(std::size_t n=0;n<vertices.size();++n)
    {
        const auto& vertex=vertices[n];
        for(std::size_t c=0;c<vertex.position.size();++c)
            if(!std::isfinite(vertex.position[c]))
                return invalid("position",n,c,vertex.position[c]);
        for(float value:vertex.uv) needsRepair|=!std::isfinite(value);
        if(skinned)
            for(std::size_t c=0;c<vertex.weights.size();++c)
                if(!std::isfinite(vertex.weights[c]))
                    return invalid("weights",n,c,vertex.weights[c]);
    }
    for(std::size_t n=0;n<indices.size();++n)
        if(indices[n]>=vertices.size())
            return invalid("index",n,0,static_cast<float>(indices[n]));
    if(!needsRepair) return GrassCheck::Ready;

    // Allocate and validate the complete result before changing caller bytes.
    std::vector<bool> referenced(vertices.size(),false),mayRasterize(vertices.size(),false);
    const auto samePositionInputs=[&](std::uint32_t a,std::uint32_t b)
    {
        if(a==b) return true;
        return std::memcmp(vertices[a].position.data(),vertices[b].position.data(),
                   sizeof(vertices[a].position))==0 &&
            (!skinned || std::memcmp(vertices[a].weights.data(),vertices[b].weights.data(),
                   sizeof(vertices[a].weights))==0);
    };
    for(std::size_t n=0;n<indices.size();n+=3)
    {
        const auto a=indices[n],b=indices[n+1],c=indices[n+2];
        const bool collapsed=samePositionInputs(a,b) || samePositionInputs(a,c) ||
            samePositionInputs(b,c);
        for(const auto index:{a,b,c})
        {
            referenced[index]=true;
            if(!collapsed) mayRasterize[index]=true;
        }
    }
    SimpleDegenerateUVRepairStats repaired;
    for(std::size_t n=0;n<vertices.size();++n)
    {
        bool repairedVertex=false;
        for(std::size_t c=0;c<vertices[n].uv.size();++c)
            if(!std::isfinite(vertices[n].uv[c]))
            {
                if(!referenced[n] || mayRasterize[n])
                    return invalid("uv-not-provably-collapsed",n,c,vertices[n].uv[c]);
                ++repaired.repairedComponents; repairedVertex=true;
            }
        if(repairedVertex) ++repaired.repairedVertices;
    }
    for(auto& vertex:vertices)
        for(auto& value:vertex.uv) if(!std::isfinite(value)) value=0.f;
    stats=repaired;
    return GrassCheck::Ready;
}

// Legacy asset/tangent generation can leave zero or non-finite normals even
// when the indexed positions are valid. Preserve valid normals exactly and
// reconstruct only invalid normals from the winding of their incident faces.
// Double arithmetic keeps cross products of finite float positions in range.
inline GrassCheck repairSimpleNormals(std::vector<GrassVertex>& vertices,
    const std::vector<std::uint32_t>& indices,SimpleNormalRepairStats& stats)
{
    stats={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(indices.size()%3) return GrassCheck::InvalidData;
    for(const auto& vertex:vertices)
        for(const auto value:vertex.position)
            if(!std::isfinite(value)) return GrassCheck::InvalidData;
    for(const auto index:indices)
        if(index>=vertices.size()) return GrassCheck::InvalidData;

    const auto validNormal=[](const std::array<float,3>& normal)
    {
        double lengthSquared=0;
        for(const auto value:normal)
        {
            if(!std::isfinite(value)) return false;
            lengthSquared+=double(value)*double(value);
        }
        return lengthSquared>0;
    };
    std::vector<bool> invalid(vertices.size());
    bool needsRepair=false;
    for(std::size_t vertex=0;vertex<vertices.size();++vertex)
    {
        invalid[vertex]=!validNormal(vertices[vertex].normal);
        needsRepair=needsRepair || invalid[vertex];
    }
    if(!needsRepair) return GrassCheck::Ready;

    using Normal=std::array<double,3>;
    std::vector<Normal> sums(vertices.size()),firstFaces(vertices.size());
    std::vector<bool> hasFace(vertices.size());
    for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
    {
        const auto& a=vertices[indices[triangle]].position;
        const auto& b=vertices[indices[triangle+1]].position;
        const auto& c=vertices[indices[triangle+2]].position;
        const Normal ab{{double(b[0])-a[0],double(b[1])-a[1],double(b[2])-a[2]}};
        const Normal ac{{double(c[0])-a[0],double(c[1])-a[1],double(c[2])-a[2]}};
        const Normal face{{ab[1]*ac[2]-ab[2]*ac[1],
            ab[2]*ac[0]-ab[0]*ac[2],ab[0]*ac[1]-ab[1]*ac[0]}};
        if(face[0]==0 && face[1]==0 && face[2]==0) continue;
        for(unsigned corner=0;corner<3;++corner)
        {
            const auto index=indices[triangle+corner];
            if(!invalid[index]) continue;
            if(!hasFace[index]) { firstFaces[index]=face; hasFace[index]=true; }
            for(unsigned component=0;component<3;++component)
                sums[index][component]+=face[component];
        }
    }
    for(std::size_t vertex=0;vertex<vertices.size();++vertex)
    {
        if(!invalid[vertex]) continue;
        ++stats.repaired;
        if(!hasFace[vertex])
        {
            // Vertices used only by zero-area triangles cannot generate pixels.
            vertices[vertex].normal={{0,0,1}}; ++stats.fallback;
            continue;
        }
        auto normal=sums[vertex];
        if(normal[0]==0 && normal[1]==0 && normal[2]==0) normal=firstFaces[vertex];
        const double length=std::sqrt(normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2]);
        for(unsigned component=0;component<3;++component)
            vertices[vertex].normal[component]=static_cast<float>(normal[component]/length);
    }
    return GrassCheck::Ready;
}

inline GrassCheck splitSimpleTextureBatch(const std::vector<GrassVertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const std::vector<std::uint32_t>& textureIndices,std::size_t paletteSize,
    std::vector<SimpleTextureBatch>& output)
{
    output.clear();
    if(vertices.empty() || indices.empty() || !paletteSize) return GrassCheck::Missing;
    if(vertices.size()>GrassSnapshot::maxVertices || indices.size()>GrassSnapshot::maxIndices ||
       paletteSize>GrassSnapshot::maxTextures) return GrassCheck::Limit;
    if(textureIndices.size()!=vertices.size() || indices.size()%3) return GrassCheck::InvalidData;
    std::vector<SimpleTextureBatch> candidate;
    const auto unmapped=std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> remap(vertices.size(),unmapped);
    for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
    {
        for(unsigned corner=0;corner<3;++corner)
            if(indices[triangle+corner]>=vertices.size()) return GrassCheck::InvalidData;
        const auto texture=textureIndices[indices[triangle]];
        if(texture>=paletteSize || textureIndices[indices[triangle+1]]!=texture ||
           textureIndices[indices[triangle+2]]!=texture) return GrassCheck::InvalidData;
        // Preserve draw order, including equal-depth faces with different textures.
        if(candidate.empty() || candidate.back().textureIndex!=texture)
        {
            if(candidate.size()>=GrassSnapshot::maxDraws) return GrassCheck::Limit;
            if(!candidate.empty()) std::fill(remap.begin(),remap.end(),unmapped);
            candidate.emplace_back(); candidate.back().textureIndex=texture;
        }
        auto& batch=candidate.back();
        for(unsigned corner=0;corner<3;++corner)
        {
            const auto index=indices[triangle+corner];
            if(remap[index]==unmapped)
            {
                remap[index]=static_cast<std::uint32_t>(batch.vertices.size());
                batch.vertices.push_back(vertices[index]);
            }
            batch.indices.push_back(remap[index]);
        }
    }
    output=std::move(candidate); return GrassCheck::Ready;
}

struct SimpleDrawSplitBudget
{
    std::size_t groupCount=0;
    std::size_t splitVertices=0;
    std::size_t splitIndices=0;
};

inline bool computeSimpleDrawSplitBudget(bool indexed,std::size_t vertexCount,
    std::size_t indexCount,SimpleDrawSplitBudget& output) noexcept
{
    output={};
    if(!vertexCount || indexCount<3) return false;
    const std::size_t triangles=indexCount/3;
    if(!triangles) return false;
    output.groupCount=indexed?triangles:std::size_t{1};
    output.splitVertices=indexed?indexCount:(std::min)(vertexCount,indexCount);
    output.splitIndices=indexCount;
    return true;
}

inline bool simpleSourceDrawReserveBytes(bool indexed,std::size_t vertexCount,
    std::size_t indexCount,std::size_t perGroupFixedBytes,std::size_t poseBytes,
    std::size_t& outBytes) noexcept
{
    outBytes=0;
    SimpleDrawSplitBudget split;
    if(!computeSimpleDrawSplitBudget(indexed,vertexCount,indexCount,split)) return false;
    std::size_t total=0;
    const auto add=[&](std::size_t count,std::size_t stride)->bool
    {
        if(!count || !stride) return true;
        if(count>((std::numeric_limits<std::size_t>::max)()-total)/stride) return false;
        total+=count*stride;
        return true;
    };
    std::size_t perGroup=perGroupFixedBytes;
    if(poseBytes>(std::numeric_limits<std::size_t>::max)()-perGroup) return false;
    perGroup+=poseBytes;
    if(!add(vertexCount,sizeof(GrassVertex)+sizeof(std::uint32_t)) ||
        !add(indexCount,sizeof(std::uint32_t)) ||
        !add(vertexCount,sizeof(std::uint32_t)) ||
        !add(split.splitVertices,sizeof(GrassVertex)) ||
        !add(split.splitIndices,sizeof(std::uint32_t)) ||
        !add(split.groupCount,perGroup))
        return false;
    outBytes=total;
    return true;
}
}
