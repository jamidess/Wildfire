// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_csm_indirect_internal.h
 * @brief GPU-driven ExecuteIndirect pipeline for Pass_ShadowCSM (Wave C, Rank 2).
 *
 * Internal header (excluded from FIREDODO_VIEWER_HEADER_ABI_ID per scripts/firedodo_source_id.py).
 * Keeps all 3-stage CSM indirect compute pipeline state, 32-bucket layout, O(1) static shadow cache
 * version-key logic, and CPU reference classification isolated from firedodo_d3d12_cutover_core.cpp.
 */

#ifndef FIREDODO_D3D12_CSM_INDIRECT_INTERNAL_H
#define FIREDODO_D3D12_CSM_INDIRECT_INTERNAL_H

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

struct ID3D12CommandSignature;
struct ID3D12DescriptorHeap;
struct ID3D12Device;
struct ID3D12GraphicsCommandList;
struct ID3D12PipelineState;
struct ID3D12Resource;
struct ID3D12RootSignature;
struct D3D12_VERTEX_BUFFER_VIEW;
struct D3D12_INDEX_BUFFER_VIEW;

namespace firedodo_d3d12_csm_indirect
{
    static constexpr std::uint32_t kCsmCascadeCount     = 4u;
    static constexpr std::uint32_t kCsmPsoCount         = 2u; // 0 = Opaque, 1 = AlphaMask
    static constexpr std::uint32_t kCsmLaneCount        = 4u; // 0..3: StaticBaked, StaticEffectiveDynamic, DynamicArena, GpuSkinnedArena
    static constexpr std::uint32_t kCsmBucketCount      = kCsmCascadeCount * kCsmPsoCount * kCsmLaneCount; // 32u
    static constexpr std::uint32_t kCsmClassifyGroupSize = 64u;
    static constexpr std::uint32_t kCsmIndirectCmdBytes = 24u; // sizeof(FiredodoGpuIndirectDrawCmd)
    static constexpr std::uint32_t kCsmBucketMetaBytes  = 16u; // uint4 per bucket
    static constexpr std::uint32_t kCsmCountsBufferBytes = 256u; // 32 uints (128B) padded to 256B
    static constexpr std::uint32_t kCsmBucketMetaBufferBytes = kCsmBucketCount * kCsmBucketMetaBytes; // 512B

    // Must match firedodo_d3d12_cutover::kCullFlagShadow* in firedodo_d3d12_cutover_internal.h (bits 7..15).
    static constexpr std::uint32_t kCullFlagShadowEligible         = (1u << 7u);
    static constexpr std::uint32_t kCullFlagShadowAlphaMask        = (1u << 8u);
    static constexpr std::uint32_t kCullFlagShadowEffectiveDynamic = (1u << 9u);
    static constexpr std::uint32_t kCullFlagShadowRigged           = (1u << 10u);
    static constexpr std::uint32_t kCullFlagShadowSelfOrNear3D     = (1u << 11u);
    static constexpr std::uint32_t kCullFlagShadowHasLocalCenter   = (1u << 12u);
    static constexpr std::uint32_t kCullFlagShadowHasFiniteBounds  = (1u << 13u);
    static constexpr std::uint32_t kCullFlagShadowArenaShift       = 14u;
    static constexpr std::uint32_t kCullFlagShadowArenaMask        = (3u << 14u);
    static constexpr std::uint32_t kCullFlagShadowAllBitsMask      =
        kCullFlagShadowEligible |
        kCullFlagShadowAlphaMask |
        kCullFlagShadowEffectiveDynamic |
        kCullFlagShadowRigged |
        kCullFlagShadowSelfOrNear3D |
        kCullFlagShadowHasLocalCenter |
        kCullFlagShadowHasFiniteBounds |
        kCullFlagShadowArenaMask;
    static_assert((kCullFlagShadowAllBitsMask & 0x7Fu) == 0u,
        "CSM shadow cullFlags bits must not collide with bits 0..6");
    // Bits 17..20: the cascades whose stored map was drawn without this still caster. They draw it on top.
    static constexpr std::uint32_t kCullFlagShadowMapsWithoutShift = 17u;
    static constexpr std::uint32_t kCullFlagShadowMapsWithoutMask  = (0x0Fu << kCullFlagShadowMapsWithoutShift);

    // Drawing this many casters on top of a stored map in every frame costs more than redrawing the map.
    static constexpr std::uint32_t kLateCastersWorthARedraw = 64u;

    // 1-byte per-draw candidate summary stored in sDrawCsmCascadeMask[di] during GPU CSM indirect frames.
    static constexpr std::uint8_t kCsmCandEligible         = (1u << 0u);
    static constexpr std::uint8_t kCsmCandAlphaMask        = (1u << 1u);
    static constexpr std::uint8_t kCsmCandEffectiveDynamic = (1u << 2u);
    static constexpr std::uint8_t kCsmCandRigged           = (1u << 3u);
    static constexpr std::uint8_t kCsmCandSelfOrNear3D     = (1u << 4u);

    enum class CsmBucketLane : std::uint32_t
    {
        StaticBaked            = 0u, // StaticArena, !effectiveDynamic (Pass_ShadowCSM_StaticSlice)
        StaticEffectiveDynamic = 1u, // StaticArena,  effectiveDynamic (moving sculpt / attachment overlay)
        DynamicArena           = 2u, // DynamicArena overlay
        GpuSkinnedArena        = 3u, // GpuSkinnedArena overlay
    };

    constexpr std::uint32_t csmBucketIndex(
        std::uint32_t lane,
        std::uint32_t cascadeIndex,
        std::uint32_t psoKind) noexcept
    {
        return (lane * 8u) + (cascadeIndex * 2u) + psoKind;
    }

    constexpr std::uint32_t packShadowArenaCullFlag(std::uint32_t arenaMode) noexcept
    {
        return (arenaMode & 3u) << kCullFlagShadowArenaShift;
    }

    constexpr std::uint32_t unpackShadowArenaCullFlag(std::uint32_t cullFlags) noexcept
    {
        return (cullFlags >> kCullFlagShadowArenaShift) & 3u;
    }

    constexpr std::uint32_t resolveCsmLane(std::uint32_t actualArena, bool isEffectiveDynamic) noexcept
    {
        if (actualArena == 2u) return static_cast<std::uint32_t>(CsmBucketLane::GpuSkinnedArena);
        if (actualArena == 0u) return static_cast<std::uint32_t>(CsmBucketLane::DynamicArena);
        return isEffectiveDynamic
            ? static_cast<std::uint32_t>(CsmBucketLane::StaticEffectiveDynamic)
            : static_cast<std::uint32_t>(CsmBucketLane::StaticBaked);
    }

    // Opt-out killswitch env var FIREDODO_D3D12_GPU_CSM_INDIRECT=0 (default ON when bindless indirect is active).
    bool isGpuCsmIndirectEnabled(
        bool staticCsmIndirectEnabled,
        bool profileLegacyStaticCsmIndirect) noexcept;

