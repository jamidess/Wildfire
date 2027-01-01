// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_packed_face.cpp
 * @brief See the header.
 */

#include "linden_common.h"

#include "wildfire_packed_face.h"

#include <algorithm>
#include <cstring>
#include <new>

#include "llmath.h"
#include "llvector4a.h"
#include "v2math.h"

#include "meshoptimizer/meshoptimizer.h"

namespace
{
    // The last vertex is read 16 bytes at a time as well.
    constexpr std::size_t kReadsPast = 16u;

    __m128 threeOf(const F32* v) { return _mm_setr_ps(v[0], v[1], v[2], 0.f); }

    // 65535 is the most there is.
    __m128 partOfAll(__m128i sixteenBits) { return _mm_div_ps(_mm_cvtepi32_ps(sixteenBits), _mm_set1_ps(65535.f)); }
}

std::shared_ptr<const wildfire::PackedFace> wildfire::PackedFace::pack(std::vector<Vertex> vertices, std::vector<U32> triangles, const Scale& scale)
{
    if (vertices.empty() || triangles.size() < 3u || triangles.size() % 3u != 0u || vertices.size() > 65536u) return nullptr;
    // A broken mesh may point at vertices it does not have.
    for (U32& at : triangles) if (at >= vertices.size()) at = 0u;
    try
    {
        std::vector<U32> moved(vertices.size());
        std::size_t count = meshopt_generateVertexRemap(moved.data(), triangles.data(), triangles.size(), vertices.data(), vertices.size(), sizeof(Vertex));
        meshopt_remapVertexBuffer(vertices.data(), vertices.data(), vertices.size(), sizeof(Vertex), moved.data());
        meshopt_remapIndexBuffer(triangles.data(), triangles.data(), triangles.size(), moved.data());
        meshopt_optimizeVertexCache(triangles.data(), triangles.data(), triangles.size(), count);
        count = meshopt_optimizeVertexFetch(vertices.data(), triangles.data(), triangles.size(), vertices.data(), count, sizeof(Vertex));
        vertices.resize(count);

        auto face = std::make_shared<PackedFace>();
        face->mScale = scale;
        face->mVertexCount = static_cast<U32>(count);
        face->mIndexCount = static_cast<U32>(triangles.size());

        const std::size_t size = face->vertexSize();
        const void* from = vertices.data();
        std::vector<U8> short_;
        if (size != sizeof(Vertex))
        {
            short_.resize(count * size);
            for (std::size_t i = 0u; i < count; ++i) std::memcpy(&short_[i * size], &vertices[i], size);
            from = short_.data();
        }
        std::vector<U8> pressed(meshopt_encodeVertexBufferBound(count, size) + meshopt_encodeIndexBufferBound(triangles.size(), count));
        face->mVertexBytes = static_cast<U32>(meshopt_encodeVertexBuffer(pressed.data(), pressed.size(), from, count, size));
        face->mIndexBytes = static_cast<U32>(meshopt_encodeIndexBuffer(pressed.data() + face->mVertexBytes, pressed.size() - face->mVertexBytes,
            triangles.data(), triangles.size()));
        if (face->mVertexBytes == 0u || face->mIndexBytes == 0u) return nullptr;
        face->mData.reset(new U8[std::size_t{face->mVertexBytes} + face->mIndexBytes]);
        std::memcpy(face->mData.get(), pressed.data(), std::size_t{face->mVertexBytes} + face->mIndexBytes);
        return face;
    }
    catch (const std::bad_alloc&)
    {
        return nullptr;
    }
}

