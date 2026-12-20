// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rigged_async_pack.cpp
 * @brief Standalone asynchronous background GpuRiggedBindVertex64 + index packing engine for Step-2bAv.
 */

#include "firedodo_d3d12_rigged_async_pack_internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <immintrin.h>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace firedodo_rigged_async_pack
{
    namespace
    {
        constexpr std::size_t kSlabAlignment = 16u;
        constexpr std::size_t kMaxPooledSlabs = 256u;
        constexpr std::size_t kMaxPooledSlabBytes = 64ull * 1024ull * 1024ull;
        constexpr std::size_t kMaxSinglePooledSlabBytes = 32ull * 1024ull * 1024ull;
        constexpr std::uint32_t kBindPackVerticesPerJob = 4096u;
        constexpr std::uint32_t kBindPackMaxJobs = 4u;
        constexpr std::uint32_t kMaxIdleBatchFrames = 90u;

        inline std::size_t alignUp16(std::size_t value) noexcept
        {
            return (value + (kSlabAlignment - 1u)) & ~(kSlabAlignment - 1u);
        }

        inline void unpackRiggedBindWeightParts(
            const float* packedWeights,
            std::int32_t maxJointIndex,
            std::array<std::int32_t, 4>& jointIndices,
            std::array<float, 4>& weights) noexcept
        {
            const __m128 zero = _mm_setzero_ps();
            const __m128 one = _mm_set1_ps(1.0f);
            const __m128 packed = _mm_loadu_ps(packedWeights);
            const __m128 magnitude = _mm_andnot_ps(_mm_set1_ps(-0.0f), packed);
            const __m128 finite = _mm_and_ps(
                packed,
                _mm_cmple_ps(magnitude, _mm_set1_ps((std::numeric_limits<float>::max)())));
            // Floats at or above 2^23 have no fractional bits. Clipping there leaves
            // their fractional weights at zero and keeps the integer conversion in range.
            const __m128 inRange = _mm_min_ps(
                _mm_max_ps(finite, _mm_set1_ps(-8388608.0f)),
                _mm_set1_ps(8388608.0f));
            const __m128 truncated = _mm_cvtepi32_ps(_mm_cvttps_epi32(inRange));
            const __m128 whole = _mm_sub_ps(truncated, _mm_and_ps(_mm_cmplt_ps(inRange, truncated), one));
            const __m128 joints = _mm_min_ps(
                _mm_max_ps(whole, zero),
                _mm_set1_ps(static_cast<float>(maxJointIndex)));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(jointIndices.data()), _mm_cvttps_epi32(joints));
            _mm_storeu_ps(weights.data(), _mm_min_ps(_mm_max_ps(_mm_sub_ps(inRange, whole), zero), one));
        }

        struct alignas(64) BindPackChunk
        {
            alignas(16) std::array<__m128, 256u> minP{};
            alignas(16) std::array<__m128, 256u> maxP{};
            std::array<std::uint8_t, 256u> used{};
            std::uint8_t maxAlpha = 255u;
            std::uint8_t pad[63u]{};
        };

        struct PackBindContext
        {
            const RawRiggedSourceView* view = nullptr;
            RiggedBindVertex64* dstBindVerts = nullptr;
            BindPackChunk* chunks = nullptr;
            std::uint32_t vCount = 0u;
            std::uint32_t jobCount = 1u;
            std::int32_t maxClampedJointIdx = 0;
            std::uint32_t jointAccumCount = 1u;
            bool hasGltfBaseColorTransform = false;
            float gltfBaseScaleU = 1.0f;
            float gltfBaseScaleV = 1.0f;
            float gltfBaseOffsetU = 0.0f;
            float gltfBaseOffsetV = 0.0f;
            float gltfBaseCosR = 1.0f;
            float gltfBaseSinR = 0.0f;
            std::uint32_t callerMxcsr = 0u;
            bool restoreMxcsr = false;
        };

        inline void packBindRangeImpl(
            const PackBindContext& ctx,
            std::uint32_t firstVertex,
            std::uint32_t endVertex,
            BindPackChunk& chunk) noexcept
        {
            const RawRiggedSourceView& view = *ctx.view;
            const float* const pos4 = view.pos4;
            const float* const norm4 = view.norm4;
            const float* const uv2 = view.uv2;
            const std::uint8_t* const col4 = view.color4;
            const float* const weight4 = view.weight4;
            RiggedBindVertex64* const dstBindVerts = ctx.dstBindVerts;
            const bool vertexColorAlphaIsTransparency = view.identity.vertexAlphaFlag;
            const bool useLiveNormals = !view.identity.forceCleanUnlitNormals && (norm4 != nullptr);

            const __m128 initMin = _mm_set1_ps(1e30f);
            const __m128 initMax = _mm_set1_ps(-1e30f);
            for (std::uint32_t ji = 0u; ji < ctx.jointAccumCount; ++ji)
            {
                chunk.used[ji] = 0u;
                chunk.minP[ji] = initMin;
                chunk.maxP[ji] = initMax;
            }

            std::uint8_t sliceMaxA = col4 ? 0u : 255u;
            bool hasPreviousPackedWeights = false;
            __m128i previousPackedWeightsBits = _mm_setzero_si128();
            std::array<std::uint32_t, 4u> jointIndices{};
            std::array<float, 4u> jointWeights{};
            __m128 curWeightsVec = _mm_setzero_ps();
            __m128 packedJointLaneVec = _mm_setzero_ps();
            std::uint8_t activeJointCount = 0u;

            const __m128 absFloatMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
            const __m128 posInfFloat = _mm_castsi128_ps(_mm_set1_epi32(0x7F800000));
            const __m128 xyzMask = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
            const __m128 uvMask = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, 0, 0));
            const __m128 quarterVec = _mm_set1_ps(0.25f);
            const __m128 defaultNormVec = _mm_setr_ps(0.0f, 0.0f, 1.0f, 0.0f);
            const __m128 whiteColLaneVec =
                _mm_castsi128_ps(_mm_slli_si128(_mm_cvtsi32_si128(-1), 12));

            for (std::uint32_t vi = firstVertex; vi < endVertex; ++vi)
            {
                if (vi + 8u < endVertex)
                {
                    const std::size_t pfOff = static_cast<std::size_t>(vi + 8u) * 4u;
                    _mm_prefetch(reinterpret_cast<const char*>(pos4 + pfOff), _MM_HINT_T0);
                    _mm_prefetch(reinterpret_cast<const char*>(weight4 + pfOff), _MM_HINT_T0);
                    if (useLiveNormals)
                    {
                        _mm_prefetch(reinterpret_cast<const char*>(norm4 + pfOff), _MM_HINT_T0);
                    }
                }

                const std::size_t v4Off = static_cast<std::size_t>(vi) * 4u;
                RiggedBindVertex64& bv = dstBindVerts[vi];

                const __m128 rawP = _mm_loadu_ps(pos4 + v4Off);
                const __m128 cleanP3 = _mm_and_ps(
                    _mm_and_ps(rawP, _mm_cmplt_ps(_mm_and_ps(rawP, absFloatMask), posInfFloat)),
                    xyzMask);

                __m128 colLaneVec = whiteColLaneVec;
                if (col4)
                {
                    const std::uint8_t* const c4 = col4 + v4Off;
                    const std::uint8_t c3 = vertexColorAlphaIsTransparency ? c4[3] : 255u;
                    const std::uint32_t packedCol =
                        static_cast<std::uint32_t>(c4[0]) |
                        (static_cast<std::uint32_t>(c4[1]) << 8u) |
                        (static_cast<std::uint32_t>(c4[2]) << 16u) |
                        (static_cast<std::uint32_t>(c3) << 24u);
                    sliceMaxA = (std::max)(sliceMaxA, c3);
                    colLaneVec = _mm_castsi128_ps(
                        _mm_slli_si128(_mm_cvtsi32_si128(static_cast<int>(packedCol)), 12));
                }
                _mm_storeu_ps(bv.pos, _mm_or_ps(cleanP3, colLaneVec));

                __m128 cleanN3 = defaultNormVec;
                if (useLiveNormals)
                {
                    const __m128 rawN = _mm_loadu_ps(norm4 + v4Off);
                    const __m128 nFiniteMask = _mm_cmplt_ps(_mm_and_ps(rawN, absFloatMask), posInfFloat);
                    cleanN3 = _mm_and_ps(
                        _mm_or_ps(_mm_and_ps(rawN, nFiniteMask), _mm_andnot_ps(nFiniteMask, defaultNormVec)),
                        xyzMask);
                }

                const float* const w4 = weight4 + v4Off;
                const __m128i curWBits = _mm_loadu_si128(reinterpret_cast<const __m128i*>(w4));
                if (!hasPreviousPackedWeights ||
                    _mm_movemask_epi8(_mm_cmpeq_epi32(curWBits, previousPackedWeightsBits)) != 0xFFFF)
                {
                    hasPreviousPackedWeights = true;
                    previousPackedWeightsBits = curWBits;
                    jointIndices.fill(0u);
                    jointWeights.fill(0.0f);
                    activeJointCount = 0u;
                    float weightSum = 0.0f;
                    std::array<std::int32_t, 4u> decodedIndices{};
                    std::array<float, 4u> decodedWeights{};
                    unpackRiggedBindWeightParts(w4, ctx.maxClampedJointIdx, decodedIndices, decodedWeights);
                    for (std::uint32_t k = 0u; k < 4u; ++k)
                    {
                        const float weight = decodedWeights[k];
                        if (weight > 1e-4f)
                        {
                            jointIndices[activeJointCount] = static_cast<std::uint32_t>(decodedIndices[k]);
                            jointWeights[activeJointCount] = weight;
                            weightSum += weight;
                            ++activeJointCount;
                        }
                    }
                    if (activeJointCount == 0u || weightSum <= 1e-5f)
                    {
                        jointIndices[0] = static_cast<std::uint32_t>(decodedIndices[0]);
                        jointWeights[0] = 1.0f;
                        activeJointCount = 1u;
                    }
                    else
                    {
                        const float invSum = 1.0f / weightSum;
                        for (std::uint8_t ai = 0u; ai < activeJointCount; ++ai)
                        {
                            jointWeights[ai] *= invSum;
                        }
                    }
                    const std::uint32_t packedJointIndices =
                        jointIndices[0] |
                        (jointIndices[1] << 8u) |
                        (jointIndices[2] << 16u) |
                        (jointIndices[3] << 24u);
                    packedJointLaneVec = _mm_castsi128_ps(
                        _mm_slli_si128(_mm_cvtsi32_si128(static_cast<int>(packedJointIndices)), 12));
                    curWeightsVec = _mm_loadu_ps(jointWeights.data());
                }
                _mm_storeu_ps(bv.norm, _mm_or_ps(cleanN3, packedJointLaneVec));
                _mm_storeu_ps(bv.weights, curWeightsVec);

                for (std::uint8_t ai = 0u; ai < activeJointCount; ++ai)
                {
                    const std::uint32_t jIdx = jointIndices[ai];
                    chunk.used[jIdx] = 1u;
                    // MINPS/MAXPS select the second operand on equal lanes, matching LLVector4a::setMin/setMax.
                    chunk.minP[jIdx] = _mm_min_ps(cleanP3, chunk.minP[jIdx]);
                    chunk.maxP[jIdx] = _mm_max_ps(cleanP3, chunk.maxP[jIdx]);
                }

                if (uv2)
                {
                    const __m128 rawUv = _mm_castsi128_ps(
                        _mm_loadl_epi64(reinterpret_cast<const __m128i*>(uv2 + static_cast<std::size_t>(vi) * 2u)));
                    const __m128 cleanUv = _mm_and_ps(
                        _mm_and_ps(rawUv, _mm_cmplt_ps(_mm_and_ps(rawUv, absFloatMask), posInfFloat)),
                        uvMask);
                    if (!ctx.hasGltfBaseColorTransform)
                    {
                        _mm_storeu_ps(bv.uv, cleanUv);
                    }
                    else
                    {
                        alignas(16) float uvArr[4]{};
                        _mm_store_ps(uvArr, cleanUv);
                        const float su = uvArr[0] * ctx.gltfBaseScaleU;
                        const float svCoord = (1.0f - uvArr[1]) * ctx.gltfBaseScaleV;
                        const float ru = su * ctx.gltfBaseCosR + svCoord * ctx.gltfBaseSinR + ctx.gltfBaseOffsetU;
                        const float rv = -su * ctx.gltfBaseSinR + svCoord * ctx.gltfBaseCosR + ctx.gltfBaseOffsetV;
                        bv.uv[0] = ru;
                        bv.uv[1] = 1.0f - rv;
                        bv.pad[0] = 0u;
                        bv.pad[1] = 0u;
                    }
                }
                else
                {
                    _mm_storeu_ps(bv.uv, _mm_and_ps(_mm_mul_ps(cleanP3, quarterVec), uvMask));
                }
            }
            chunk.maxAlpha = sliceMaxA;
        }

        void packBindJobThunk(void* bodyCtx, std::size_t jobIdx) noexcept
        {
            const auto* const ctx = static_cast<const PackBindContext*>(bodyCtx);
            const std::uint32_t first = static_cast<std::uint32_t>(
                (static_cast<std::uint64_t>(ctx->vCount) * static_cast<std::uint64_t>(jobIdx)) / ctx->jobCount);
            const std::uint32_t end = static_cast<std::uint32_t>(
                (static_cast<std::uint64_t>(ctx->vCount) * static_cast<std::uint64_t>(jobIdx + 1u)) / ctx->jobCount);
            const std::uint32_t workerMxcsr = _mm_getcsr();
            const bool differentFpMode = ctx->restoreMxcsr && (((workerMxcsr ^ ctx->callerMxcsr) & ~0x3fu) != 0u);
            if (differentFpMode)
            {
                _mm_setcsr(ctx->callerMxcsr);
            }
            packBindRangeImpl(*ctx, first, end, ctx->chunks[jobIdx]);
            if (differentFpMode)
            {
                _mm_setcsr(workerMxcsr);
            }
        }

        inline bool isVertexHiddenInRanges(
            const HiddenVertRange* ranges,
            std::size_t rangeCount,
            std::uint32_t rawVertexIndex) noexcept
        {
            for (std::size_t i = 0u; i < rangeCount; ++i)
            {
                if (rawVertexIndex >= ranges[i].vStart && rawVertexIndex <= ranges[i].vEnd)
                {
                    return true;
                }
            }
            return false;
        }

