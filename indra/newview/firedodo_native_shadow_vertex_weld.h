// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

namespace firedodo_native
{
struct ShadowVertexWeldStats
{
    std::size_t sourceVertices=0;
    std::size_t ownedVertices=0;
    std::size_t mergedVertices=0;
};

using ShadowVertexHasher=std::uint64_t (*)(const GrassVertex&);

// Hash only declared attribute storage. GrassVertex's possible structure
// padding is neither geometry nor a stable part of its identity.
inline std::uint64_t shadowVertexFieldHash(const GrassVertex& vertex)
{
    std::uint64_t hash=14695981039346656037ull;
    const auto append=[&](const auto& values)
    {
        const auto* bytes=reinterpret_cast<const unsigned char*>(values.data());
        const std::size_t count=values.size()*sizeof(values[0]);
        for(std::size_t byte=0;byte<count;++byte)
        {
            hash^=bytes[byte];
            hash*=1099511628211ull;
        }
    };
    append(vertex.position);
    append(vertex.normal);
    append(vertex.uv);
    append(vertex.color);
    append(vertex.weights);
    return hash;
}

inline bool sameShadowVertexFields(const GrassVertex& left,const GrassVertex& right)
{
    const auto equal=[](const auto& a,const auto& b)
    {
        return std::memcmp(a.data(),b.data(),a.size()*sizeof(a[0]))==0;
    };
    return equal(left.position,right.position) && equal(left.normal,right.normal) &&
        equal(left.uv,right.uv) && equal(left.color,right.color) &&
        equal(left.weights,right.weights);
}

// The caller normally supplies referenced-compacted geometry from one draw.
// Every index corner survives in its original order, including triangles
// whose formerly distinct indices now name the same exact vertex. No field
// is canonicalized, quantized, or discarded, including unused attributes.
// Publication is atomic: invalid input or allocation failure changes neither
// vector nor the optional statistics, so a corrected input can be retried.
inline GrassCheck weldShadowVertices(std::vector<GrassVertex>& vertices,
    std::vector<std::uint32_t>& indices,ShadowVertexWeldStats* stats=nullptr,
    ShadowVertexHasher vertexHasher=nullptr) noexcept
{
    if(vertices.empty() || indices.empty() || indices.size()%3)
        return GrassCheck::InvalidData;
    const auto missing=(std::numeric_limits<std::uint32_t>::max)();
    if(vertices.size()>static_cast<std::size_t>(missing)) return GrassCheck::Limit;
    for(const auto index:indices)
        if(index>=vertices.size()) return GrassCheck::InvalidData;
    if(!vertexHasher) vertexHasher=shadowVertexFieldHash;

    try
    {
        std::vector<std::uint32_t> sourceRemap(vertices.size(),missing);
        std::vector<std::uint32_t> uniqueSources;
        std::vector<std::uint32_t> ownedIndices;
        // Chaining is keyed by hash, then checked against all attribute bytes.
        // A supplied test hasher may force arbitrary collisions; it must hash
        // equal field bytes equally and must be stable throughout this call.
        std::unordered_map<std::uint64_t,std::uint32_t> bucketHeads;
        std::vector<std::uint32_t> nextCollision;
        const auto initialCapacity=(std::min)(vertices.size(),std::size_t{4096});
        uniqueSources.reserve(initialCapacity);
        nextCollision.reserve(initialCapacity);
        bucketHeads.reserve(initialCapacity);
        ownedIndices.reserve(indices.size());

        const auto intern=[&](std::uint32_t sourceIndex)
        {
            auto& remapped=sourceRemap[sourceIndex];
            if(remapped!=missing) return remapped;
            const auto& source=vertices[sourceIndex];
            const auto hash=vertexHasher(source);
            const auto bucket=bucketHeads.find(hash);
            auto head=bucket==bucketHeads.end() ? missing : bucket->second;
            for(auto candidate=head;candidate!=missing;candidate=nextCollision[candidate])
                if(sameShadowVertexFields(source,vertices[uniqueSources[candidate]]))
                {
                    remapped=candidate;
                    return remapped;
                }
            remapped=static_cast<std::uint32_t>(uniqueSources.size());
            uniqueSources.push_back(sourceIndex);
            nextCollision.push_back(head);
            if(bucket==bucketHeads.end()) bucketHeads.emplace(hash,remapped);
            else bucket->second=remapped;
            return remapped;
        };

        // Stable first-reference order makes an already welded draw idempotent.
        for(const auto index:indices) ownedIndices.push_back(intern(index));
        // Preserve any unreferenced input rather than silently removing it.
        // The referenced-compacted capture path does not enter this branch.
        for(std::size_t vertex=0;vertex<vertices.size();++vertex)
            if(sourceRemap[vertex]==missing) intern(static_cast<std::uint32_t>(vertex));

        // Copy the final field storage exactly, once, after sizing the vector.
        // This avoids depending on floating-point assignment to retain bits
        // such as signed zero or a NaN payload during vector growth.
        std::vector<GrassVertex> ownedVertices(uniqueSources.size());
        const auto copy=[](auto& destination,const auto& source)
        {
            std::memcpy(destination.data(),source.data(),source.size()*sizeof(source[0]));
        };
        for(std::size_t vertex=0;vertex<uniqueSources.size();++vertex)
        {
            const auto& source=vertices[uniqueSources[vertex]];
            auto& destination=ownedVertices[vertex];
            copy(destination.position,source.position);
            copy(destination.normal,source.normal);
            copy(destination.uv,source.uv);
            copy(destination.color,source.color);
            copy(destination.weights,source.weights);
        }

        const ShadowVertexWeldStats result{vertices.size(),ownedVertices.size(),
            vertices.size()-ownedVertices.size()};
        vertices.swap(ownedVertices);
        indices.swap(ownedIndices);
        if(stats) *stats=result;
        return GrassCheck::Ready;
    }
    catch(...)
    {
        return GrassCheck::Limit;
    }
}
}