bool wildfire::PackedFace::open(LLVector4a* positions, LLVector4a* normals, LLVector2* texCoords, LLVector4a* weights, U16* indices) const
{
    const std::size_t size = vertexSize();
    thread_local std::vector<U8> sVertices;
    try
    {
        if (sVertices.size() < mVertexCount * size + kReadsPast) sVertices.resize(mVertexCount * size + kReadsPast);
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    if (meshopt_decodeVertexBuffer(sVertices.data(), mVertexCount, size, mData.get(), mVertexBytes) != 0) return false;
    if (meshopt_decodeIndexBuffer(indices, mIndexCount, sizeof(U16), mData.get() + mVertexBytes, mIndexBytes) != 0) return false;

    const __m128i zero = _mm_setzero_si128();
    const __m128 xyz = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
    const __m128 one = _mm_set1_ps(1.f);
    const __m128 positionRange = threeOf(mScale.positionRange), positionMin = threeOf(mScale.positionMin);
    const __m128 texCoordRange = _mm_setr_ps(mScale.texCoordRange[0], mScale.texCoordRange[1], 0.f, 0.f);
    const __m128 texCoordMin = _mm_setr_ps(mScale.texCoordMin[0], mScale.texCoordMin[1], 0.f, 0.f);
    const __m128 normalSign = _mm_set1_ps(mScale.normalSign);
    const __m128 noNormal = _mm_setr_ps(0.f, 0.f, 1.f, 0.f);
    const U8* at = sVertices.data();
    for (U32 i = 0u; i < mVertexCount; ++i, at += size)
    {
        const __m128i first = _mm_loadu_si128(reinterpret_cast<const __m128i*>(at));
        const __m128i low = _mm_unpacklo_epi16(first, zero);   // x y z of the position, x of the normal
        const __m128i high = _mm_unpackhi_epi16(first, zero);  // y z of the normal, u v
        const __m128 position = _mm_and_ps(partOfAll(low), xyz);
        _mm_store_ps(positions[i].getF32ptr(), _mm_add_ps(_mm_mul_ps(position, positionRange), positionMin));

        const __m128 part = partOfAll(_mm_or_si128(_mm_srli_si128(low, 12), _mm_slli_si128(high, 4)));
        const __m128 normal = _mm_and_ps(_mm_mul_ps(_mm_sub_ps(_mm_add_ps(part, part), one), normalSign), xyz);
        const __m128 squares = _mm_mul_ps(normal, normal);
        const __m128 sum = _mm_add_ss(_mm_add_ss(squares, _mm_shuffle_ps(squares, squares, _MM_SHUFFLE(1, 1, 1, 1))),
            _mm_shuffle_ps(squares, squares, _MM_SHUFFLE(2, 2, 2, 2)));
        const __m128 length = _mm_shuffle_ps(_mm_sqrt_ss(sum), _mm_sqrt_ss(sum), 0);
        const __m128 isOne = _mm_cmpgt_ps(length, _mm_set1_ps(0.0001f));
        _mm_store_ps(normals[i].getF32ptr(), _mm_or_ps(_mm_and_ps(isOne, _mm_div_ps(normal, length)), _mm_andnot_ps(isOne, noNormal)));

        const __m128 uv = _mm_add_ps(_mm_mul_ps(partOfAll(_mm_srli_si128(high, 8)), texCoordRange), texCoordMin);
        _mm_storel_pi(reinterpret_cast<__m64*>(texCoords[i].mV), uv);

        if (mScale.hasWeights)
        {
            S32 joints = 0;
            std::memcpy(&joints, at + offsetof(Vertex, joint), sizeof(joints));
            const __m128i joint = _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(joints), zero), zero);
            const __m128i weight = _mm_unpacklo_epi16(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(at + offsetof(Vertex, weight))), zero);
            const __m128 there = _mm_castsi128_ps(_mm_cmpgt_epi32(weight, zero));
            // Never nothing and never all of it: the whole part of the number is the joint.
            const __m128 share = _mm_min_ps(_mm_max_ps(partOfAll(weight), _mm_set1_ps(0.001f)), _mm_set1_ps(0.999f));
            _mm_store_ps(weights[i].getF32ptr(), _mm_add_ps(_mm_cvtepi32_ps(joint), _mm_and_ps(share, there)));
        }
    }
    return true;
}