    // 512-byte (256B-aligned) constant buffer layout matching HLSL cbuffer CsmClassifyCB : register(b0).
    struct alignas(256) CsmClassifyCbCpu
    {
        float         csmViewProj[4][16]{};      // 256 bytes: 4 cascades x 4 row-major float4 rows
        float         csmProjScales[4]{};        //  16 bytes: sqrt(cm[0]^2 + cm[1]^2 + cm[2]^2)
        float         minCasterDims[4]{};        //  16 bytes: {0.08,0.20,0.50,1.00} normal vs {0.18,0.30,1.00,1.50} denseClub
        float         outerInvShadowProjScale = 0.0f;
        std::uint32_t drawCount = 0u;
        std::uint32_t maxDrawsPerBucket = 256u;
        std::uint32_t flags = 0u;                // bit0=denseClub, bit1=staticReady, bit2=dynReady, bit3=skinnedReady, bit4=allowAlphaMask
        std::uint32_t activeStaticCascadeMask = 0u;
        std::uint32_t activeDynamicCascadeMask = 0u;
        std::uint32_t numGroups = 0u;
        std::uint32_t pad0 = 0u;
        std::uint32_t padTail[48]{};
    };
    static_assert(sizeof(CsmClassifyCbCpu) == 512u, "CsmClassifyCbCpu must be 512B (256B CBV aligned)");

    // Binary-identical mirror of FiredodoGpuCullBounds (64B) for standalone CPU testing and packing.
    struct alignas(16) CsmCullBoundsView
    {
        float         minCamRel[3]{};
        std::uint32_t indexCount = 0u;
        float         maxCamRel[3]{};
        std::uint32_t firstIndex = 0u;
        float         prevDeltaCamRel[3]{};
        float         prevExtentPad = 0.0f;
        std::int32_t  baseVertex = 0;
        std::uint32_t drawPacketIdx = 0u;
        std::uint32_t packedBuckets = 0u;
        std::uint32_t cullFlags = 0u;
    };
    static_assert(sizeof(CsmCullBoundsView) == 64u, "CsmCullBoundsView must match FiredodoGpuCullBounds (64B)");

    // Populate shadow cullFlags bits (7..15, 17..20) and shadow bounds on a 64B FiredodoGpuCullBounds entry.
    // Preserves bits 0..6 and existing main-view bounds untouched when hasExistingMainViewBounds == true.
    // mapsWithout: one bit per cascade whose stored map was drawn without this caster.
    void populateShadowCullBoundsEntry(
        CsmCullBoundsView& inoutBounds,
        std::uint32_t drawPacketIdx,
        std::uint32_t indexCount,
        std::uint32_t firstIndex,
        std::int32_t baseVertex,
        const float worldMatrixCamRel[16],
        const float localCenter[3],
        const float worldHalfExtents[3],
        const float riggedSortAnchorCamRel[3],
        bool hasLocalCenter,
        bool hasRiggedSortAnchor,
        bool useStaticArena,
        std::uint32_t actualArenaMode,
        std::uint8_t candFlags,
        bool hasExistingMainViewBounds,
        std::uint8_t mapsWithout = 0u) noexcept;

    // Exact CPU reference mirror of HLSL classifyCsmDrawBuckets (for unit tests & math parity checks).
    std::uint32_t classifyCsmDrawBucketsReference(
        const CsmCullBoundsView& bounds,
        const CsmClassifyCbCpu& cb) noexcept;

    // Fill CsmClassifyCbCpu fields (including exact minCasterDims normal vs denseClub & proj scales).
    void fillCsmClassifyCb(
        CsmClassifyCbCpu& outCb,
        const std::array<std::array<float, 16>, 4>& csmViewProj,
        std::uint32_t drawCount,
        std::uint32_t maxDrawsPerBucket,
        bool denseClubShadowScene,
        bool staticBuffersReady,
        bool dynamicBuffersReady,
        bool gpuSkinnedBuffersReady,
        bool allowAlphaMaskPso,
        std::uint32_t activeStaticCascadeMask,
        std::uint32_t activeDynamicCascadeMask) noexcept;

    // O(1) static shadow caster candidate digest accumulated cheaply during draw classification.
    struct CsmStaticCandidateDigest
    {
        std::uint32_t staticBakedOpaqueCount = 0u;
        std::uint32_t staticBakedMaskedCount = 0u;
        std::uint32_t movedStaticCount = 0u;
        std::uint64_t staticSetSum = 0u;
        std::uint64_t staticSetXor = 0u;
        std::uint64_t movedStaticSum = 0u;
        std::uint64_t movedStaticXor = 0u;
        // Still casters that a stored map lacks. They are counted as still ones above, and again in the
        // StaticEffectiveDynamic lane below, because the cascade draws them on top of its stored map.
        std::uint32_t lateStaticCount = 0u;
        std::uint32_t lanePsoCounts[8]{}; // [lane * 2 + psoKind]

        // Wave D Track 3: Per-cascade static digests and tight per-bucket candidate upper bounds.
        // Populated when classifyDrawFastForGpuCsm / accumulateCsmCandidateDigest receives cascade masks.
        bool          hasPerCascadeStats = false;
        std::uint32_t cascadeStaticBakedOpaqueCount[kCsmCascadeCount]{};
        std::uint32_t cascadeStaticBakedMaskedCount[kCsmCascadeCount]{};
        std::uint32_t cascadeMovedStaticCount[kCsmCascadeCount]{};
        std::uint32_t cascadeLateStaticCount[kCsmCascadeCount]{};
        std::uint64_t cascadeStaticSetSum[kCsmCascadeCount]{};
        std::uint64_t cascadeStaticSetXor[kCsmCascadeCount]{};
        std::uint64_t cascadeMovedStaticSum[kCsmCascadeCount]{};
        std::uint64_t cascadeMovedStaticXor[kCsmCascadeCount]{};
        std::uint32_t lanePsoCascadeCounts[kCsmBucketCount]{}; // indexed by csmBucketIndex(lane, ci, psoKind)

        void clear() noexcept
        {
            staticBakedOpaqueCount = 0u;
            staticBakedMaskedCount = 0u;
            movedStaticCount = 0u;
            staticSetSum = 0u;
            staticSetXor = 0u;
            movedStaticSum = 0u;
            movedStaticXor = 0u;
            lateStaticCount = 0u;
            for (std::uint32_t i = 0u; i < 8u; ++i) lanePsoCounts[i] = 0u;
            hasPerCascadeStats = false;
            for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
            {
                cascadeStaticBakedOpaqueCount[ci] = 0u;
                cascadeStaticBakedMaskedCount[ci] = 0u;
                cascadeMovedStaticCount[ci] = 0u;
                cascadeLateStaticCount[ci] = 0u;
                cascadeStaticSetSum[ci] = 0u;
                cascadeStaticSetXor[ci] = 0u;
                cascadeMovedStaticSum[ci] = 0u;
                cascadeMovedStaticXor[ci] = 0u;
            }
            for (std::uint32_t b = 0u; b < kCsmBucketCount; ++b) lanePsoCascadeCounts[b] = 0u;
        }

        std::uint32_t dynamicOverlayCount() const noexcept
        {
            return lanePsoCounts[2] + lanePsoCounts[3] + lanePsoCounts[4] +
                lanePsoCounts[5] + lanePsoCounts[6] + lanePsoCounts[7];
        }

        std::uint32_t maxSingleBucketCandidates() const noexcept
        {
            std::uint32_t m = 1u;
            if (hasPerCascadeStats)
            {
                for (std::uint32_t b = 0u; b < kCsmBucketCount; ++b)
                {
                    if (lanePsoCascadeCounts[b] > m) m = lanePsoCascadeCounts[b];
                }
                return m;
            }
            for (std::uint32_t i = 0u; i < 8u; ++i) if (lanePsoCounts[i] > m) m = lanePsoCounts[i];
            return m;
        }