#ifdef _WIN32
        void configureAsyncWorkerThread() noexcept
        {
            const HANDLE curThread = GetCurrentThread();
            SetThreadPriority(curThread, THREAD_PRIORITY_BELOW_NORMAL);

            using PfnSetThreadDescription = HRESULT(WINAPI*)(HANDLE, PCWSTR);
            HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
            if (kernel32 != nullptr)
            {
                const auto setDesc = reinterpret_cast<PfnSetThreadDescription>(
                    GetProcAddress(kernel32, "SetThreadDescription"));
                if (setDesc != nullptr)
                {
                    (void)setDesc(curThread, L"FiredodoRiggedAsyncPack");
                }
            }
        }
#endif
    } // namespace

    class RiggedSourceSlabPool
    {
    public:
        std::vector<std::uint8_t> acquire(std::size_t needBytes)
        {
            {
                std::lock_guard<std::mutex> lk(mMutex);
                std::size_t bestIdx = ~std::size_t{0u};
                std::size_t bestCap = ~std::size_t{0u};
                const std::size_t maxAcceptableCap = (std::max)(needBytes * 4u, std::size_t{65536u});
                for (std::size_t i = 0u; i < mFreeSlabs.size(); ++i)
                {
                    const std::size_t cap = mFreeSlabs[i].capacity();
                    if (cap >= needBytes && cap <= maxAcceptableCap && cap < bestCap)
                    {
                        bestCap = cap;
                        bestIdx = i;
                    }
                }
                if (bestIdx != ~std::size_t{0u})
                {
                    std::vector<std::uint8_t> reused = std::move(mFreeSlabs[bestIdx]);
                    mFreeSlabs[bestIdx] = std::move(mFreeSlabs.back());
                    mFreeSlabs.pop_back();
                    mPooledBytes = (mPooledBytes >= bestCap) ? (mPooledBytes - bestCap) : 0u;
                    ++mHits;
                    if (reused.size() < needBytes)
                    {
                        reused.resize(needBytes);
                    }
                    return reused;
                }
                ++mMisses;
            }
            std::vector<std::uint8_t> fresh;
            fresh.resize(needBytes);
            return fresh;
        }

        void release(std::vector<std::uint8_t>&& slab) noexcept
        {
            try
            {
                const std::size_t cap = slab.capacity();
                if (cap == 0u || cap > kMaxSinglePooledSlabBytes)
                {
                    return;
                }
                std::lock_guard<std::mutex> lk(mMutex);
                if (mShutdown || mFreeSlabs.size() >= kMaxPooledSlabs ||
                    (mPooledBytes + cap) > kMaxPooledSlabBytes)
                {
                    return;
                }
                mPooledBytes += cap;
                mFreeSlabs.push_back(std::move(slab));
            }
            catch (...)
            {
            }
        }

        void trimAll(bool markShutdown = false) noexcept
        {
            try
            {
                std::vector<std::vector<std::uint8_t>> toDrop;
                {
                    std::lock_guard<std::mutex> lk(mMutex);
                    if (markShutdown)
                    {
                        mShutdown = true;
                    }
                    toDrop.swap(mFreeSlabs);
                    mPooledBytes = 0u;
                }
            }
            catch (...)
            {
            }
        }

        void queryCounters(std::uint64_t& outHits, std::uint64_t& outMisses) const noexcept
        {
            try
            {
                std::lock_guard<std::mutex> lk(mMutex);
                outHits = mHits;
                outMisses = mMisses;
            }
            catch (...)
            {
                outHits = 0u;
                outMisses = 0u;
            }
        }

    private:
        mutable std::mutex mMutex;
        std::vector<std::vector<std::uint8_t>> mFreeSlabs;
        std::size_t mPooledBytes = 0u;
        std::uint64_t mHits = 0u;
        std::uint64_t mMisses = 0u;
        bool mShutdown = false;
    };

    ImmutableRiggedSourceSlice::~ImmutableRiggedSourceSlice() noexcept
    {
        if (!mSlab.empty() || mSlab.capacity() > 0u)
        {
            if (auto pool = mOwnerPool.lock())
            {
                pool->release(std::move(mSlab));
            }
        }
    }

    std::shared_ptr<ImmutableRiggedSourceSlice> ImmutableRiggedSourceSlice::createFromView(
        const RawRiggedSourceView& view,
        const std::shared_ptr<RiggedSourceSlabPool>& slabPool)
    {
        const std::uint32_t vCount = view.identity.vCount;
        const std::uint32_t iCount = view.identity.iCount;
        if (vCount < 3u || iCount < 3u || !view.pos4 || !view.weight4 ||
            (!view.indices16 && !view.indices32))
        {
            return nullptr;
        }

        auto slice = std::make_shared<ImmutableRiggedSourceSlice>();
        slice->mIdentity = view.identity;
        slice->mUvXform = view.uvXform;
        if (slice->mUvXform.hasGltfBaseColorTransform && !slice->mUvXform.trigPrecomputed)
        {
            if (std::fabs(slice->mUvXform.rot) > 1e-5f)
            {
                slice->mUvXform.cosR = std::cos(slice->mUvXform.rot);
                slice->mUvXform.sinR = std::sin(slice->mUvXform.rot);
            }
            else
            {
                slice->mUvXform.cosR = 1.0f;
                slice->mUvXform.sinR = 0.0f;
            }
            slice->mUvXform.trigPrecomputed = true;
        }
        slice->mCallerMxcsr = view.hasCallerMxcsr ? view.callerMxcsr : _mm_getcsr();
        slice->mHasCallerMxcsr = true;

        const std::size_t vCountSz = static_cast<std::size_t>(vCount);
        const std::size_t iCountSz = static_cast<std::size_t>(iCount);
        const bool copyNorms = !view.identity.forceCleanUnlitNormals && (view.norm4 != nullptr);

        std::size_t cursor = 0u;
        const auto reserveStream = [&](std::size_t byteLen, std::size_t& outOffset) noexcept {
            cursor = alignUp16(cursor);
            outOffset = cursor;
            cursor += byteLen;
        };

        const std::size_t posBytes = vCountSz * 4u * sizeof(float);
        const std::size_t normBytes = copyNorms ? (vCountSz * 4u * sizeof(float)) : 0u;
        const std::size_t uvBytes = view.uv2 ? (vCountSz * 2u * sizeof(float)) : 0u;
        const std::size_t colBytes = view.color4 ? (vCountSz * 4u * sizeof(std::uint8_t)) : 0u;
        const std::size_t weightBytes = vCountSz * 4u * sizeof(float);
        const std::size_t tangentBytes = view.tangent4 ? (vCountSz * 4u * sizeof(float)) : 0u;
        const std::size_t idx16Bytes = view.indices16 ? (iCountSz * sizeof(std::uint16_t)) : 0u;
        const std::size_t idx32Bytes = (!view.indices16 && view.indices32) ? (iCountSz * sizeof(std::uint32_t)) : 0u;

        reserveStream(posBytes, slice->mPosOffset);
        if (normBytes > 0u) reserveStream(normBytes, slice->mNormOffset);
        if (uvBytes > 0u) reserveStream(uvBytes, slice->mUvOffset);
        if (colBytes > 0u) reserveStream(colBytes, slice->mColorOffset);
        reserveStream(weightBytes, slice->mWeightOffset);
        if (tangentBytes > 0u) reserveStream(tangentBytes, slice->mTangentOffset);
        if (idx16Bytes > 0u) reserveStream(idx16Bytes, slice->mIndices16Offset);
        if (idx32Bytes > 0u) reserveStream(idx32Bytes, slice->mIndices32Offset);

        const std::size_t totalBytes = alignUp16(cursor);
        if (slabPool)
        {
            slice->mOwnerPool = slabPool;
            slice->mSlab = slabPool->acquire(totalBytes);
        }
        else
        {
            slice->mSlab.resize(totalBytes);
        }
        slice->mSlabBytesUsed = totalBytes;

        std::uint8_t* const dst = slice->mSlab.data();
        std::memcpy(dst + slice->mPosOffset, view.pos4, posBytes);
        if (normBytes > 0u) std::memcpy(dst + slice->mNormOffset, view.norm4, normBytes);
        if (uvBytes > 0u) std::memcpy(dst + slice->mUvOffset, view.uv2, uvBytes);
        if (colBytes > 0u) std::memcpy(dst + slice->mColorOffset, view.color4, colBytes);
        std::memcpy(dst + slice->mWeightOffset, view.weight4, weightBytes);
        if (tangentBytes > 0u) std::memcpy(dst + slice->mTangentOffset, view.tangent4, tangentBytes);
        if (idx16Bytes > 0u) std::memcpy(dst + slice->mIndices16Offset, view.indices16, idx16Bytes);
        if (idx32Bytes > 0u) std::memcpy(dst + slice->mIndices32Offset, view.indices32, idx32Bytes);

        if (view.hiddenVertRanges != nullptr && view.hiddenVertRangeCount > 0u)
        {
            slice->mHiddenVertRanges.assign(
                view.hiddenVertRanges,
                view.hiddenVertRanges + view.hiddenVertRangeCount);
        }
        return slice;
    }

    const float* ImmutableRiggedSourceSlice::pos4() const noexcept
    {
        return (mPosOffset != kInvalidOffset)
            ? reinterpret_cast<const float*>(mSlab.data() + mPosOffset)
            : nullptr;
    }

    const float* ImmutableRiggedSourceSlice::norm4() const noexcept
    {
        return (mNormOffset != kInvalidOffset)
            ? reinterpret_cast<const float*>(mSlab.data() + mNormOffset)
            : nullptr;
    }

    const float* ImmutableRiggedSourceSlice::uv2() const noexcept
    {
        return (mUvOffset != kInvalidOffset)
            ? reinterpret_cast<const float*>(mSlab.data() + mUvOffset)
            : nullptr;
    }

    const std::uint8_t* ImmutableRiggedSourceSlice::color4() const noexcept
    {
        return (mColorOffset != kInvalidOffset)
            ? (mSlab.data() + mColorOffset)
            : nullptr;
    }

    const float* ImmutableRiggedSourceSlice::weight4() const noexcept
    {
        return (mWeightOffset != kInvalidOffset)
            ? reinterpret_cast<const float*>(mSlab.data() + mWeightOffset)
            : nullptr;
    }

    const float* ImmutableRiggedSourceSlice::tangent4() const noexcept
    {
        return (mTangentOffset != kInvalidOffset)
            ? reinterpret_cast<const float*>(mSlab.data() + mTangentOffset)
            : nullptr;
    }

    const std::uint16_t* ImmutableRiggedSourceSlice::indices16() const noexcept
    {
        return (mIndices16Offset != kInvalidOffset)
            ? reinterpret_cast<const std::uint16_t*>(mSlab.data() + mIndices16Offset)
            : nullptr;
    }

    const std::uint32_t* ImmutableRiggedSourceSlice::indices32() const noexcept
    {
        return (mIndices32Offset != kInvalidOffset)
            ? reinterpret_cast<const std::uint32_t*>(mSlab.data() + mIndices32Offset)
            : nullptr;
    }

    RawRiggedSourceView ImmutableRiggedSourceSlice::asSourceView() const noexcept
    {
        RawRiggedSourceView view{};
        view.identity = mIdentity;
        view.uvXform = mUvXform;
        view.pos4 = pos4();
        view.norm4 = norm4();
        view.uv2 = uv2();
        view.color4 = color4();
        view.weight4 = weight4();
        view.tangent4 = tangent4();
        view.indices16 = indices16();
        view.indices32 = indices32();
        view.hiddenVertRanges = mHiddenVertRanges.empty() ? nullptr : mHiddenVertRanges.data();
        view.hiddenVertRangeCount = mHiddenVertRanges.size();
        view.callerMxcsr = mCallerMxcsr;
        view.hasCallerMxcsr = mHasCallerMxcsr;
        return view;
    }

    bool packRiggedSliceToBuffers(
        const RawRiggedSourceView& view,
        RiggedBindVertex64* dstBindVerts,
        std::vector<std::uint32_t>& outIndices,
        std::size_t outIndicesWriteOffset,
        std::uint32_t& outEmittedIndexCount,
        std::vector<RiggedJointBindBox>& outJointBindBoxes,
        std::vector<RiggedSubBatchRange>& outSubBatches,
        std::uint8_t& outMaxVertAlpha,
        ParallelForFn parallelFor,
        void* parallelForCtx) noexcept
    {
        outEmittedIndexCount = 0u;
        outJointBindBoxes.clear();
        outSubBatches.clear();
        outMaxVertAlpha = view.color4 ? 0u : 255u;

        const std::uint32_t vStart = view.identity.vStart;
        const std::uint32_t vCount = view.identity.vCount;
        const std::uint32_t iCount = view.identity.iCount;
        if (!dstBindVerts || vCount < 3u || iCount < 3u || !view.pos4 || !view.weight4 ||
            (!view.indices16 && !view.indices32))
        {
            if (outIndices.size() > outIndicesWriteOffset)
            {
                outIndices.resize(outIndicesWriteOffset);
            }
            return false;
        }

        try
        {
            const std::int32_t maxJointIdx =
                (view.identity.skinPaletteCount > 0u)
                    ? static_cast<std::int32_t>(view.identity.skinPaletteCount - 1u)
                    : 0;
            const std::int32_t maxClampedJointIdx = (std::min)(maxJointIdx, std::int32_t{255});
            const std::uint32_t jointAccumCount =
                static_cast<std::uint32_t>((std::max)(std::int32_t{0}, maxClampedJointIdx) + 1);

            PackBindContext ctx{};
            ctx.view = &view;
            ctx.dstBindVerts = dstBindVerts;
            ctx.vCount = vCount;
            ctx.maxClampedJointIdx = maxClampedJointIdx;
            ctx.jointAccumCount = jointAccumCount;
            ctx.hasGltfBaseColorTransform = view.uvXform.hasGltfBaseColorTransform;
            ctx.gltfBaseScaleU = view.uvXform.scaleU;
            ctx.gltfBaseScaleV = view.uvXform.scaleV;
            ctx.gltfBaseOffsetU = view.uvXform.offsetU;
            ctx.gltfBaseOffsetV = view.uvXform.offsetV;
            if (ctx.hasGltfBaseColorTransform)
            {
                if (view.uvXform.trigPrecomputed)
                {
                    ctx.gltfBaseCosR = view.uvXform.cosR;
                    ctx.gltfBaseSinR = view.uvXform.sinR;
                }
                else if (std::fabs(view.uvXform.rot) > 1e-5f)
                {
                    ctx.gltfBaseCosR = std::cos(view.uvXform.rot);
                    ctx.gltfBaseSinR = std::sin(view.uvXform.rot);
                }
                else
                {
                    ctx.gltfBaseCosR = 1.0f;
                    ctx.gltfBaseSinR = 0.0f;
                }
            }

            static thread_local std::array<BindPackChunk, kBindPackMaxJobs> tBindPackChunks{};
            ctx.chunks = tBindPackChunks.data();
            const std::uint32_t rawJobs = vCount / kBindPackVerticesPerJob;
            const std::uint32_t jobCount =
                (parallelFor != nullptr)
                    ? std::clamp(rawJobs, 1u, kBindPackMaxJobs)
                    : 1u;
            ctx.jobCount = jobCount;
            ctx.callerMxcsr = view.hasCallerMxcsr ? view.callerMxcsr : _mm_getcsr();
            ctx.restoreMxcsr = true;

            BindPackChunk& packed = tBindPackChunks[0];
            if (jobCount > 1u)
            {
                parallelFor(parallelForCtx, jobCount, &packBindJobThunk, &ctx);
                for (std::uint32_t job = 1u; job < jobCount; ++job)
                {
                    const BindPackChunk& chunk = tBindPackChunks[job];
                    packed.maxAlpha = (std::max)(packed.maxAlpha, chunk.maxAlpha);
                    for (std::uint32_t ji = 0u; ji < jointAccumCount; ++ji)
                    {
                        if (!chunk.used[ji])
                        {
                            continue;
                        }
                        packed.used[ji] = 1u;
                        packed.minP[ji] = _mm_min_ps(chunk.minP[ji], packed.minP[ji]);
                        packed.maxP[ji] = _mm_max_ps(chunk.maxP[ji], packed.maxP[ji]);
                    }
                }
            }
            else
            {
                const std::uint32_t curMxcsr = _mm_getcsr();
                const bool differentFpMode =
                    view.hasCallerMxcsr && (((curMxcsr ^ view.callerMxcsr) & ~0x3fu) != 0u);
                if (differentFpMode)
                {
                    _mm_setcsr(view.callerMxcsr);
                }
                packBindRangeImpl(ctx, 0u, vCount, packed);
                if (differentFpMode)
                {
                    _mm_setcsr(curMxcsr);
                }
            }

            outMaxVertAlpha = packed.maxAlpha;

            std::uint32_t usedJointCount = 0u;
            for (std::uint32_t ji = 0u; ji < jointAccumCount; ++ji)
            {
                if (packed.used[ji])
                {
                    ++usedJointCount;
                }
            }
            outJointBindBoxes.reserve(usedJointCount);
            for (std::uint32_t ji = 0u; ji < jointAccumCount; ++ji)
            {
                if (!packed.used[ji])
                {
                    continue;
                }
                alignas(16) float minArr[4]{};
                alignas(16) float maxArr[4]{};
                _mm_store_ps(minArr, packed.minP[ji]);
                _mm_store_ps(maxArr, packed.maxP[ji]);
                outJointBindBoxes.push_back(RiggedJointBindBox{
                    static_cast<std::uint8_t>(ji),
                    {minArr[0], minArr[1], minArr[2]},
                    {maxArr[0], maxArr[1], maxArr[2]}});
            }
            if (outJointBindBoxes.capacity() > static_cast<std::size_t>(usedJointCount) + 8u)
            {
                outJointBindBoxes.shrink_to_fit();
            }

            const std::uint32_t triIndexCap = (iCount / 3u) * 3u;
            const bool hasHiddenVerts = (view.hiddenVertRanges != nullptr && view.hiddenVertRangeCount > 0u);
            const std::uint16_t* const idx16 = view.indices16;
            const std::uint32_t* const idx32 = view.indices32;

            if (view.identity.hasMapTexIndexFlag)
            {
                const std::uint32_t numTexList = view.identity.numTexList;
                if (outIndices.size() > outIndicesWriteOffset)
                {
                    outIndices.resize(outIndicesWriteOffset);
                }
                if (numTexList == 0u || triIndexCap < 3u)
                {
                    outEmittedIndexCount = 0u;
                    return true;
                }
                static thread_local std::vector<std::vector<std::uint32_t>> tPerTexScratch;
                if (tPerTexScratch.size() < numTexList)
                {
                    tPerTexScratch.resize(numTexList);
                }
                for (std::uint32_t ti = 0u; ti < numTexList; ++ti)
                {
                    tPerTexScratch[ti].clear();
                }

                for (std::uint32_t ii = 0u; ii < triIndexCap; ii += 3u)
                {
                    const std::uint32_t raw0 = idx16 ? static_cast<std::uint32_t>(idx16[ii + 0u]) : idx32[ii + 0u];
                    const std::uint32_t raw1 = idx16 ? static_cast<std::uint32_t>(idx16[ii + 1u]) : idx32[ii + 1u];
                    const std::uint32_t raw2 = idx16 ? static_cast<std::uint32_t>(idx16[ii + 2u]) : idx32[ii + 2u];
                    if (raw0 >= vStart && raw1 >= vStart && raw2 >= vStart)
                    {
                        if (hasHiddenVerts &&
                            (isVertexHiddenInRanges(view.hiddenVertRanges, view.hiddenVertRangeCount, raw0) ||
                             isVertexHiddenInRanges(view.hiddenVertRanges, view.hiddenVertRangeCount, raw1) ||
                             isVertexHiddenInRanges(view.hiddenVertRanges, view.hiddenVertRangeCount, raw2)))
                        {
                            continue;
                        }
                        const std::uint32_t i0 = raw0 - vStart;
                        const std::uint32_t i1 = raw1 - vStart;
                        const std::uint32_t i2 = raw2 - vStart;
                        if (i0 < vCount && i1 < vCount && i2 < vCount)
                        {
                            std::uint32_t rawTexIdx = 0u;
                            std::memcpy(
                                &rawTexIdx,
                                view.pos4 + static_cast<std::size_t>(i0) * 4u + 3u,
                                sizeof(rawTexIdx));
                            const std::uint32_t bucketIdx = (std::min)(rawTexIdx, numTexList - 1u);
                            auto& bucket = tPerTexScratch[bucketIdx];
                            bucket.push_back(i0);
                            bucket.push_back(i1);
                            bucket.push_back(i2);
                        }
                    }
                }

                const std::size_t needCap = outIndicesWriteOffset + static_cast<std::size_t>(triIndexCap);
                if (outIndices.capacity() < needCap)
                {
                    outIndices.reserve(needCap);
                }
                std::uint32_t emitted = 0u;
                for (std::uint32_t ti = 0u; ti < numTexList; ++ti)
                {
                    const auto& bucketIndices = tPerTexScratch[ti];
                    if (bucketIndices.size() < 3u)
                    {
                        continue;
                    }
                    const std::uint32_t firstInSlice = emitted;
                    outIndices.insert(outIndices.end(), bucketIndices.begin(), bucketIndices.end());
                    const std::uint32_t count = static_cast<std::uint32_t>(bucketIndices.size());
                    outSubBatches.push_back(RiggedSubBatchRange{ti, firstInSlice, count});
                    emitted += count;
                }
                outSubBatches.shrink_to_fit();
                outEmittedIndexCount = emitted;
                return true;
            }

            const std::size_t needIdx = outIndicesWriteOffset + static_cast<std::size_t>(triIndexCap);
            if (outIndices.capacity() < needIdx)
            {
                const std::size_t targetCap = (outIndicesWriteOffset == 0u && outIndices.capacity() == 0u)
                    ? needIdx
                    : (std::max)(
                          needIdx,
                          (std::max)(outIndices.capacity() * 2u, std::size_t{131072u}));
                outIndices.reserve(targetCap);
            }
            outIndices.resize(needIdx);
            std::uint32_t* const dstIndices = outIndices.data() + outIndicesWriteOffset;
            std::size_t outCount = 0u;

            if (!hasHiddenVerts && idx16 != nullptr && vCount <= 0x7FFFFFFFu)
            {
                for (std::uint32_t ii = 0u; ii < triIndexCap; ii += 3u)
                {
                    const std::uint32_t i0 = static_cast<std::uint32_t>(idx16[ii + 0u]) - vStart;
                    const std::uint32_t i1 = static_cast<std::uint32_t>(idx16[ii + 1u]) - vStart;
                    const std::uint32_t i2 = static_cast<std::uint32_t>(idx16[ii + 2u]) - vStart;
                    if (i0 < vCount && i1 < vCount && i2 < vCount)
                    {
                        dstIndices[outCount + 0u] = i0;
                        dstIndices[outCount + 1u] = i1;
                        dstIndices[outCount + 2u] = i2;
                        outCount += 3u;
                    }
                }
            }
            else
            {
                for (std::uint32_t ii = 0u; ii < triIndexCap; ii += 3u)
                {
                    const std::uint32_t raw0 = idx16 ? static_cast<std::uint32_t>(idx16[ii + 0u]) : idx32[ii + 0u];
                    const std::uint32_t raw1 = idx16 ? static_cast<std::uint32_t>(idx16[ii + 1u]) : idx32[ii + 1u];
                    const std::uint32_t raw2 = idx16 ? static_cast<std::uint32_t>(idx16[ii + 2u]) : idx32[ii + 2u];
                    if (raw0 >= vStart && raw1 >= vStart && raw2 >= vStart)
                    {
                        if (hasHiddenVerts &&
                            (isVertexHiddenInRanges(view.hiddenVertRanges, view.hiddenVertRangeCount, raw0) ||
                             isVertexHiddenInRanges(view.hiddenVertRanges, view.hiddenVertRangeCount, raw1) ||
                             isVertexHiddenInRanges(view.hiddenVertRanges, view.hiddenVertRangeCount, raw2)))
                        {
                            continue;
                        }
                        const std::uint32_t i0 = raw0 - vStart;
                        const std::uint32_t i1 = raw1 - vStart;
                        const std::uint32_t i2 = raw2 - vStart;
                        if (i0 < vCount && i1 < vCount && i2 < vCount)
                        {
                            dstIndices[outCount + 0u] = i0;
                            dstIndices[outCount + 1u] = i1;
                            dstIndices[outCount + 2u] = i2;
                            outCount += 3u;
                        }
                    }
                }
            }

            outIndices.resize(outIndicesWriteOffset + outCount);
            outEmittedIndexCount = static_cast<std::uint32_t>(outCount);
            return true;
        }
        catch (...)
        {
            outEmittedIndexCount = 0u;
            outJointBindBoxes.clear();
            outSubBatches.clear();
            if (outIndices.size() > outIndicesWriteOffset)
            {
                outIndices.resize(outIndicesWriteOffset);
            }
            return false;
        }
    }

    bool packRiggedSliceSync(
        const RawRiggedSourceView& view,
        PackedRiggedSliceResult& outResult,
        ParallelForFn parallelFor,
        void* parallelForCtx) noexcept
    {
        outResult = PackedRiggedSliceResult{};
        outResult.identity = view.identity;
        if (view.identity.vCount < 3u || view.identity.iCount < 3u)
        {
            return false;
        }
        try
        {
            outResult.bindVerts.resize(view.identity.vCount);
            std::uint32_t emittedIndices = 0u;
            const bool ok = packRiggedSliceToBuffers(
                view,
                outResult.bindVerts.data(),
                outResult.indices,
                0u,
                emittedIndices,
                outResult.jointBindBoxes,
                outResult.subBatches,
                outResult.maxVertAlpha,
                parallelFor,
                parallelForCtx);
            outResult.valid = ok;
            if (!ok)
            {
                outResult.bindVerts.clear();
                outResult.indices.clear();
            }
            return ok;
        }
        catch (...)
        {
            outResult = PackedRiggedSliceResult{};
            return false;
        }
    }

    bool packImmutableRiggedSlice(
        const ImmutableRiggedSourceSlice& src,
        PackedRiggedSliceResult& outResult) noexcept
    {
        return packRiggedSliceSync(src.asSourceView(), outResult, nullptr, nullptr);
    }

    AsyncPackEnvOverride parseAsyncRiggedPackEnv(const char* envValue) noexcept
    {
        if (!envValue || envValue[0] == '\0')
        {
            return AsyncPackEnvOverride::Default;
        }
        if (std::strcmp(envValue, "0") == 0)
        {
            return AsyncPackEnvOverride::ForceDisabled;
        }
        if (std::strcmp(envValue, "1") == 0)
        {
            return AsyncPackEnvOverride::ForceEnabled;
        }
        return AsyncPackEnvOverride::Default;
    }

    AsyncPackEnvOverride parseAsyncRiggedPackEnvPair(
        const char* asyncEnvValue,
        const char* forceAsyncEnvValue) noexcept
    {
        const AsyncPackEnvOverride baseOverride = parseAsyncRiggedPackEnv(asyncEnvValue);
        if (baseOverride == AsyncPackEnvOverride::ForceDisabled)
        {
            return AsyncPackEnvOverride::ForceDisabled;
        }
        if (parseAsyncRiggedPackEnv(forceAsyncEnvValue) == AsyncPackEnvOverride::ForceEnabled)
        {
            return AsyncPackEnvOverride::ForceEnabled;
        }
        return baseOverride;
    }

    AsyncPackEnvOverride queryAsyncRiggedPackEnvOverride() noexcept
    {
        static const AsyncPackEnvOverride sCachedOverride = []() noexcept -> AsyncPackEnvOverride {
#ifdef _WIN32
            char* asyncBuf = nullptr;
            std::size_t asyncLen = 0u;
            const bool hasAsync =
                (_dupenv_s(&asyncBuf, &asyncLen, "FIREDODO_D3D12_ASYNC_RIGGED_PACK") == 0 && asyncBuf != nullptr);
            char* forceBuf = nullptr;
            std::size_t forceLen = 0u;
            const bool hasForce =
                (_dupenv_s(&forceBuf, &forceLen, "FIREDODO_D3D12_FORCE_ASYNC_RIGGED_PACK") == 0 && forceBuf != nullptr);
            const AsyncPackEnvOverride parsed = parseAsyncRiggedPackEnvPair(
                hasAsync ? asyncBuf : nullptr,
                hasForce ? forceBuf : nullptr);
            if (hasAsync) std::free(asyncBuf);
            if (hasForce) std::free(forceBuf);
            return parsed;
#else
            return parseAsyncRiggedPackEnvPair(
                std::getenv("FIREDODO_D3D12_ASYNC_RIGGED_PACK"),
                std::getenv("FIREDODO_D3D12_FORCE_ASYNC_RIGGED_PACK"));
#endif
        }();
        return sCachedOverride;
    }

    bool shouldUseAsyncRiggedPack(
        bool isHeadlessClient,
        bool isSelfAvatar,
        bool isDeterministicProbeOrSnapshot,
        AsyncPackEnvOverride envOverride) noexcept
    {
        if (isSelfAvatar)
        {
            return false;
        }
        if (envOverride == AsyncPackEnvOverride::ForceDisabled)
        {
            return false;
        }
        if (envOverride == AsyncPackEnvOverride::ForceEnabled)
        {
            return true;
        }
        return !isHeadlessClient && !isDeterministicProbeOrSnapshot;
    }

    struct RiggedAsyncPacker::Impl
    {
        struct BatchRecord
        {
            std::shared_ptr<AvatarAsyncPackBatch> batch;
            std::unordered_map<std::uint64_t, std::shared_ptr<AsyncSliceJob>> slicesByKey;
        };

        struct TransitionRecord
        {
            std::uint64_t arenaGeneration = 0u;
            std::uint64_t cancelEpoch = 0u;
            std::uint32_t lastSeenFrame = 0u;
            ImpostorTransitionPhase phase = ImpostorTransitionPhase::None;
        };

        struct BakeSliceRecord
        {
            std::uint32_t avatarLocalId = 0u;
            std::uint64_t arenaGeneration = 0u;
            std::uint64_t cancelEpoch = 0u;
            std::uint32_t lastSeenFrame = 0u;
            std::shared_ptr<AsyncSliceJob> job;
        };

        struct SliceWorkItem
        {
            std::shared_ptr<AvatarAsyncPackBatch> batch;
            std::shared_ptr<AsyncSliceJob> job;
            std::shared_ptr<ImmutableRiggedSourceSlice> source;
            std::uint64_t cancelEpoch = 0u;
        };

        std::uint32_t mRequestedWorkers = 0u;
        std::shared_ptr<RiggedSourceSlabPool> mSlabPool;

        // Lock hierarchy (strictly enforced to prevent deadlock):
        //   1. mBatchMutex (recursive: admission callbacks re-enter query methods on the same thread)
        //   2. mQueueMutex
        // Background workers NEVER acquire mBatchMutex.
        mutable std::recursive_mutex mBatchMutex;
        std::unordered_map<std::uint32_t, BatchRecord> mBatches;
        std::unordered_map<std::uint32_t, TransitionRecord> mTransitions;
        std::unordered_map<std::uint64_t, BakeSliceRecord> mBakeSlices;
        std::unordered_set<std::uint32_t> mDeferredAvatars;
        std::uint32_t mDeferredFrameNum = 0u;
        bool mHasDeferredFrame = false;

        mutable std::mutex mQueueMutex;
        std::condition_variable mQueueCv;
        std::deque<SliceWorkItem> mPendingQueue;
        std::deque<BatchRecord> mDeferredGarbageBatches;
        std::deque<SliceWorkItem> mDeferredGarbageWorkItems;
        std::vector<std::thread> mWorkers;
        bool mWorkersStarted = false;

        std::atomic<bool> mShutdown{false};
        std::atomic<bool> mHasAnyActiveTransitionOrBatch{false};
        std::atomic<std::uint64_t> mCancelEpoch{1u};
        std::atomic<std::uint32_t> mWorkerCount{0u};

        void syncHasAnyActiveLocked() noexcept
        {
            mHasAnyActiveTransitionOrBatch.store(
                !mBatches.empty() || !mTransitions.empty(),
                std::memory_order_release);
        }

        bool hasAnyActiveTransitionOrBatch() const noexcept
        {
            return !mShutdown.load(std::memory_order_acquire) &&
                   mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire);
        }

        std::atomic<std::uint64_t> mSlicesEnqueued{0u};
        std::atomic<std::uint64_t> mSlicesPackedByWorkers{0u};
        std::atomic<std::uint64_t> mSlicesCommitted{0u};
        std::atomic<std::uint64_t> mStaleDiscardsAndRequeues{0u};
        std::atomic<std::uint64_t> mBatchesCancelled{0u};

        explicit Impl(std::uint32_t requestedWorkers) noexcept
            : mRequestedWorkers(requestedWorkers)
            , mSlabPool(std::make_shared<RiggedSourceSlabPool>())
        {
        }

        ~Impl() noexcept
        {
            shutdown();
        }

        void ensureWorkersStartedLockedQueue() noexcept
        {
            if (mWorkersStarted || mShutdown.load(std::memory_order_acquire))
            {
                return;
            }
            const unsigned hw = std::thread::hardware_concurrency();
            const std::uint32_t defaultWorkers = std::clamp(
                (hw != 0u) ? (hw / 4u) : 2u,
                2u,
                4u);
            const std::uint32_t targetWorkers =
                (mRequestedWorkers != 0u)
                    ? std::clamp(mRequestedWorkers, 1u, 8u)
                    : defaultWorkers;
            try
            {
                mWorkers.reserve(targetWorkers);
                for (std::uint32_t wi = 0u; wi < targetWorkers; ++wi)
                {
                    mWorkers.emplace_back([this]() { workerLoop(); });
                }
                mWorkerCount.store(static_cast<std::uint32_t>(mWorkers.size()), std::memory_order_release);
                mWorkersStarted = true;
            }
            catch (...)
            {
                mWorkerCount.store(static_cast<std::uint32_t>(mWorkers.size()), std::memory_order_release);
                mWorkersStarted = !mWorkers.empty();
            }
        }

        void workerLoop() noexcept
        {
#ifdef _WIN32
            configureAsyncWorkerThread();
#endif
            try
            {
                while (true)
                {
                    SliceWorkItem item{};
                    BatchRecord garbageBatch{};
                    SliceWorkItem garbageItem{};
                    bool hasGarbageBatch = false;
                    bool hasGarbageItem = false;
                    {
                        std::unique_lock<std::mutex> lk(mQueueMutex);
                        mQueueCv.wait(lk, [this]() {
                            return mShutdown.load(std::memory_order_acquire) ||
                                   !mPendingQueue.empty() ||
                                   !mDeferredGarbageBatches.empty() ||
                                   !mDeferredGarbageWorkItems.empty();
                        });
                        const bool shuttingDown = mShutdown.load(std::memory_order_acquire);
                        if (shuttingDown &&
                            mPendingQueue.empty() &&
                            mDeferredGarbageBatches.empty() &&
                            mDeferredGarbageWorkItems.empty())
                        {
                            return;
                        }
                        if (!mDeferredGarbageBatches.empty() &&
                            (mPendingQueue.empty() || mDeferredGarbageBatches.size() >= 4u || shuttingDown))
                        {
                            garbageBatch = std::move(mDeferredGarbageBatches.front());
                            mDeferredGarbageBatches.pop_front();
                            hasGarbageBatch = true;
                        }
                        else if (!mPendingQueue.empty())
                        {
                            item = std::move(mPendingQueue.front());
                            mPendingQueue.pop_front();
                        }
                        else if (!mDeferredGarbageWorkItems.empty())
                        {
                            garbageItem = std::move(mDeferredGarbageWorkItems.front());
                            mDeferredGarbageWorkItems.pop_front();
                            hasGarbageItem = true;
                        }
                        else
                        {
                            continue;
                        }
                    }

                    if (hasGarbageBatch || hasGarbageItem)
                    {
                        // Destroy retired batch / cancelled work item outside all locks on worker thread.
                        continue;
                    }

                    const bool isCancelled =
                        !item.job || !item.source ||
                        mShutdown.load(std::memory_order_acquire) ||
                        item.job->cancelled.load(std::memory_order_acquire) ||
                        (item.batch && item.batch->cancelled.load(std::memory_order_acquire)) ||
                        (item.cancelEpoch != mCancelEpoch.load(std::memory_order_acquire));

                    if (!isCancelled)
                    {
                        PackedRiggedSliceResult packed{};
                        (void)packImmutableRiggedSlice(*item.source, packed);
                        item.source.reset(); // Return input slab to pool immediately after packing.

                        if (!mShutdown.load(std::memory_order_acquire) &&
                            !item.job->cancelled.load(std::memory_order_acquire) &&
                            (!item.batch || !item.batch->cancelled.load(std::memory_order_acquire)) &&
                            item.cancelEpoch == mCancelEpoch.load(std::memory_order_acquire))
                        {
                            item.job->result = std::move(packed);
                            item.job->completed.store(true, std::memory_order_release);
                            if (item.batch)
                            {
                                item.batch->completedSlices.fetch_add(1u, std::memory_order_release);
                            }
                            mSlicesPackedByWorkers.fetch_add(1u, std::memory_order_relaxed);
                        }
                    }
                    else
                    {
                        item.source.reset();
                    }
                }
            }
            catch (...)
            {
            }
        }

        void noteDeferredLockedBatch(std::uint32_t avatarLocalId, std::uint32_t frameNum)
        {
            if (!mHasDeferredFrame || mDeferredFrameNum != frameNum)
            {
                mDeferredAvatars.clear();
                mDeferredFrameNum = frameNum;
                mHasDeferredFrame = true;
            }
            mDeferredAvatars.insert(avatarLocalId);
        }

        bool enqueueSliceIntoBatchLockedBatch(
            BatchRecord& rec,
            const RawRiggedSourceView& sourceView,
            std::uint64_t curEpoch) noexcept
        {
            try
            {
                if (mShutdown.load(std::memory_order_acquire))
                {
                    return false;
                }
                std::shared_ptr<ImmutableRiggedSourceSlice> snapshot =
                    ImmutableRiggedSourceSlice::createFromView(sourceView, mSlabPool);
                if (!snapshot)
                {
                    return false;
                }

                auto job = std::make_shared<AsyncSliceJob>();
                job->identity = sourceView.identity;

                {
                    std::lock_guard<std::mutex> qlk(mQueueMutex);
                    if (mShutdown.load(std::memory_order_acquire))
                    {
                        return false;
                    }
                    ensureWorkersStartedLockedQueue();
                    if (!mWorkersStarted || mWorkers.empty())
                    {
                        return false;
                    }
                    rec.slicesByKey.emplace(sourceView.identity.sliceKey, job);
                    rec.batch->totalSlices += 1u;
                    rec.batch->estimatedVerts += static_cast<std::uint64_t>(sourceView.identity.vCount);
                    rec.batch->estimatedIndices += static_cast<std::uint64_t>((sourceView.identity.iCount / 3u) * 3u);
                    rec.batch->sealed = false;
                    mPendingQueue.push_back(SliceWorkItem{
                        rec.batch,
                        std::move(job),
                        std::move(snapshot),
                        curEpoch});
                }
                mQueueCv.notify_one();
                mSlicesEnqueued.fetch_add(1u, std::memory_order_relaxed);
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        void cancelBatchRecordLockedBatch(BatchRecord& rec) noexcept
        {
            if (rec.batch && !rec.batch->cancelled.exchange(true, std::memory_order_acq_rel))
            {
                mBatchesCancelled.fetch_add(1u, std::memory_order_relaxed);
            }
        }

        void retireBatchRecordOffThreadLockedBatch(BatchRecord&& rec) noexcept
        {
            if (!rec.batch && rec.slicesByKey.empty())
            {
                return;
            }
            if (!mShutdown.load(std::memory_order_acquire) &&
                mWorkerCount.load(std::memory_order_acquire) > 0u)
            {
                try
                {
                    std::lock_guard<std::mutex> qlk(mQueueMutex);
                    if (!mShutdown.load(std::memory_order_acquire) && mWorkersStarted && !mWorkers.empty())
                    {
                        mDeferredGarbageBatches.push_back(std::move(rec));
                        mQueueCv.notify_one();
                        return;
                    }
                }
                catch (...)
                {
                }
            }
        }

        AsyncSliceAction tryConsumeOrEnqueueSlice(
            std::uint32_t avatarLocalId,
            const RawRiggedSourceView& sourceView,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum,
            PackedRiggedSliceResult& outResult,
            bool (*canAdmitCommit)(void* ctx, std::uint32_t estVerts, std::uint32_t estIndices) noexcept,
            void* canAdmitCtx,
            bool fallbackSyncOnReadyMismatch) noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                sourceView.identity.vCount < 3u ||
                sourceView.identity.iCount < 3u ||
                !sourceView.pos4 ||
                !sourceView.weight4 ||
                (!sourceView.indices16 && !sourceView.indices32))
            {
                return AsyncSliceAction::FallbackSync;
            }

            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                if (mShutdown.load(std::memory_order_acquire))
                {
                    return AsyncSliceAction::FallbackSync;
                }
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);

                auto it = mBatches.find(avatarLocalId);
                if (it != mBatches.end())
                {
                    BatchRecord& rec = it->second;
                    const bool epochOrArenaStale =
                        !rec.batch ||
                        rec.batch->cancelled.load(std::memory_order_acquire) ||
                        rec.batch->cancelEpoch != curEpoch ||
                        rec.batch->arenaGeneration != arenaGeneration;
                    if (epochOrArenaStale)
                    {
                        cancelBatchRecordLockedBatch(rec);
                        BatchRecord doomed = std::move(it->second);
                        mBatches.erase(it);
                        syncHasAnyActiveLocked();
                        retireBatchRecordOffThreadLockedBatch(std::move(doomed));
                        it = mBatches.end();
                        mStaleDiscardsAndRequeues.fetch_add(1u, std::memory_order_relaxed);
                    }
                }

                if (it != mBatches.end())
                {
                    BatchRecord& rec = it->second;
                    AvatarAsyncPackBatch& batch = *rec.batch;
                    batch.lastSeenFrame = frameNum;

                    // Case 1: Sealed batch has completed ALL slices atomically!
                    if (batch.isReadyAtomic())
                    {
                        auto sliceIt = rec.slicesByKey.find(sourceView.identity.sliceKey);
                        if (sliceIt != rec.slicesByKey.end())
                        {
                            AsyncSliceJob& job = *sliceIt->second;
                            const bool idMatches = (job.identity == sourceView.identity);
                            if (idMatches && job.completed.load(std::memory_order_acquire) &&
                                job.result.valid && !job.consumed)
                            {
                                // Check whole-batch upload admission BEFORE consuming the first slice of a ready batch
                                // so a frame upload-cap rejection preserves the packed batch for the next frame
                                // and avoids starting a commit whose later slices exceed the budget.
                                if (!batch.commitStarted && canAdmitCommit != nullptr)
                                {
                                    const std::uint32_t batchVerts = static_cast<std::uint32_t>(
                                        (std::min)(
                                            batch.estimatedVerts,
                                            static_cast<std::uint64_t>((std::numeric_limits<std::uint32_t>::max)())));
                                    const std::uint32_t batchIndices = static_cast<std::uint32_t>(
                                        (std::min)(
                                            batch.estimatedIndices,
                                            static_cast<std::uint64_t>((std::numeric_limits<std::uint32_t>::max)())));
                                    if (!canAdmitCommit(canAdmitCtx, batchVerts, batchIndices))
                                    {
                                        noteDeferredLockedBatch(avatarLocalId, frameNum);
                                        return AsyncSliceAction::InFlightPending;
                                    }
                                }
                                if (!batch.commitStarted)
                                {
                                    batch.commitStarted = true;
                                    batch.commitStartedFrame = frameNum;
                                }
                                job.consumed = true;
                                outResult = std::move(job.result);
                                mSlicesCommitted.fetch_add(1u, std::memory_order_relaxed);
                                return AsyncSliceAction::ReadyCommitted;
                            }

                            if (!idMatches)
                            {
                                // Source mutated mid-flight before commit!
                                mStaleDiscardsAndRequeues.fetch_add(1u, std::memory_order_relaxed);
                                if (fallbackSyncOnReadyMismatch ||
                                    (batch.commitStarted && batch.commitStartedFrame == frameNum))
                                {
                                    // Earlier sibling slices (or pre-Step-2a unrigged attachments on an
                                    // admitted commit frame) already committed this frame; fall back to
                                    // sync for just this mutated slice so there is zero half-3D or 2D+3D overlap.
                                    if (!batch.commitStarted)
                                    {
                                        batch.commitStarted = true;
                                        batch.commitStartedFrame = frameNum;
                                    }
                                    return AsyncSliceAction::FallbackSync;
                                }
                                // Discard stale batch and requeue cleanly.
                                cancelBatchRecordLockedBatch(rec);
                                BatchRecord doomed = std::move(it->second);
                                mBatches.erase(it);
                                syncHasAnyActiveLocked();
                                retireBatchRecordOffThreadLockedBatch(std::move(doomed));
                                it = mBatches.end();
                            }
                            else
                            {
                                // Already consumed (duplicate call in same frame) or invalid packed output.
                                return AsyncSliceAction::FallbackSync;
                            }
                        }
                        else
                        {
                            // A brand-new slice appeared for this avatar that wasn't in the ready batch.
                            if (fallbackSyncOnReadyMismatch ||
                                (batch.commitStarted && batch.commitStartedFrame == frameNum))
                            {
                                if (!batch.commitStarted)
                                {
                                    batch.commitStarted = true;
                                    batch.commitStartedFrame = frameNum;
                                }
                                return AsyncSliceAction::FallbackSync;
                            }
                            // Unseal and enqueue this newly discovered slice before committing any slice.
                            if (enqueueSliceIntoBatchLockedBatch(rec, sourceView, curEpoch))
                            {
                                noteDeferredLockedBatch(avatarLocalId, frameNum);
                                return AsyncSliceAction::EnqueuedPending;
                            }
                            return AsyncSliceAction::FallbackSync;
                        }
                    }
                    else
                    {
                        // Case 2: Batch is currently collecting or in-flight (completedSlices < totalSlices).
                        auto sliceIt = rec.slicesByKey.find(sourceView.identity.sliceKey);
                        if (sliceIt != rec.slicesByKey.end())
                        {
                            if (sliceIt->second->identity == sourceView.identity)
                            {
                                noteDeferredLockedBatch(avatarLocalId, frameNum);
                                return AsyncSliceAction::InFlightPending;
                            }
                            // Source mutated mid-flight while packing! Discard old batch and requeue fresh.
                            mStaleDiscardsAndRequeues.fetch_add(1u, std::memory_order_relaxed);
                            cancelBatchRecordLockedBatch(rec);
                            BatchRecord doomed = std::move(it->second);
                            mBatches.erase(it);
                            syncHasAnyActiveLocked();
                            retireBatchRecordOffThreadLockedBatch(std::move(doomed));
                            it = mBatches.end();
                        }
                        else
                        {
                            if (enqueueSliceIntoBatchLockedBatch(rec, sourceView, curEpoch))
                            {
                                noteDeferredLockedBatch(avatarLocalId, frameNum);
                                return AsyncSliceAction::EnqueuedPending;
                            }
                            return AsyncSliceAction::FallbackSync;
                        }
                    }
                }

                // Case 3: Start a fresh AvatarAsyncPackBatch for `avatarLocalId`.
                BatchRecord freshRec{};
                freshRec.batch = std::make_shared<AvatarAsyncPackBatch>();
                freshRec.batch->avatarLocalId = avatarLocalId;
                freshRec.batch->arenaGeneration = arenaGeneration;
                freshRec.batch->cancelEpoch = curEpoch;
                freshRec.batch->createdFrame = frameNum;
                freshRec.batch->lastSeenFrame = frameNum;
                freshRec.batch->sealed = false;

                if (!enqueueSliceIntoBatchLockedBatch(freshRec, sourceView, curEpoch))
                {
                    return AsyncSliceAction::FallbackSync;
                }
                mBatches.emplace(avatarLocalId, std::move(freshRec));
                syncHasAnyActiveLocked();
                noteDeferredLockedBatch(avatarLocalId, frameNum);
                return AsyncSliceAction::EnqueuedPending;
            }
            catch (...)
            {
                return AsyncSliceAction::FallbackSync;
            }
        }

        void beginImpostorTransition(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum,
            bool wakeHoldOneFrame) noexcept
        {
            if (avatarLocalId == 0u || mShutdown.load(std::memory_order_acquire))
            {
                return;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                if (mShutdown.load(std::memory_order_acquire))
                {
                    return;
                }
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                const ImpostorTransitionPhase targetPhase = wakeHoldOneFrame
                    ? ImpostorTransitionPhase::WakeHold
                    : ImpostorTransitionPhase::PendingDiscovery;
                auto it = mTransitions.find(avatarLocalId);
                if (it != mTransitions.end() &&
                    it->second.cancelEpoch == curEpoch &&
                    it->second.arenaGeneration == arenaGeneration)
                {
                    it->second.lastSeenFrame = frameNum;
                    if (wakeHoldOneFrame && it->second.phase == ImpostorTransitionPhase::PendingDiscovery)
                    {
                        // Upgrade discovery -> 1-frame wake hold when resumeD3D12Avatar3D() just
                        // dirtied a rigged drawable for Frame N+1 updateGeom().
                        it->second.phase = ImpostorTransitionPhase::WakeHold;
                    }
                    return;
                }
                TransitionRecord rec{};
                rec.arenaGeneration = arenaGeneration;
                rec.cancelEpoch = curEpoch;
                rec.lastSeenFrame = frameNum;
                rec.phase = targetPhase;
                mTransitions[avatarLocalId] = rec;
                syncHasAnyActiveLocked();
            }
            catch (...)
            {
            }
        }

        ImpostorTransitionPhase transitionPhase(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum) noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return ImpostorTransitionPhase::None;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                auto itBatch = mBatches.find(avatarLocalId);
                const bool hasLiveBatch =
                    (itBatch != mBatches.end() &&
                     itBatch->second.batch &&
                     !itBatch->second.batch->cancelled.load(std::memory_order_acquire) &&
                     itBatch->second.batch->cancelEpoch == curEpoch &&
                     itBatch->second.batch->arenaGeneration == arenaGeneration);
                auto itTr = mTransitions.find(avatarLocalId);
                if (itTr != mTransitions.end() &&
                    itTr->second.cancelEpoch == curEpoch &&
                    itTr->second.arenaGeneration == arenaGeneration &&
                    itTr->second.phase != ImpostorTransitionPhase::None)
                {
                    itTr->second.lastSeenFrame = frameNum;
                    if (hasLiveBatch)
                    {
                        itBatch->second.batch->lastSeenFrame = frameNum;
                        if (itTr->second.phase == ImpostorTransitionPhase::PackingOrCommitting)
                        {
                            return ImpostorTransitionPhase::PackingOrCommitting;
                        }
                    }
                    return itTr->second.phase;
                }
                if (hasLiveBatch)
                {
                    itBatch->second.batch->lastSeenFrame = frameNum;
                    return ImpostorTransitionPhase::PackingOrCommitting;
                }
                return ImpostorTransitionPhase::None;
            }
            catch (...)
            {
                return ImpostorTransitionPhase::None;
            }
        }

        bool isInImpostorTransition(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration) const noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                auto itTr = mTransitions.find(avatarLocalId);
                if (itTr != mTransitions.end() &&
                    itTr->second.cancelEpoch == curEpoch &&
                    itTr->second.arenaGeneration == arenaGeneration &&
                    itTr->second.phase != ImpostorTransitionPhase::None)
                {
                    return true;
                }
                auto itBatch = mBatches.find(avatarLocalId);
                if (itBatch != mBatches.end() && itBatch->second.batch)
                {
                    const AvatarAsyncPackBatch& batch = *itBatch->second.batch;
                    if (!batch.cancelled.load(std::memory_order_acquire) &&
                        batch.cancelEpoch == curEpoch &&
                        batch.arenaGeneration == arenaGeneration)
                    {
                        return true;
                    }
                }
                return false;
            }
            catch (...)
            {
                return false;
            }
        }

        void cancelAvatarTransition(std::uint32_t avatarLocalId) noexcept
        {
            if (avatarLocalId == 0u ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                mTransitions.erase(avatarLocalId);
                auto it = mBatches.find(avatarLocalId);
                if (it != mBatches.end())
                {
                    cancelBatchRecordLockedBatch(it->second);
                    BatchRecord doomed = std::move(it->second);
                    mBatches.erase(it);
                    syncHasAnyActiveLocked();
                    retireBatchRecordOffThreadLockedBatch(std::move(doomed));
                    return;
                }
                syncHasAnyActiveLocked();
            }
            catch (...)
            {
            }
        }

        bool hasActiveBatch(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration) const noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it == mBatches.end() || !it->second.batch)
                {
                    return false;
                }
                const AvatarAsyncPackBatch& batch = *it->second.batch;
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                return !batch.cancelled.load(std::memory_order_acquire) &&
                       batch.cancelEpoch == curEpoch &&
                       batch.arenaGeneration == arenaGeneration;
            }
            catch (...)
            {
                return false;
            }
        }

        bool hasPendingBatch(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum) noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it == mBatches.end() || !it->second.batch)
                {
                    return false;
                }
                AvatarAsyncPackBatch& batch = *it->second.batch;
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                if (batch.cancelled.load(std::memory_order_acquire) ||
                    batch.cancelEpoch != curEpoch ||
                    batch.arenaGeneration != arenaGeneration)
                {
                    return false;
                }
                batch.lastSeenFrame = frameNum;
                return !batch.isReadyAtomic();
            }
            catch (...)
            {
                return false;
            }
        }

        bool isBatchReady(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration) const noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it == mBatches.end() || !it->second.batch)
                {
                    return false;
                }
                const AvatarAsyncPackBatch& batch = *it->second.batch;
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                if (batch.cancelled.load(std::memory_order_acquire) ||
                    batch.cancelEpoch != curEpoch ||
                    batch.arenaGeneration != arenaGeneration)
                {
                    return false;
                }
                return batch.isReadyAtomic();
            }
            catch (...)
            {
                return false;
            }
        }

        bool getReadyBatchTotals(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t& outEstVerts,
            std::uint32_t& outEstIndices) const noexcept
        {
            outEstVerts = 0u;
            outEstIndices = 0u;
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it == mBatches.end() || !it->second.batch)
                {
                    return false;
                }
                const AvatarAsyncPackBatch& batch = *it->second.batch;
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                if (batch.cancelled.load(std::memory_order_acquire) ||
                    batch.cancelEpoch != curEpoch ||
                    batch.arenaGeneration != arenaGeneration ||
                    !batch.isReadyAtomic())
                {
                    return false;
                }
                outEstVerts = static_cast<std::uint32_t>(
                    (std::min)(
                        batch.estimatedVerts,
                        static_cast<std::uint64_t>((std::numeric_limits<std::uint32_t>::max)())));
                outEstIndices = static_cast<std::uint32_t>(
                    (std::min)(
                        batch.estimatedIndices,
                        static_cast<std::uint64_t>((std::numeric_limits<std::uint32_t>::max)())));
                return true;
            }
            catch (...)
            {
                outEstVerts = 0u;
                outEstIndices = 0u;
                return false;
            }
        }

        void markCommitAdmittedForFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) noexcept
        {
            if (avatarLocalId == 0u || mShutdown.load(std::memory_order_acquire))
            {
                return;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it != mBatches.end() && it->second.batch)
                {
                    it->second.batch->commitAdmitted = true;
                    it->second.batch->commitAdmittedFrame = frameNum;
                    it->second.batch->lastSeenFrame = frameNum;
                }
            }
            catch (...)
            {
            }
        }

        bool isCommitAdmittedForFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) const noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                !mHasAnyActiveTransitionOrBatch.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it == mBatches.end() || !it->second.batch)
                {
                    return false;
                }
                const AvatarAsyncPackBatch& batch = *it->second.batch;
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                if (batch.cancelled.load(std::memory_order_acquire) ||
                    batch.cancelEpoch != curEpoch)
                {
                    return false;
                }
                return (batch.commitAdmitted && batch.commitAdmittedFrame == frameNum) ||
                       (batch.commitStarted && batch.commitStartedFrame == frameNum);
            }
            catch (...)
            {
                return false;
            }
        }

        AsyncSliceAction tryConsumeOrEnqueueBakeSlice(
            std::uint32_t avatarLocalId,
            const RawRiggedSourceView& sourceView,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum,
            PackedRiggedSliceResult& outResult,
            bool (*canAdmitSlice)(void* ctx, std::uint32_t estVerts, std::uint32_t estIndices) noexcept,
            void* canAdmitCtx) noexcept
        {
            if (avatarLocalId == 0u ||
                mShutdown.load(std::memory_order_acquire) ||
                sourceView.identity.vCount < 3u ||
                sourceView.identity.iCount < 3u ||
                !sourceView.pos4 ||
                !sourceView.weight4 ||
                (!sourceView.indices16 && !sourceView.indices32))
            {
                return AsyncSliceAction::FallbackSync;
            }

            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                if (mShutdown.load(std::memory_order_acquire))
                {
                    return AsyncSliceAction::FallbackSync;
                }
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);

                auto it = mBakeSlices.find(sourceView.identity.sliceKey);
                if (it != mBakeSlices.end())
                {
                    BakeSliceRecord& rec = it->second;
                    const bool stale =
                        !rec.job ||
                        rec.job->cancelled.load(std::memory_order_acquire) ||
                        rec.cancelEpoch != curEpoch ||
                        rec.arenaGeneration != arenaGeneration ||
                        rec.avatarLocalId != avatarLocalId ||
                        !(rec.job->identity == sourceView.identity);
                    if (stale)
                    {
                        if (rec.job)
                        {
                            rec.job->cancelled.store(true, std::memory_order_release);
                        }
                        mBakeSlices.erase(it);
                        it = mBakeSlices.end();
                        mStaleDiscardsAndRequeues.fetch_add(1u, std::memory_order_relaxed);
                    }
                }

                if (it != mBakeSlices.end())
                {
                    BakeSliceRecord& rec = it->second;
                    rec.lastSeenFrame = frameNum;
                    AsyncSliceJob& job = *rec.job;
                    if (!job.completed.load(std::memory_order_acquire))
                    {
                        return AsyncSliceAction::InFlightPending;
                    }
                    if (!job.result.valid || job.consumed)
                    {
                        mBakeSlices.erase(it);
                        return AsyncSliceAction::FallbackSync;
                    }
                    const std::uint32_t estIndices = (sourceView.identity.iCount / 3u) * 3u;
                    if (canAdmitSlice != nullptr &&
                        !canAdmitSlice(canAdmitCtx, sourceView.identity.vCount, estIndices))
                    {
                        // Keep packed result intact for next frame's <= 6 MB upload budget without repacking.
                        return AsyncSliceAction::InFlightPending;
                    }
                    job.consumed = true;
                    outResult = std::move(job.result);
                    mBakeSlices.erase(it);
                    mSlicesCommitted.fetch_add(1u, std::memory_order_relaxed);
                    return AsyncSliceAction::ReadyCommitted;
                }

                std::shared_ptr<ImmutableRiggedSourceSlice> snapshot =
                    ImmutableRiggedSourceSlice::createFromView(sourceView, mSlabPool);
                if (!snapshot)
                {
                    return AsyncSliceAction::FallbackSync;
                }

                auto job = std::make_shared<AsyncSliceJob>();
                job->identity = sourceView.identity;

                {
                    std::lock_guard<std::mutex> qlk(mQueueMutex);
                    if (mShutdown.load(std::memory_order_acquire))
                    {
                        return AsyncSliceAction::FallbackSync;
                    }
                    ensureWorkersStartedLockedQueue();
                    if (!mWorkersStarted || mWorkers.empty())
                    {
                        return AsyncSliceAction::FallbackSync;
                    }
                    BakeSliceRecord freshRec{};
                    freshRec.avatarLocalId = avatarLocalId;
                    freshRec.arenaGeneration = arenaGeneration;
                    freshRec.cancelEpoch = curEpoch;
                    freshRec.lastSeenFrame = frameNum;
                    freshRec.job = job;
                    mBakeSlices.emplace(sourceView.identity.sliceKey, std::move(freshRec));
                    mPendingQueue.push_back(SliceWorkItem{
                        nullptr,
                        std::move(job),
                        std::move(snapshot),
                        curEpoch});
                }
                mQueueCv.notify_one();
                mSlicesEnqueued.fetch_add(1u, std::memory_order_relaxed);
                return AsyncSliceAction::EnqueuedPending;
            }
            catch (...)
            {
                return AsyncSliceAction::FallbackSync;
            }
        }

        bool unconsumeReadySlice(
            std::uint32_t avatarLocalId,
            std::uint64_t sliceKey,
            PackedRiggedSliceResult&& packedSlice) noexcept
        {
            if (avatarLocalId == 0u || !packedSlice.valid || mShutdown.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it == mBatches.end() || !it->second.batch)
                {
                    return false;
                }
                auto sliceIt = it->second.slicesByKey.find(sliceKey);
                if (sliceIt == it->second.slicesByKey.end() || !sliceIt->second)
                {
                    return false;
                }
                AsyncSliceJob& job = *sliceIt->second;
                if (!job.consumed)
                {
                    return false;
                }
                job.result = std::move(packedSlice);
                job.consumed = false;
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        bool wasAvatarDeferredThisFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) const noexcept
        {
            if (avatarLocalId == 0u)
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                return mHasDeferredFrame &&
                       (mDeferredFrameNum == frameNum) &&
                       (mDeferredAvatars.find(avatarLocalId) != mDeferredAvatars.end());
            }
            catch (...)
            {
                return false;
            }
        }

        void markAvatarDeferredThisFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) noexcept
        {
            if (avatarLocalId == 0u)
            {
                return;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                noteDeferredLockedBatch(avatarLocalId, frameNum);
            }
            catch (...)
            {
            }
        }

        void copyDeferredAvatarsForFrame(
            std::uint32_t frameNum,
            std::vector<std::uint32_t>& outAvatarIds) const noexcept
        {
            outAvatarIds.clear();
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                if (!mHasDeferredFrame || mDeferredFrameNum != frameNum || mDeferredAvatars.empty())
                {
                    return;
                }
                outAvatarIds.reserve(mDeferredAvatars.size());
                for (const std::uint32_t avId : mDeferredAvatars)
                {
                    outAvatarIds.push_back(avId);
                }
            }
            catch (...)
            {
                outAvatarIds.clear();
            }
        }

        bool tryTakeReadyBatch(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::vector<PackedRiggedSliceResult>& outSlices) noexcept
        {
            outSlices.clear();
            if (avatarLocalId == 0u || mShutdown.load(std::memory_order_acquire))
            {
                return false;
            }
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                auto it = mBatches.find(avatarLocalId);
                if (it == mBatches.end() || !it->second.batch)
                {
                    return false;
                }
                BatchRecord& rec = it->second;
                const AvatarAsyncPackBatch& batch = *rec.batch;
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                if (batch.cancelled.load(std::memory_order_acquire) ||
                    batch.cancelEpoch != curEpoch ||
                    batch.arenaGeneration != arenaGeneration ||
                    !batch.isReadyAtomic())
                {
                    return false;
                }

                outSlices.reserve(rec.slicesByKey.size());
                for (auto& kv : rec.slicesByKey)
                {
                    if (!kv.second || !kv.second->completed.load(std::memory_order_acquire) ||
                        !kv.second->result.valid)
                    {
                        outSlices.clear();
                        return false;
                    }
                    outSlices.push_back(std::move(kv.second->result));
                }
                const std::uint64_t committedNow = static_cast<std::uint64_t>(outSlices.size());
                mBatches.erase(it);
                syncHasAnyActiveLocked();
                mSlicesCommitted.fetch_add(committedNow, std::memory_order_relaxed);
                return true;
            }
            catch (...)
            {
                outSlices.clear();
                return false;
            }
        }

        void endFrame(std::uint32_t frameNum, std::uint64_t arenaGeneration) noexcept
        {
            try
            {
                std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                const std::uint64_t curEpoch = mCancelEpoch.load(std::memory_order_acquire);
                for (auto it = mBatches.begin(); it != mBatches.end();)
                {
                    const std::uint32_t avId = it->first;
                    BatchRecord& rec = it->second;
                    if (!rec.batch)
                    {
                        it = mBatches.erase(it);
                        continue;
                    }
                    AvatarAsyncPackBatch& batch = *rec.batch;
                    const bool staleEpochOrArena =
                        batch.cancelled.load(std::memory_order_acquire) ||
                        batch.cancelEpoch != curEpoch ||
                        batch.arenaGeneration != arenaGeneration;
                    const bool committedThisFrame =
                        batch.commitStarted ||
                        (batch.commitAdmitted && batch.commitAdmittedFrame == frameNum);
                    const bool idleAbandoned =
                        (frameNum >= batch.lastSeenFrame) &&
                        ((frameNum - batch.lastSeenFrame) > kMaxIdleBatchFrames);

                    if (staleEpochOrArena || idleAbandoned)
                    {
                        cancelBatchRecordLockedBatch(rec);
                        BatchRecord doomed = std::move(it->second);
                        it = mBatches.erase(it);
                        retireBatchRecordOffThreadLockedBatch(std::move(doomed));
                        continue;
                    }

                    if (committedThisFrame)
                    {
                        const bool deferredOnCommitFrame =
                            mHasDeferredFrame &&
                            (mDeferredFrameNum == frameNum) &&
                            (mDeferredAvatars.find(avId) != mDeferredAvatars.end());
                        std::uint32_t remainingValidCount = 0u;
                        std::uint64_t remainingVerts = 0u;
                        std::uint64_t remainingIndices = 0u;
                        if (deferredOnCommitFrame)
                        {
                            for (const auto& kv : rec.slicesByKey)
                            {
                                if (kv.second &&
                                    !kv.second->consumed &&
                                    kv.second->completed.load(std::memory_order_acquire) &&
                                    kv.second->result.valid)
                                {
                                    ++remainingValidCount;
                                    remainingVerts += static_cast<std::uint64_t>(kv.second->identity.vCount);
                                    remainingIndices += static_cast<std::uint64_t>((kv.second->identity.iCount / 3u) * 3u);
                                }
                            }
                        }
                        if (deferredOnCommitFrame && remainingValidCount > 0u)
                        {
                            // Bug 3D fix: Partial-commit RiggedArena / upload failure MUST NOT discard
                            // already-packed unconsumed slices of this ready batch! Trim only the slices
                            // that already landed in the arena and keep the remainder ready for frame N+1.
                            for (auto sit = rec.slicesByKey.begin(); sit != rec.slicesByKey.end();)
                            {
                                if (!sit->second ||
                                    sit->second->consumed ||
                                    !sit->second->completed.load(std::memory_order_acquire) ||
                                    !sit->second->result.valid)
                                {
                                    sit = rec.slicesByKey.erase(sit);
                                }
                                else
                                {
                                    ++sit;
                                }
                            }
                            batch.totalSlices = remainingValidCount;
                            batch.completedSlices.store(remainingValidCount, std::memory_order_release);
                            batch.estimatedVerts = remainingVerts;
                            batch.estimatedIndices = remainingIndices;
                            batch.commitStarted = false;
                            batch.commitStartedFrame = 0u;
                            batch.commitAdmitted = false;
                            batch.commitAdmittedFrame = 0u;
                            batch.sealed = true;
                            batch.lastSeenFrame = frameNum;
                            auto itTr = mTransitions.find(avId);
                            if (itTr != mTransitions.end() &&
                                itTr->second.cancelEpoch == curEpoch &&
                                itTr->second.arenaGeneration == arenaGeneration)
                            {
                                itTr->second.phase = ImpostorTransitionPhase::PackingOrCommitting;
                                itTr->second.lastSeenFrame = frameNum;
                            }
                            ++it;
                            continue;
                        }

                        // All slices committed cleanly (or commit finished without deferral):
                        // retire batch and end Impostor -> 3D transition.
                        mTransitions.erase(avId);
                        BatchRecord doomed = std::move(it->second);
                        it = mBatches.erase(it);
                        retireBatchRecordOffThreadLockedBatch(std::move(doomed));
                        continue;
                    }

                    // Seal newly opened / appended batches so workers' atomic completion
                    // becomes observable starting on frame N+1.
                    if (!batch.sealed && batch.totalSlices > 0u)
                    {
                        batch.sealed = true;
                    }
                    ++it;
                }

                // Advance Impostor -> 3D transition phases cleanly at frame boundary.
                for (auto itTr = mTransitions.begin(); itTr != mTransitions.end();)
                {
                    const std::uint32_t avId = itTr->first;
                    TransitionRecord& tr = itTr->second;
                    const bool staleTransition =
                        tr.phase == ImpostorTransitionPhase::None ||
                        tr.cancelEpoch != curEpoch ||
                        tr.arenaGeneration != arenaGeneration ||
                        ((frameNum >= tr.lastSeenFrame) && ((frameNum - tr.lastSeenFrame) > kMaxIdleBatchFrames));
                    if (staleTransition)
                    {
                        itTr = mTransitions.erase(itTr);
                        continue;
                    }
                    const bool hasBatchNow = (mBatches.find(avId) != mBatches.end());
                    if (tr.phase == ImpostorTransitionPhase::WakeHold)
                    {
                        tr.phase = hasBatchNow
                            ? ImpostorTransitionPhase::PackingOrCommitting
                            : ImpostorTransitionPhase::PendingDiscovery;
                        ++itTr;
                    }
                    else if (tr.phase == ImpostorTransitionPhase::PendingDiscovery)
                    {
                        if (hasBatchNow)
                        {
                            tr.phase = ImpostorTransitionPhase::PackingOrCommitting;
                            ++itTr;
                        }
                        else
                        {
                            // Discovery frame found zero cold rigged slices -> transition complete!
                            itTr = mTransitions.erase(itTr);
                        }
                    }
                    else if (tr.phase == ImpostorTransitionPhase::PackingOrCommitting)
                    {
                        if (!hasBatchNow)
                        {
                            itTr = mTransitions.erase(itTr);
                        }
                        else
                        {
                            ++itTr;
                        }
                    }
                    else
                    {
                        itTr = mTransitions.erase(itTr);
                    }
                }

                for (auto itBake = mBakeSlices.begin(); itBake != mBakeSlices.end();)
                {
                    const BakeSliceRecord& rec = itBake->second;
                    const bool staleBake =
                        !rec.job ||
                        rec.job->cancelled.load(std::memory_order_acquire) ||
                        rec.cancelEpoch != curEpoch ||
                        rec.arenaGeneration != arenaGeneration ||
                        ((frameNum >= rec.lastSeenFrame) && ((frameNum - rec.lastSeenFrame) > kMaxIdleBatchFrames));
                    if (staleBake)
                    {
                        if (rec.job)
                        {
                            rec.job->cancelled.store(true, std::memory_order_release);
                        }
                        itBake = mBakeSlices.erase(itBake);
                    }
                    else
                    {
                        ++itBake;
                    }
                }

                if (mHasDeferredFrame && mDeferredFrameNum == frameNum)
                {
                    mDeferredAvatars.clear();
                    mHasDeferredFrame = false;
                }
                syncHasAnyActiveLocked();
            }
            catch (...)
            {
            }
        }

        void cancelAllAndAdvanceEpoch() noexcept
        {
            try
            {
                std::deque<SliceWorkItem> droppedItems;
                std::vector<BatchRecord> droppedBatches;
                {
                    std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                    mCancelEpoch.fetch_add(1u, std::memory_order_acq_rel);
                    droppedBatches.reserve(mBatches.size());
                    for (auto& kv : mBatches)
                    {
                        cancelBatchRecordLockedBatch(kv.second);
                        droppedBatches.push_back(std::move(kv.second));
                    }
                    mBatches.clear();
                    mTransitions.clear();
                    syncHasAnyActiveLocked();
                    for (auto& kv : mBakeSlices)
                    {
                        if (kv.second.job)
                        {
                            kv.second.job->cancelled.store(true, std::memory_order_release);
                        }
                    }
                    mBakeSlices.clear();
                    mDeferredAvatars.clear();
                    mHasDeferredFrame = false;

                    std::lock_guard<std::mutex> qlk(mQueueMutex);
                    if (!mShutdown.load(std::memory_order_acquire) && mWorkersStarted && !mWorkers.empty())
                    {
                        for (auto& b : droppedBatches)
                        {
                            mDeferredGarbageBatches.push_back(std::move(b));
                        }
                        droppedBatches.clear();
                        while (!mPendingQueue.empty())
                        {
                            mDeferredGarbageWorkItems.push_back(std::move(mPendingQueue.front()));
                            mPendingQueue.pop_front();
                        }
                        if (!mDeferredGarbageBatches.empty() || !mDeferredGarbageWorkItems.empty())
                        {
                            mQueueCv.notify_all();
                        }
                    }
                    else
                    {
                        droppedItems.swap(mPendingQueue);
                    }
                }
                droppedBatches.clear();
                droppedItems.clear();
            }
            catch (...)
            {
            }
        }

        void shutdown() noexcept
        {
            try
            {
                std::vector<std::thread> workersToJoin;
                std::deque<SliceWorkItem> droppedItems;
                std::deque<BatchRecord> droppedGarbageBatches;
                std::deque<SliceWorkItem> droppedGarbageItems;
                {
                    std::lock_guard<std::recursive_mutex> blk(mBatchMutex);
                    mShutdown.store(true, std::memory_order_seq_cst);
                    mCancelEpoch.fetch_add(1u, std::memory_order_acq_rel);
                    for (auto& kv : mBatches)
                    {
                        cancelBatchRecordLockedBatch(kv.second);
                    }
                    mBatches.clear();
                    mTransitions.clear();
                    syncHasAnyActiveLocked();
                    for (auto& kv : mBakeSlices)
                    {
                        if (kv.second.job)
                        {
                            kv.second.job->cancelled.store(true, std::memory_order_release);
                        }
                    }
                    mBakeSlices.clear();
                    mDeferredAvatars.clear();
                    mHasDeferredFrame = false;

                    std::lock_guard<std::mutex> qlk(mQueueMutex);
                    droppedItems.swap(mPendingQueue);
                    droppedGarbageBatches.swap(mDeferredGarbageBatches);
                    droppedGarbageItems.swap(mDeferredGarbageWorkItems);
                    workersToJoin.swap(mWorkers);
                    mWorkerCount.store(0u, std::memory_order_release);
                }
                mQueueCv.notify_all();
                for (auto& t : workersToJoin)
                {
                    if (t.joinable() && t.get_id() != std::this_thread::get_id())
                    {
                        t.join();
                    }
                }
                droppedGarbageBatches.clear();
                droppedGarbageItems.clear();
                droppedItems.clear();
                if (mSlabPool)
                {
                    mSlabPool->trimAll(true);
                }
            }
            catch (...)
            {
            }
        }
    };

    RiggedAsyncPacker& RiggedAsyncPacker::instance() noexcept
    {
        // Immortal heap singleton with explicit shutdown hook + atexit cleanup so CRT teardown
        // never destroys mutexes while a worker thread is still winding down.
        static RiggedAsyncPacker* const sInstance = []() {
            auto* inst = new RiggedAsyncPacker(0u);
            std::atexit(&shutdownGlobalRiggedAsyncPacker);
            return inst;
        }();
        return *sInstance;
    }

    RiggedAsyncPacker::RiggedAsyncPacker(std::uint32_t requestedWorkers) noexcept
        : mImpl(std::make_unique<Impl>(requestedWorkers))
    {
    }

    RiggedAsyncPacker::~RiggedAsyncPacker() noexcept
    {
        shutdown();
    }

    AsyncSliceAction RiggedAsyncPacker::tryConsumeOrEnqueueSlice(
        std::uint32_t avatarLocalId,
        const RawRiggedSourceView& sourceView,
        std::uint64_t arenaGeneration,
        std::uint32_t frameNum,
        PackedRiggedSliceResult& outResult,
        bool (*canAdmitCommit)(void* ctx, std::uint32_t estVerts, std::uint32_t estIndices) noexcept,
        void* canAdmitCtx,
        bool fallbackSyncOnReadyMismatch) noexcept
    {
        return mImpl
            ? mImpl->tryConsumeOrEnqueueSlice(
                  avatarLocalId,
                  sourceView,
                  arenaGeneration,
                  frameNum,
                  outResult,
                  canAdmitCommit,
                  canAdmitCtx,
                  fallbackSyncOnReadyMismatch)
            : AsyncSliceAction::FallbackSync;
    }

    void RiggedAsyncPacker::beginImpostorTransition(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration,
        std::uint32_t frameNum,
        bool wakeHoldOneFrame) noexcept
    {
        if (mImpl)
        {
            mImpl->beginImpostorTransition(avatarLocalId, arenaGeneration, frameNum, wakeHoldOneFrame);
        }
    }

    ImpostorTransitionPhase RiggedAsyncPacker::transitionPhase(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration,
        std::uint32_t frameNum) noexcept
    {
        return mImpl
            ? mImpl->transitionPhase(avatarLocalId, arenaGeneration, frameNum)
            : ImpostorTransitionPhase::None;
    }

    bool RiggedAsyncPacker::isInImpostorTransition(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration) const noexcept
    {
        return mImpl && mImpl->isInImpostorTransition(avatarLocalId, arenaGeneration);
    }

    bool RiggedAsyncPacker::hasAnyActiveTransitionOrBatch() const noexcept
    {
        return mImpl && mImpl->hasAnyActiveTransitionOrBatch();
    }

    void RiggedAsyncPacker::cancelAvatarTransition(std::uint32_t avatarLocalId) noexcept
    {
        if (mImpl)
        {
            mImpl->cancelAvatarTransition(avatarLocalId);
        }
    }

    bool RiggedAsyncPacker::hasActiveBatch(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration) const noexcept
    {
        return mImpl && mImpl->hasActiveBatch(avatarLocalId, arenaGeneration);
    }

    bool RiggedAsyncPacker::hasPendingBatch(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration,
        std::uint32_t frameNum) noexcept
    {
        return mImpl && mImpl->hasPendingBatch(avatarLocalId, arenaGeneration, frameNum);
    }

    bool RiggedAsyncPacker::isBatchReady(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration) const noexcept
    {
        return mImpl && mImpl->isBatchReady(avatarLocalId, arenaGeneration);
    }

    bool RiggedAsyncPacker::getReadyBatchTotals(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration,
        std::uint32_t& outEstVerts,
        std::uint32_t& outEstIndices) const noexcept
    {
        if (!mImpl)
        {
            outEstVerts = 0u;
            outEstIndices = 0u;
            return false;
        }
        return mImpl->getReadyBatchTotals(avatarLocalId, arenaGeneration, outEstVerts, outEstIndices);
    }

    void RiggedAsyncPacker::markCommitAdmittedForFrame(
        std::uint32_t avatarLocalId,
        std::uint32_t frameNum) noexcept
    {
        if (mImpl)
        {
            mImpl->markCommitAdmittedForFrame(avatarLocalId, frameNum);
        }
    }

    bool RiggedAsyncPacker::isCommitAdmittedForFrame(
        std::uint32_t avatarLocalId,
        std::uint32_t frameNum) const noexcept
    {
        return mImpl && mImpl->isCommitAdmittedForFrame(avatarLocalId, frameNum);
    }

    AsyncSliceAction RiggedAsyncPacker::tryConsumeOrEnqueueBakeSlice(
        std::uint32_t avatarLocalId,
        const RawRiggedSourceView& sourceView,
        std::uint64_t arenaGeneration,
        std::uint32_t frameNum,
        PackedRiggedSliceResult& outResult,
        bool (*canAdmitSlice)(void* ctx, std::uint32_t estVerts, std::uint32_t estIndices) noexcept,
        void* canAdmitCtx) noexcept
    {
        return mImpl
            ? mImpl->tryConsumeOrEnqueueBakeSlice(
                  avatarLocalId,
                  sourceView,
                  arenaGeneration,
                  frameNum,
                  outResult,
                  canAdmitSlice,
                  canAdmitCtx)
            : AsyncSliceAction::FallbackSync;
    }

    bool RiggedAsyncPacker::unconsumeReadySlice(
        std::uint32_t avatarLocalId,
        std::uint64_t sliceKey,
        PackedRiggedSliceResult&& packedSlice) noexcept
    {
        return mImpl && mImpl->unconsumeReadySlice(avatarLocalId, sliceKey, std::move(packedSlice));
    }

    bool RiggedAsyncPacker::wasAvatarDeferredThisFrame(
        std::uint32_t avatarLocalId,
        std::uint32_t frameNum) const noexcept
    {
        return mImpl && mImpl->wasAvatarDeferredThisFrame(avatarLocalId, frameNum);
    }

    void RiggedAsyncPacker::markAvatarDeferredThisFrame(
        std::uint32_t avatarLocalId,
        std::uint32_t frameNum) noexcept
    {
        if (mImpl)
        {
            mImpl->markAvatarDeferredThisFrame(avatarLocalId, frameNum);
        }
    }

    void RiggedAsyncPacker::copyDeferredAvatarsForFrame(
        std::uint32_t frameNum,
        std::vector<std::uint32_t>& outAvatarIds) const noexcept
    {
        if (mImpl)
        {
            mImpl->copyDeferredAvatarsForFrame(frameNum, outAvatarIds);
        }
        else
        {
            outAvatarIds.clear();
        }
    }

    bool RiggedAsyncPacker::tryTakeReadyBatch(
        std::uint32_t avatarLocalId,
        std::uint64_t arenaGeneration,
        std::vector<PackedRiggedSliceResult>& outSlices) noexcept
    {
        return mImpl && mImpl->tryTakeReadyBatch(avatarLocalId, arenaGeneration, outSlices);
    }

    void RiggedAsyncPacker::endFrame(std::uint32_t frameNum, std::uint64_t arenaGeneration) noexcept
    {
        if (mImpl)
        {
            mImpl->endFrame(frameNum, arenaGeneration);
        }
    }

    void RiggedAsyncPacker::cancelAllAndAdvanceEpoch() noexcept
    {
        if (mImpl)
        {
            mImpl->cancelAllAndAdvanceEpoch();
        }
    }

    void RiggedAsyncPacker::shutdown() noexcept
    {
        if (mImpl)
        {
            mImpl->shutdown();
        }
    }

    bool RiggedAsyncPacker::isShutdown() const noexcept
    {
        return !mImpl || mImpl->mShutdown.load(std::memory_order_acquire);
    }

    std::uint64_t RiggedAsyncPacker::cancelEpoch() const noexcept
    {
        return mImpl ? mImpl->mCancelEpoch.load(std::memory_order_acquire) : 0u;
    }

    std::uint32_t RiggedAsyncPacker::workerCount() const noexcept
    {
        return mImpl ? mImpl->mWorkerCount.load(std::memory_order_acquire) : 0u;
    }

    AsyncPackStats RiggedAsyncPacker::stats() const noexcept
    {
        AsyncPackStats out{};
        if (!mImpl)
        {
            return out;
        }
        out.slicesEnqueued = mImpl->mSlicesEnqueued.load(std::memory_order_relaxed);
        out.slicesPackedByWorkers = mImpl->mSlicesPackedByWorkers.load(std::memory_order_relaxed);
        out.slicesCommitted = mImpl->mSlicesCommitted.load(std::memory_order_relaxed);
        out.staleDiscardsAndRequeues = mImpl->mStaleDiscardsAndRequeues.load(std::memory_order_relaxed);
        out.batchesCancelled = mImpl->mBatchesCancelled.load(std::memory_order_relaxed);
        if (mImpl->mSlabPool)
        {
            mImpl->mSlabPool->queryCounters(out.slabPoolHits, out.slabPoolMisses);
        }
        try
        {
            std::lock_guard<std::recursive_mutex> blk(mImpl->mBatchMutex);
            out.activeBatches = static_cast<std::uint64_t>(mImpl->mBatches.size());
        }
        catch (...)
        {
        }
        return out;
    }

    void shutdownGlobalRiggedAsyncPacker() noexcept
    {
        RiggedAsyncPacker::instance().shutdown();
    }
} // namespace firedodo_rigged_async_pack