        std::uint8_t computeDynamicOverlayCascadeMask(bool denseClub) const noexcept
        {
            if (hasPerCascadeStats)
            {
                std::uint8_t mask = 0u;
                for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
                {
                    const std::uint32_t dynInCi =
                        lanePsoCascadeCounts[csmBucketIndex(1u, ci, 0u)] +
                        lanePsoCascadeCounts[csmBucketIndex(1u, ci, 1u)] +
                        lanePsoCascadeCounts[csmBucketIndex(2u, ci, 0u)] +
                        lanePsoCascadeCounts[csmBucketIndex(2u, ci, 1u)] +
                        lanePsoCascadeCounts[csmBucketIndex(3u, ci, 0u)] +
                        lanePsoCascadeCounts[csmBucketIndex(3u, ci, 1u)];
                    if (dynInCi > 0u)
                    {
                        mask |= static_cast<std::uint8_t>(1u << ci);
                    }
                }
                return mask;
            }
            if ((lanePsoCounts[2] + lanePsoCounts[3] + lanePsoCounts[4] + lanePsoCounts[5]) > 0u) return 0x0Fu;
            if ((lanePsoCounts[6] + lanePsoCounts[7]) > 0u) return denseClub ? 0x01u : 0x03u;
            return 0u;
        }
    };

    // Conservative strict-superset cascade mask estimator matching CS_CsmClassify (zero false negatives).
    // Uses L1 boundRad upper bound (hx + hy + hz + 1.5f >= sqrt(hx^2+hy^2+hz^2) + 1.5f) + 1.08f clip margin.
    std::uint8_t computeConservativeCsmCascadeMask(
        const float worldMatrixCamRel[16],
        const float localCenter[3],
        const float worldHalfExtents[3],
        const float riggedSortAnchorCamRel[3],
        bool hasLocalCenter,
        bool hasRiggedSortAnchor,
        bool useStaticArena,
        std::uint32_t actualArenaMode,
        bool isAlphaMask,
        bool isEffectiveDynamic,
        bool isRigged,
        bool isSelfOrNear3D,
        const std::array<std::array<float, 16>, kCsmCascadeCount>& csmViewProj,
        const std::array<float, kCsmCascadeCount>& csmProjScales,
        bool denseClub,
        float preCx,
        float preCy,
        float preCz,
        bool hasPreCenter) noexcept;

    template <typename BoundsT, typename DrawT>
    inline void populateShadowCullBoundsFromDraw(
        BoundsT& inoutBounds,
        std::uint32_t drawPacketIdx,
        const DrawT& draw,
        std::uint32_t actualArenaMode,
        std::uint8_t candFlags,
        bool hasExistingMainViewBounds,
        std::uint8_t mapsWithout = 0u) noexcept
    {
        static_assert(sizeof(BoundsT) == sizeof(CsmCullBoundsView), "BoundsT must be 64B FiredodoGpuCullBounds");
        populateShadowCullBoundsEntry(
            reinterpret_cast<CsmCullBoundsView&>(inoutBounds),
            drawPacketIdx, draw.indexCount, draw.firstIndex, draw.baseVertex,
            &draw.worldMatrixCamRel[0], &draw.localCenter[0],
            &draw.worldHalfExtents[0], &draw.riggedSortAnchorCamRel[0],
            draw.hasLocalCenter, draw.hasRiggedSortAnchor, draw.useStaticArena,
            actualArenaMode, candFlags, hasExistingMainViewBounds, mapsWithout);
    }

    inline std::uint32_t canonicalFloatBits(float f) noexcept
    {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &f, sizeof(bits));
        return (bits == 0x80000000u) ? 0u : bits;
    }

    inline float computeCsmShadowMaskCutoff(
        std::uint8_t pipelineKind,
        std::uint32_t materialFlags,
        float texCoordScaleBias2) noexcept
    {
        if (pipelineKind == 2u)
        {
            if ((materialFlags & 128u) != 0u)
            {
                return (texCoordScaleBias2 > 0.55f) ? texCoordScaleBias2 : 0.55f;
            }
            return (texCoordScaleBias2 > 0.01f) ? texCoordScaleBias2 : 0.35f;
        }
        return texCoordScaleBias2;
    }

    inline std::uint64_t mixIdentityKey64(
        std::uint64_t dxrSliceRevision,
        std::uint32_t firstIndex,
        std::uint32_t indexCount,
        std::int32_t baseVertex) noexcept
    {
        std::uint64_t k = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(baseVertex)) << 32u) | firstIndex;
        k ^= (dxrSliceRevision * 0x9E3779B97F4A7C15ull) ^ (static_cast<std::uint64_t>(indexCount) << 17u);
        k += 0x9E3779B97F4A7C15ull;
        k = (k ^ (k >> 30u)) * 0xBF58476D1CE4E5B9ull;
        return k ^ (k >> 31u);
    }

    inline std::uint64_t mixStaticBakedKey64(
        std::uint64_t dxrSliceRevision,
        std::uint32_t firstIndex,
        std::uint32_t indexCount,
        std::int32_t baseVertex,
        std::uint64_t staticWorldTransformHash,
        bool isAlphaMask,
        std::uint32_t textureSlot,
        float baseColorAlpha,
        float shadowMaskCutoff,
        std::uint32_t pbrAuthoredMaskBits,
        std::uint8_t ditherCoverage255) noexcept
    {
        std::uint64_t k = mixIdentityKey64(dxrSliceRevision, firstIndex, indexCount, baseVertex);
        k ^= staticWorldTransformHash + 0x9E3779B97F4A7C15ull + (k << 6u) + (k >> 2u);
        if (isAlphaMask)
        {
            const std::uint64_t maskMatA =
                (static_cast<std::uint64_t>(textureSlot) << 32u) |
                static_cast<std::uint64_t>(canonicalFloatBits(baseColorAlpha));
            const std::uint64_t maskMatB =
                (static_cast<std::uint64_t>(canonicalFloatBits(shadowMaskCutoff)) << 32u) |
                static_cast<std::uint64_t>((pbrAuthoredMaskBits & 0x00FFFFFFu) | (static_cast<std::uint32_t>(ditherCoverage255) << 24u));
            k ^= maskMatA + 0x517CC1B727220A95ull + (k << 6u) + (k >> 2u);
            k ^= maskMatB + 0x94D049BB133111EBull + (k << 6u) + (k >> 2u);
        }
        k += 0x9E3779B97F4A7C15ull;
        k = (k ^ (k >> 30u)) * 0xBF58476D1CE4E5B9ull;
        k = (k ^ (k >> 27u)) * 0x94D049BB133111EBull;
        return k ^ (k >> 31u);
    }

    inline void accumulateCsmCandidateDigest(
        CsmStaticCandidateDigest& dst,
        std::uint32_t actualArena,
        bool isAlphaMask,
        bool isEffectiveDynamic,
        std::uint64_t dxrSliceRevision,
        std::uint32_t firstIndex,
        std::uint32_t indexCount,
        std::int32_t baseVertex,
        std::uint64_t staticWorldTransformHash = 0u,
        std::uint32_t textureSlot = 0u,
        float baseColorAlpha = 1.0f,
        float shadowMaskCutoff = 0.0f,
        std::uint32_t pbrAuthoredMaskBits = 0u,
        std::uint8_t ditherCoverage255 = 0u,
        std::uint8_t cascadeMask = 0x0Fu,
        bool trackPerCascade = false,
        std::uint8_t mapsWithout = 0u) noexcept
    {
        const std::uint32_t lane = resolveCsmLane(actualArena, isEffectiveDynamic);
        const std::uint32_t psoKind = isAlphaMask ? 1u : 0u;
        ++dst.lanePsoCounts[(lane * 2u) + psoKind];

        if (trackPerCascade)
        {
            dst.hasPerCascadeStats = true;
            for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
            {
                if ((cascadeMask & static_cast<std::uint8_t>(1u << ci)) != 0u)
                {
                    ++dst.lanePsoCascadeCounts[csmBucketIndex(lane, ci, psoKind)];
                }
            }
        }

        const std::uint32_t lateCascades = static_cast<std::uint32_t>(mapsWithout & cascadeMask) & 0x0Fu;
        if (lane == static_cast<std::uint32_t>(CsmBucketLane::StaticBaked) && lateCascades != 0u)
        {
            constexpr std::uint32_t onTopLane = static_cast<std::uint32_t>(CsmBucketLane::StaticEffectiveDynamic);
            ++dst.lateStaticCount;
            ++dst.lanePsoCounts[(onTopLane * 2u) + psoKind];
            if (trackPerCascade)
            {
                for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
                {
                    if ((lateCascades & (1u << ci)) == 0u) continue;
                    ++dst.cascadeLateStaticCount[ci];
                    ++dst.lanePsoCascadeCounts[csmBucketIndex(onTopLane, ci, psoKind)];
                }
            }
        }

        if (actualArena == 1u)
        {
            if (!isEffectiveDynamic)
            {
                const std::uint64_t bakedKey = mixStaticBakedKey64(
                    dxrSliceRevision, firstIndex, indexCount, baseVertex, staticWorldTransformHash,
                    isAlphaMask, textureSlot, baseColorAlpha, shadowMaskCutoff,
                    pbrAuthoredMaskBits, ditherCoverage255);
                if (isAlphaMask) ++dst.staticBakedMaskedCount;
                else ++dst.staticBakedOpaqueCount;
                dst.staticSetSum += bakedKey;
                dst.staticSetXor ^= bakedKey;
                if (trackPerCascade)
                {
                    for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
                    {
                        if ((cascadeMask & static_cast<std::uint8_t>(1u << ci)) == 0u) continue;
                        if (isAlphaMask) ++dst.cascadeStaticBakedMaskedCount[ci];
                        else ++dst.cascadeStaticBakedOpaqueCount[ci];
                        dst.cascadeStaticSetSum[ci] += bakedKey;
                        dst.cascadeStaticSetXor[ci] ^= bakedKey;
                    }
                }
            }
            else
            {
                // Intentionally identity-only (no transform hash!) so a continuously moving
                // static-arena sculpt keeps movedStaticCasterMask constant after Frame 1
                // (moving_sculpt_shadow contract: 0 rebake churn on Frames 2..11).
                const std::uint64_t idKey = mixIdentityKey64(dxrSliceRevision, firstIndex, indexCount, baseVertex);
                ++dst.movedStaticCount;
                dst.movedStaticSum += idKey;
                dst.movedStaticXor ^= idKey;
                if (trackPerCascade)
                {
                    for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
                    {
                        if ((cascadeMask & static_cast<std::uint8_t>(1u << ci)) == 0u) continue;
                        ++dst.cascadeMovedStaticCount[ci];
                        dst.cascadeMovedStaticSum[ci] += idKey;
                        dst.cascadeMovedStaticXor[ci] ^= idKey;
                    }
                }
            }
        }
    }

    // Pack 1-byte shadow candidate flags and update digest for GPU CSM indirect path.
    inline std::uint8_t recordFastShadowCandidate(
        CsmStaticCandidateDigest& digest,
        std::uint32_t drawArenaMode,
        bool isAlphaMask,
        bool isEffectiveDynamic,
        bool isRigged,
        bool isSelfOrNear3D,
        std::uint64_t dxrSliceRevision,
        std::uint32_t firstIndex,
        std::uint32_t indexCount,
        std::int32_t baseVertex,
        std::uint64_t staticWorldTransformHash = 0u,
        std::uint32_t textureSlot = 0u,
        float baseColorAlpha = 1.0f,
        float shadowMaskCutoff = 0.0f,
        std::uint32_t pbrAuthoredMaskBits = 0u,
        std::uint8_t ditherCoverage255 = 0u,
        std::uint8_t cascadeMask = 0x0Fu,
        bool trackPerCascade = false,
        std::uint8_t mapsWithout = 0u) noexcept
    {
        std::uint8_t cand = kCsmCandEligible;
        if (isAlphaMask) cand |= kCsmCandAlphaMask;
        if (isEffectiveDynamic) cand |= kCsmCandEffectiveDynamic;
        if (isRigged) cand |= kCsmCandRigged;
        if (isSelfOrNear3D) cand |= kCsmCandSelfOrNear3D;
        accumulateCsmCandidateDigest(
            digest, drawArenaMode, isAlphaMask, isEffectiveDynamic, dxrSliceRevision, firstIndex, indexCount, baseVertex,
            staticWorldTransformHash, textureSlot, baseColorAlpha, shadowMaskCutoff,
            pbrAuthoredMaskBits, ditherCoverage255, cascadeMask, trackPerCascade, mapsWithout);
        return cand;
    }

    inline void mergeCsmCandidateDigest(
        CsmStaticCandidateDigest& dst,
        const CsmStaticCandidateDigest& src) noexcept
    {
        dst.staticBakedOpaqueCount += src.staticBakedOpaqueCount;
        dst.staticBakedMaskedCount += src.staticBakedMaskedCount;
        dst.movedStaticCount += src.movedStaticCount;
        dst.staticSetSum += src.staticSetSum;
        dst.staticSetXor ^= src.staticSetXor;
        dst.movedStaticSum += src.movedStaticSum;
        dst.movedStaticXor ^= src.movedStaticXor;
        dst.lateStaticCount += src.lateStaticCount;
        for (std::uint32_t i = 0u; i < 8u; ++i)
        {
            dst.lanePsoCounts[i] += src.lanePsoCounts[i];
        }
        if (src.hasPerCascadeStats)
        {
            dst.hasPerCascadeStats = true;
            for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
            {
                dst.cascadeStaticBakedOpaqueCount[ci] += src.cascadeStaticBakedOpaqueCount[ci];
                dst.cascadeStaticBakedMaskedCount[ci] += src.cascadeStaticBakedMaskedCount[ci];
                dst.cascadeMovedStaticCount[ci] += src.cascadeMovedStaticCount[ci];
                dst.cascadeLateStaticCount[ci] += src.cascadeLateStaticCount[ci];
                dst.cascadeStaticSetSum[ci] += src.cascadeStaticSetSum[ci];
                dst.cascadeStaticSetXor[ci] ^= src.cascadeStaticSetXor[ci];
                dst.cascadeMovedStaticSum[ci] += src.cascadeMovedStaticSum[ci];
                dst.cascadeMovedStaticXor[ci] ^= src.cascadeMovedStaticXor[ci];
            }
            for (std::uint32_t b = 0u; b < kCsmBucketCount; ++b)
            {
                dst.lanePsoCascadeCounts[b] += src.lanePsoCascadeCounts[b];
            }
        }
    }

    std::uint64_t computeMovedStaticCasterMask(const CsmStaticCandidateDigest& digest) noexcept;
    std::uint64_t computeStaticSetDigest(const CsmStaticCandidateDigest& digest) noexcept;
    std::uint64_t computeCascadeMovedStaticCasterMask(const CsmStaticCandidateDigest& digest, std::uint32_t ci) noexcept;
    std::uint64_t computeCascadeStaticSetDigest(const CsmStaticCandidateDigest& digest, std::uint32_t ci) noexcept;

    // O(1) sStaticShadowCache version key:
    // (sStaticArenaGeneration, staticDrawCount, sunDirQuantized, csmTexelSnappedOrigin[ci],
    //  movedStaticCasterMask, staticSetDigest) + masked texture epoch & pipeline flags.
    // Deliberately excludes global staticArenaContentRevision so unrelated non-caster StaticArena
    // uploads (e.g. terrain patches on camera pan/yaw) never invalidate cached static shadow cascades;
    // real per-caster in-place geometry updates are tracked via per-caster draw.dxrSliceRevision.
    struct CsmStaticCacheVersionKey
    {
        std::uint64_t staticArenaGeneration = 0u;
        std::uint32_t staticDrawCount = 0u;
        std::uint32_t staticMaskedDrawCount = 0u;
        std::array<std::int32_t, 3> sunDirQuantized{{0, 0, 0}};
        std::array<std::int64_t, 3> csmTexelSnappedOrigin{{0, 0, 0}};
        std::uint64_t movedStaticCasterMask = 0u;
        std::uint64_t staticSetDigest = 0u;
        std::uint64_t maskedTexReadyEpoch = 0u;
        bool          rtxReplaceShadowsActive = false;
        bool          pbrAuthoredMask = false;

        bool operator==(const CsmStaticCacheVersionKey& o) const noexcept
        {
            return staticArenaGeneration == o.staticArenaGeneration &&
                staticDrawCount == o.staticDrawCount &&
                staticMaskedDrawCount == o.staticMaskedDrawCount &&
                sunDirQuantized == o.sunDirQuantized &&
                csmTexelSnappedOrigin == o.csmTexelSnappedOrigin &&
                movedStaticCasterMask == o.movedStaticCasterMask &&
                staticSetDigest == o.staticSetDigest &&
                maskedTexReadyEpoch == o.maskedTexReadyEpoch &&
                rtxReplaceShadowsActive == o.rtxReplaceShadowsActive &&
                pbrAuthoredMask == o.pbrAuthoredMask;
        }
        bool operator!=(const CsmStaticCacheVersionKey& o) const noexcept { return !(*this == o); }
    };

    std::array<std::int64_t, 3> quantizeCsmTexelSnappedOrigin(
        double anchorLightX,
        double anchorLightY,
        double anchorLightZ) noexcept;

    std::uint64_t computeStaticCacheVersionHash(const CsmStaticCacheVersionKey& key) noexcept;

    struct CsmStaticCacheSliceCheckInput
    {
        bool valid = false;
        bool hasWorldAnchor = false;
        bool rtxReplaceShadowsActive = false;
        std::array<std::int32_t, 3> quantizedSunDir{{0, 0, 0}};
        std::array<float, 16> cachedViewProj{};
        std::uint64_t staticArenaUploadedGen = 0u;
        std::uint64_t storedVersionHash = 0u;
        std::uint64_t storedMaskedTexEpoch = 0u;
        std::uint32_t storedOpaqueCount = 0u;
        std::uint32_t storedMaskedCount = 0u;
        std::uint64_t lastBakeFrame = 0u;
        double anchorLightX = 0.0;
        double anchorLightY = 0.0;
        double anchorLightZ = 0.0;
    };

    struct CsmStaticCacheEvalResult
    {
        std::array<bool, kCsmCascadeCount> sliceCacheHit{};
        std::array<bool, kCsmCascadeCount> pendingSliceCommit{};
        std::array<std::uint32_t, kCsmCascadeCount> missCascades{};
        std::uint32_t numCacheMissSlices = 0u;
        std::uint32_t sliceHitMask = 0u;
        std::uint8_t  deferredInitClearMask = 0u;
        std::array<std::uint64_t, kCsmCascadeCount> cascadeVersionHashes{};
        std::array<std::uint64_t, kCsmCascadeCount> cascadeMaskedTexEpochs{};
    };

    CsmStaticCacheEvalResult evaluateStaticShadowCacheO1(
        const std::array<CsmStaticCacheSliceCheckInput, kCsmCascadeCount>& prevSlices,
        const std::array<std::array<float, 16>, kCsmCascadeCount>& curViewProj,
        const std::array<std::int32_t, 3>& curQuantizedSunDir,
        std::uint64_t curStaticArenaGen,
        const CsmStaticCandidateDigest& digest,
        std::uint64_t curMaskedTexReadyEpoch,
        std::uint64_t curFrameSerial,
        std::uint8_t clearedInitMask,
        bool sharedCacheResourceMatches,
        bool rtxReplaceShadowsActive,
        bool pbrAuthoredMask) noexcept;

    template <typename SliceMetaArrayT>
    inline CsmStaticCacheEvalResult evaluateStaticShadowCacheFromMetas(
        const SliceMetaArrayT& prevMetas,
        const std::array<std::array<float, 16>, kCsmCascadeCount>& curViewProj,
        const std::array<std::int32_t, 3>& curQuantizedSunDir,
        std::uint64_t curStaticArenaGen,
        const CsmStaticCandidateDigest& digest,
        std::uint64_t worldTexUploadEpoch,
        std::uint64_t curFrameSerial,
        std::uint8_t clearedInitMask,
        bool sharedCacheResourceMatches,
        bool rtxReplaceShadowsActive,
        bool pbrAuthoredMask) noexcept
    {
        std::array<CsmStaticCacheSliceCheckInput, kCsmCascadeCount> prevIn{};
        for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
        {
            const auto& sm = prevMetas[ci];
            prevIn[ci] = {
                sm.valid, sm.hasWorldAnchor, sm.rtxReplaceShadowsActive, sm.quantizedSunDir,
                sm.cachedViewProj, sm.staticArenaUploadedGen, sm.castersHash, sm.maskedTexReadyHash,
                sm.opaqueCasterCount, sm.maskedCasterCount, sm.lastBakeFrame,
                sm.anchorLightX, sm.anchorLightY, sm.anchorLightZ};
        }
        const std::uint64_t curMaskedEpoch = (digest.staticBakedMaskedCount > 0u)
            ? ((worldTexUploadEpoch << 20u) | (digest.staticBakedMaskedCount & 0xFFFFFu))
            : 0u;
        return evaluateStaticShadowCacheO1(
            prevIn, curViewProj, curQuantizedSunDir, curStaticArenaGen,
            digest, curMaskedEpoch, curFrameSerial, clearedInitMask,
            sharedCacheResourceMatches, rtxReplaceShadowsActive, pbrAuthoredMask);
    }

    using CsmShaderCompileFn = bool (*)(
        ID3D12Device* dev,
        const char* cacheTag,
        const char* hlslSrc,
        std::size_t hlslLen,
        const char* entryPoint,
        const char* targetProfile,
        void* userCtx,
        std::uint8_t** outBytesPtr,
        std::size_t* outBytesLen) noexcept;

    using CsmDeferredReleaseFn = void (*)(void* ctx, ID3D12Resource* res, std::uint64_t approxBytes) noexcept;

    struct CsmIndirectDispatchInput
    {
        ID3D12Device* dev = nullptr;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        ID3D12Resource* gpuCullBoundsDefault = nullptr; // must be in NON_PIXEL_SHADER_RESOURCE
        ID3D12DescriptorHeap* unifiedSrvHeap = nullptr; // unified st.directPresentSrvHeap
        std::uint32_t unifiedSrvFrameStride = 32768u;
        std::uint32_t unifiedSrvBaseOffset = 24746u;
        std::uint32_t frameSlot = 0u;                   // 0..2
        std::uint32_t drawCount = 0u;                   // total entries in gpuCullBoundsDefault
        std::uint32_t maxSingleBucketCandidates = 1u;
        std::array<std::array<float, 16>, 4> csmViewProj{};
        bool denseClubShadowScene = false;
        bool staticBuffersReady = false;
        bool dynamicBuffersReady = false;
        bool gpuSkinnedBuffersReady = false;
        bool allowAlphaMaskPso = false;
        std::uint32_t activeStaticCascadeMask = 0u;
        std::uint32_t activeDynamicCascadeMask = 0u;
    };

    struct CsmIndirectDispatchStats
    {
        std::uint32_t barrierCalls = 0u;
        std::uint32_t transitionsCount = 0u;
        std::uint32_t psoSwitches = 0u;
        std::uint32_t rootDescTables = 0u;
        bool dispatched = false;
    };

    struct CsmIndirectRecordInput
    {
        ID3D12GraphicsCommandList* cmdList = nullptr;
        ID3D12CommandSignature* indirectCmdSig = nullptr;
        ID3D12PipelineState* shadowOpaquePso = nullptr;
        ID3D12PipelineState* shadowAlphaMaskPso = nullptr;
        const D3D12_VERTEX_BUFFER_VIEW* staticVbv = nullptr;
        const D3D12_INDEX_BUFFER_VIEW* staticIbv = nullptr;
        const D3D12_VERTEX_BUFFER_VIEW* dynamicVbv = nullptr;
        const D3D12_INDEX_BUFFER_VIEW* dynamicIbv = nullptr;
        const D3D12_VERTEX_BUFFER_VIEW* gpuSkinnedVbv = nullptr;
        const D3D12_INDEX_BUFFER_VIEW* gpuRiggedIbv = nullptr;
        bool staticBuffersReady = false;
        bool dynamicBuffersReady = false;
        bool gpuSkinnedBuffersReady = false;
        std::uint32_t cascadeIndex = 0u;
        int minArenaMode = 0; // 1..1 = static bake; 0..0 = dynamic overlay; 0..1 = uncached all lanes
        int maxArenaMode = 1;
        bool countDynamicOverlay = false;
        const std::uint32_t* lanePsoCandidateCounts = nullptr;        // [8]: lane*2 + psoKind
        const std::uint32_t* lanePsoCascadeCandidateCounts = nullptr; // optional [32]: csmBucketIndex(lane, ci, psoKind)
        // Paket C: optional CULL_MODE_NONE shadow PSO for rigged/dynamic lanes when OPAQUE_BACK_CULL=1.
        ID3D12PipelineState* shadowOpaqueDoubleSidedPso = nullptr;
        // Round 58 (Gap G13): optional 12-byte position-only static shadow VBV for opaque static lanes.
        const D3D12_VERTEX_BUFFER_VIEW* staticPosVbv = nullptr;
    };

    struct CsmIndirectRecordStats
    {
        std::uint32_t psoSwitches = 0u;
        std::uint32_t shadowDraws = 0u;
        std::uint32_t csmStaticIndirectBatches = 0u;
        std::uint32_t csmStaticIndirectDraws = 0u;
        std::uint32_t csmDynamicOverlayDraws = 0u;
        std::uint32_t indirectBucketsDrawn = 0u;
    };

    class FiredodoD3D12CsmIndirectEngine
    {
    public:
        FiredodoD3D12CsmIndirectEngine() noexcept = default;
        ~FiredodoD3D12CsmIndirectEngine() noexcept;

        FiredodoD3D12CsmIndirectEngine(const FiredodoD3D12CsmIndirectEngine&) = delete;
        FiredodoD3D12CsmIndirectEngine& operator=(const FiredodoD3D12CsmIndirectEngine&) = delete;

        bool ensurePipelines(
            ID3D12Device* dev,
            const char* hlslSource,
            std::size_t hlslLen,
            CsmShaderCompileFn compileFn,
            void* compileCtx) noexcept;

        bool isPipelineReady() const noexcept;
        bool isPipelineInitFailed() const noexcept { return mPipelineInitFailed; }
        bool hasDispatchedCurrentFrame() const noexcept { return mDispatchedCurrentFrame; }
        void resetFrameDispatchState() noexcept { mDispatchedCurrentFrame = false; }

        bool dispatchClassifyAndEmit(
            const CsmIndirectDispatchInput& in,
            CsmDeferredReleaseFn deferReleaseFn,
            void* deferReleaseCtx,
            CsmIndirectDispatchStats& outStats) noexcept;

        void recordCascadeExecuteIndirect(
            const CsmIndirectRecordInput& in,
            CsmIndirectRecordStats& outStats) const noexcept;

        void shrinkIfIdle(
            std::uint32_t curDrawCount,
            std::uint32_t curMaxCandidates,
            bool forceTrim,
            CsmDeferredReleaseFn deferReleaseFn,
            void* deferReleaseCtx) noexcept;

        // Releases GPU targets/buffers (called from releaseDirectNativeNextGenTargetsLocked).
        // When immediate == true (device teardown), also releases upload CBs, heap, PSOs, and root signature.
        void releaseTargets(
            CsmDeferredReleaseFn deferReleaseFn,
            void* deferReleaseCtx,
            bool immediate) noexcept;

        std::uint32_t maxDrawsPerBucketCapacity() const noexcept { return mMaxDrawsPerBucket; }
        std::uint64_t allocatedDefaultBytes() const noexcept;

    private:
        bool ensureFrameBuffers(
            ID3D12Device* dev,
            ID3D12DescriptorHeap* unifiedSrvHeap,
            std::uint32_t unifiedSrvFrameStride,
            std::uint32_t unifiedSrvBaseOffset,
            std::uint32_t frameSlot,
            std::uint32_t drawCount,
            std::uint32_t maxSingleBucketCandidates,
            ID3D12Resource* gpuCullBoundsDefault,
            CsmDeferredReleaseFn deferReleaseFn,
            void* deferReleaseCtx) noexcept;

        void writeSlotDescriptors(
            ID3D12Device* dev,
            ID3D12DescriptorHeap* unifiedSrvHeap,
            std::uint32_t unifiedSrvFrameStride,
            std::uint32_t unifiedSrvBaseOffset,
            std::uint32_t frameSlot,
            std::uint32_t drawCount,
            ID3D12Resource* gpuCullBoundsDefault) noexcept;

        ID3D12Device*         mBoundDevice = nullptr;
        ID3D12RootSignature*  mRootSig = nullptr;
        ID3D12PipelineState*  mClassifyPso = nullptr;
        ID3D12PipelineState*  mPrefixScanPso = nullptr;
        ID3D12PipelineState*  mEmitArgsPso = nullptr;
        std::uint32_t         mSrvDescStride = 0u;
        bool                  mPipelineInitFailed = false;
        bool                  mDispatchedCurrentFrame = false;

        ID3D12Resource*       mClassifyCbUpload[3]{};
        void*                 mClassifyCbMapped[3]{};

        ID3D12Resource*       mDrawMasksDefault = nullptr;
        std::uint32_t         mDrawMasksCapDraws = 0u;
        std::uint32_t         mDrawMasksState = 0u; // D3D12_RESOURCE_STATES

        ID3D12Resource*       mGroupCountsDefault = nullptr;
        ID3D12Resource*       mGroupOffsetsDefault = nullptr;
        std::uint32_t         mGroupCapGroups = 0u;
        std::uint32_t         mGroupCountsState = 0u;
        std::uint32_t         mGroupOffsetsState = 0u;

        ID3D12Resource*       mIndirectCountsDefault = nullptr;
        std::uint32_t         mIndirectCountsState = 0u;

        ID3D12Resource*       mBucketMetaDefault = nullptr;
        std::uint32_t         mBucketMetaState = 0u;

        ID3D12Resource*       mIndirectArgsDefault = nullptr;
        std::uint32_t         mMaxDrawsPerBucket = 0u;
        std::uint32_t         mIndirectArgsState = 0u;

        std::uint32_t         mLowDemandFrames = 0u;
    };

    void releaseD3D12ResourceSafe(ID3D12Resource* res) noexcept;
    FiredodoD3D12CsmIndirectEngine& globalCsmIndirectEngine() noexcept;

    template <typename DeferredQueueT>
    inline void deferReleaseWithQueue(
        DeferredQueueT& queue,
        std::uint64_t retireFence,
        CsmDeferredReleaseFn& outFn,
        void*& outCtx) noexcept
    {
        struct QueueCtx { DeferredQueueT* q; std::uint64_t fence; };
        static thread_local QueueCtx sCtx{};
        sCtx = {&queue, retireFence};
        outCtx = &sCtx;
        outFn = [](void* c, ID3D12Resource* r, std::uint64_t bytes) noexcept {
            auto* qc = static_cast<QueueCtx*>(c);
            try { qc->q->push_back({r, qc->fence, bytes}); }
            catch (...) { releaseD3D12ResourceSafe(r); }
        };
    }

    template <typename StatsT>
    inline void mergeCsmRecordStats(StatsT& ls, const CsmIndirectRecordStats& s) noexcept
    {
        ls.psoSwitchCount += s.psoSwitches;
        ls.shadowDrawCount += s.shadowDraws;
        ls.csmStaticIndirectBatches += s.csmStaticIndirectBatches;
        ls.csmStaticIndirectDraws += s.csmStaticIndirectDraws;
        ls.csmDynamicOverlayDraws += s.csmDynamicOverlayDraws;
        ls.indirectBucketsDrawn += s.indirectBucketsDrawn;
    }

    inline std::uint32_t computeActiveStaticCascadeMask(
        bool useStaticCache,
        const std::array<std::uint32_t, kCsmCascadeCount>& missCascades,
        std::uint32_t numMissSlices) noexcept
    {
        if (!useStaticCache) return 0x0Fu;
        std::uint32_t mask = 0u;
        for (std::uint32_t i = 0u; i < numMissSlices && i < kCsmCascadeCount; ++i)
        {
            mask |= (1u << missCascades[i]);
        }
        return mask;
    }

    template <typename NextGenT>
    inline bool canWantGpuCsmIndirect(
        const NextGenT& ng,
        bool zeroGl,
        bool csmDetail,
        bool shadowTargetsReady,
        bool shadowAlphaMaskEnabled,
        bool bindlessEnabled,
        bool indirectEnabled,
        bool staticCsmEnabled,
        bool profileLegacyStaticCsm) noexcept
    {
        return !zeroGl && csmDetail && shadowTargetsReady && bindlessEnabled && indirectEnabled &&
            isGpuCsmIndirectEnabled(staticCsmEnabled, profileLegacyStaticCsm) &&
            ng.bindlessHardwareSupported && !ng.bindlessPipelineInitFailed &&
            ng.bindlessSamplerHeap != nullptr && ng.bindlessSceneRootSig != nullptr &&
            ng.bindlessIndirectCmdSig != nullptr && ng.bindlessShadowPso != nullptr &&
            (!shadowAlphaMaskEnabled || ng.bindlessShadowAlphaMaskPso != nullptr) &&
            ng.bindlessLitOpaqueZeroWritePso[0] != nullptr && ng.bindlessLitMeshFallbackPso != nullptr &&
            ng.bindlessAlphaMaskZeroWritePso != nullptr && ng.bindlessAlphaMaskDepthWritePso != nullptr &&
            ng.bindlessSkyPso != nullptr && ng.bindlessWaterPso != nullptr && ng.bindlessAlphaPso != nullptr &&
            ng.bindlessPrepassOpaquePso != nullptr && ng.bindlessPrepassMaskPso != nullptr &&
            globalCsmIndirectEngine().isPipelineReady();
    }

    template <typename DrawT, typename ChunkOutT, typename MarkTouchedFn, typename CheckSlotFn, typename CheckMaskReadyFn, typename BayerFn, typename ProjEligFn>
    inline void classifyDrawFastForGpuCsm(
        const DrawT& draw,
        std::size_t di,
        std::uint32_t di32,
        std::uint8_t drawArenaMode,
        bool isAlphaMask,
        bool camCulled,
        bool shadowsActive,
        bool projShadowTargetsReady,
        bool hasAlphaMaskPso,
        std::uint32_t unlitAndNoShadowMask,
        std::uint32_t gpuSkinnedFlag,
        std::uint32_t pbrAuthoredMaskFlag,
        const std::uint8_t* effDynPtr,
        std::size_t effDynCount,
        std::uint8_t* csmCandMaskOut,
        ChunkOutT& out,
        CheckSlotFn&& checkSlotValid,
        CheckMaskReadyFn&& checkMaskReady,
        BayerFn&& isBayerActive,
        MarkTouchedFn&& markTouched,
        ProjEligFn&& checkProjAndCsmEligibility,
        std::uint8_t precomputedCascadeMask = 0x0Fu,
        bool trackPerCascade = false,
        std::uint8_t mapsWithout = 0u) noexcept
    {
        bool allowCsm = true;
        bool allowProj = false;
        if (projShadowTargetsReady)
        {
            // When projector shadow lights are active, run projector-sphere eligibility so
            // Pass_ShadowProjector never sees unculled region-wide draws or sky-domes.
            if (!checkProjAndCsmEligibility(allowCsm, allowProj)) return;
        }
        else
        {
            if (!shadowsActive || draw.isTerrain || (draw.materialFlags & unlitAndNoShadowMask) != 0u) return;
            if (!checkSlotValid(draw.textureSlot)) return;
            if (isAlphaMask && (!hasAlphaMaskPso || !checkMaskReady(draw.textureSlot, isBayerActive(draw.ditherCoverage255)))) return;
        }

        const bool isSelf = (draw.materialFlags & 128u) != 0u;
        const bool isRigged = ((draw.materialFlags & gpuSkinnedFlag) != 0u) ||
            (draw.riggedAvatarId != 0u) || draw.hasRiggedSortAnchor || isSelf;
        const bool effDyn = draw.isDynamicShadowCaster || isSelf ||
            (effDynPtr != nullptr && di < effDynCount && effDynPtr[di] != 0u);

        if (allowCsm && trackPerCascade && precomputedCascadeMask == 0u)
        {
            allowCsm = false;
        }

        if (allowCsm)
        {
            const float maskCutoff = isAlphaMask
                ? computeCsmShadowMaskCutoff(draw.pipelineKind, draw.materialFlags, draw.texCoordScaleBias[2])
                : 0.0f;
            const std::uint32_t pbrMaskBits = (isAlphaMask && draw.pipelineKind == 1u)
                ? (draw.materialFlags & pbrAuthoredMaskFlag)
                : 0u;
            csmCandMaskOut[di] = recordFastShadowCandidate(
                out.csmGpuDigest, drawArenaMode, isAlphaMask, effDyn, isRigged, isSelf,
                draw.dxrSliceRevision, draw.firstIndex, draw.indexCount, draw.baseVertex,
                draw.staticWorldTransformHash, draw.textureSlot, draw.baseColor[3],
                maskCutoff, pbrMaskBits, draw.ditherCoverage255, precomputedCascadeMask, trackPerCascade, mapsWithout);
        }
        if (isAlphaMask && camCulled && (allowCsm || allowProj)) markTouched(draw.textureSlot);
        if (allowProj || (allowCsm && camCulled))
        {
            const bool isSt = (drawArenaMode == 1u) && !effDyn;
            (isAlphaMask ? (isSt ? out.staticMaskedShadow : out.dynamicMaskedShadow)
                         : (isSt ? out.staticOpaqueShadow : out.dynamicOpaqueShadow)).push_back(di32);
        }
    }

    template <typename SliceMetaArrT, typename AtomicArrT>
    inline void applyStaticShadowCacheEvalO1(
        const SliceMetaArrT& prevMetas,
        const std::array<std::array<float, 16>, kCsmCascadeCount>& curViewProj,
        const std::array<std::int32_t, 3>& curQuantizedSunDir,
        std::uint64_t curStaticArenaGen,
        const CsmStaticCandidateDigest& digest,
        std::uint64_t worldTexUploadEpoch,
        std::uint64_t curFrameSerial,
        std::uint8_t clearedInitMask,
        bool sharedCacheResourceMatches,
        bool rtxReplaceShadowsActive,
        bool pbrAuthoredMask,
        std::array<bool, kCsmCascadeCount>& outSliceCacheHit,
        std::array<bool, kCsmCascadeCount>& outPendingCommit,
        std::array<std::uint32_t, kCsmCascadeCount>& outMissCascades,
        std::uint32_t& outNumMissSlices,
        std::uint32_t& outSliceHitMask,
        std::uint8_t& outDeferredInitClearMask,
        std::uint32_t& outPendingHitMask,
        std::array<std::uint64_t, kCsmCascadeCount>& outPendingHash,
        std::array<std::uint64_t, kCsmCascadeCount>& outPendingMaskedTexHash,
        std::array<std::uint32_t, kCsmCascadeCount>& outPendingOpaqueCount,
        std::array<std::uint32_t, kCsmCascadeCount>& outPendingMaskedCount,
        const std::array<std::uint32_t, kCsmCascadeCount>& curOpaqueCount,
        const std::array<std::uint32_t, kCsmCascadeCount>& curMaskedCount,
        AtomicArrT& hitsTotal,
        AtomicArrT& bakesTotal) noexcept
    {
        const auto res = evaluateStaticShadowCacheFromMetas(
            prevMetas, curViewProj, curQuantizedSunDir, curStaticArenaGen,
            digest, worldTexUploadEpoch, curFrameSerial, clearedInitMask,
            sharedCacheResourceMatches, rtxReplaceShadowsActive, pbrAuthoredMask);
        outSliceCacheHit = res.sliceCacheHit;
        outPendingCommit = res.pendingSliceCommit;
        outMissCascades = res.missCascades;
        outNumMissSlices = res.numCacheMissSlices;
        outSliceHitMask = res.sliceHitMask;
        outDeferredInitClearMask = res.deferredInitClearMask;
        outPendingHitMask = res.sliceHitMask;
        for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
        {
            if (outPendingCommit[ci]) bakesTotal[ci].fetch_add(1u, std::memory_order_relaxed);
            else if (ci == 0u || prevMetas[ci].valid) hitsTotal[ci].fetch_add(1u, std::memory_order_relaxed);
        }
        if (outNumMissSlices > 0u)
        {
            outPendingHash = res.cascadeVersionHashes;
            outPendingMaskedTexHash = res.cascadeMaskedTexEpochs;
            outPendingOpaqueCount = curOpaqueCount;
            outPendingMaskedCount = curMaskedCount;
        }
    }

    inline void abortFailedCsmIndirectStaticCacheCommit(
        std::array<bool, kCsmCascadeCount>& outSliceCacheHit,
        std::array<bool, kCsmCascadeCount>& outPendingCommit,
        std::uint32_t& outNumMissSlices,
        std::uint32_t& outSliceHitMask,
        std::uint32_t& outPendingHitMask) noexcept
    {
        outPendingCommit.fill(false);
        outNumMissSlices = 0u;
        outSliceCacheHit.fill(false);
        outSliceHitMask = 0u;
        outPendingHitMask = 0u;
    }

    template <typename DeferredQueueT, typename PerfT>
    inline bool dispatchCsmIndirectFrame(
        FiredodoD3D12CsmIndirectEngine& engine,
        ID3D12Device* dev,
        ID3D12GraphicsCommandList* cmdList,
        ID3D12Resource* gpuCullBoundsDefault,
        ID3D12DescriptorHeap* mainSrvHeap,
        ID3D12DescriptorHeap* samplerHeap,
        DeferredQueueT& deferredReleaseQueue,
        std::uint64_t retireFence,
        std::uint32_t frameSlot,
        std::uint32_t csmBoundsCount,
        const CsmStaticCandidateDigest& digest,
        const std::array<std::array<float, 16>, kCsmCascadeCount>& csmViewProj,
        bool denseClub,
        bool staticReady,
        bool dynReady,
        bool skinnedReady,
        bool allowAlphaMaskPso,
        bool useStaticCache,
        const std::array<std::uint32_t, kCsmCascadeCount>& missCascades,
        std::uint32_t numMissSlices,
        std::uint8_t dynOverlayMask,
        std::uint8_t staticCopyMask,
        bool forceTrim,
        PerfT& perf,
        std::uint32_t unifiedSrvFrameStride = 32768u,
        std::uint32_t unifiedSrvBaseOffset = 24746u) noexcept
    {
        (void)samplerHeap;
        const std::uint32_t maxCand = digest.maxSingleBucketCandidates();
        const std::uint32_t activeStatic = computeActiveStaticCascadeMask(useStaticCache, missCascades, numMissSlices);
        const std::uint32_t activeDynamic = !useStaticCache
            ? 0x0Fu
            : ((digest.dynamicOverlayCount() > 0u) ? static_cast<std::uint32_t>(dynOverlayMask & staticCopyMask) : 0u);
        CsmDeferredReleaseFn deferFn = nullptr;
        void* deferCtx = nullptr;
        deferReleaseWithQueue(deferredReleaseQueue, retireFence, deferFn, deferCtx);
        engine.shrinkIfIdle(csmBoundsCount, maxCand, forceTrim, deferFn, deferCtx);

        const bool needStaticDispatch =
            (activeStatic != 0u) && ((digest.staticBakedOpaqueCount + digest.staticBakedMaskedCount) > 0u);
        const bool needDynamicDispatch =
            (activeDynamic != 0u) && (digest.dynamicOverlayCount() > 0u);
        if (!needStaticDispatch && !needDynamicDispatch)
        {
            // No active cascades with casters require compute dispatch; existing cache hits/clears remain valid.
            return true;
        }
        if (csmBoundsCount == 0u || !gpuCullBoundsDefault)
        {
            // Active casters exist but GPU cull bounds are unavailable -> fail cleanly so blank depth is never committed.
            return false;
        }

        CsmIndirectDispatchStats dStats{};
        if (!engine.dispatchClassifyAndEmit(
                {dev, cmdList, gpuCullBoundsDefault, mainSrvHeap, unifiedSrvFrameStride, unifiedSrvBaseOffset,
                 frameSlot, csmBoundsCount, maxCand,
                 csmViewProj, denseClub, staticReady, dynReady, skinnedReady, allowAlphaMaskPso, activeStatic, activeDynamic},
                deferFn, deferCtx, dStats))
        {
            return false;
        }
        perf.resourceBarrierCalls += dStats.barrierCalls;
        perf.resourceTransitionsCount += dStats.transitionsCount;
        perf.psoSwitchCount += dStats.psoSwitches;
        perf.rootDescTableCalls += dStats.rootDescTables;
        return true;
    }
} // namespace firedodo_d3d12_csm_indirect

#endif // FIREDODO_D3D12_CSM_INDIRECT_INTERNAL_H
