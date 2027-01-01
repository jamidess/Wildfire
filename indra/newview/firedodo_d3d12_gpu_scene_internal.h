// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct ID3D12Resource;

namespace firedodo_d3d12_gpu_scene
{
    // Exact Second Life volume LOD detail thresholds (LLVolumeLODGroup::mDetailThresholds).
    static constexpr float kSlLodThresholds[4] = {0.03f, 0.06f, 0.24f, 3.0f};
    // +-22% smooth Bayer crossfade band around each threshold ([0.0234..0.0366], [0.0468..0.0732], [0.1872..0.2928]):
    // strictly non-overlapping and centered on the exact SL threshold so transitions read smoothly instead of popping.
    static constexpr float kSlLodCrossfadeHalfBandRatio = 0.22f;
    static constexpr std::uint32_t kDrawPacketIndexMask  = 0x007FFFFFu; // bits 0..22 (up to 8.38M draw packets)
    static constexpr std::uint32_t kDrawPacketDitherMask = 0xFF800000u; // bits 23..30 = ditherCov255, bit 31 = invert

    // Scene flags for FiredodoGpuLodEntry::sceneFlags.
    static constexpr std::uint32_t kSceneLodFlagMultiLodActive    = 1u;
    // Paket C: single-LOD draw carries a dedicated opaque shadow index span in lodFirstIndex[0] / lodIndexCount[0].
    static constexpr std::uint32_t kSceneLodFlagDedicatedShadowIb = (1u << 1u);

    // Bit flags shared between GPU cull shaders and persistent GPU scene.
    static constexpr std::uint32_t kCullFlagSkipMainIndirect                = (1u << 16u); // Skip main-view indirect prepass/lit (alpha/water/shadow-only)
    static constexpr std::uint32_t kIndirectCullModeWorldSpaceAndLod        = (1u << 8u);  // uCullModeFlags: world-space bounds + gLodTable active
    static constexpr std::uint32_t kIndirectCullModeOrderedSlotIndirection  = (1u << 9u);  // uCullModeFlags: gOrderedSceneSlots[drawIdx] indirection
    static constexpr std::uint32_t kIndirectCullModeSmoothLodCrossfade      = (1u << 11u); // uCullModeFlags: Bayer 4x4 smooth static LOD crossfade
    static constexpr std::uint32_t kCsmPersistentFlagWorldSpaceAndLod       = 1u;          // uCsmPersistentFlags: world-space bounds + gCsmLodTable active
    static constexpr std::uint32_t kBindlessPassFlagWorldSpacePackets   = (1u << 19u); // BindlessPushCB::uPassModeAndFlags: subtract cameraOriginWorld in VS

    // 64B GPU per-draw 4-LOD metadata entry (matches HLSL StructuredBuffer<FiredodoGpuLodEntry>).
    struct alignas(16) FiredodoGpuLodEntry
    {
        std::uint32_t lodFirstIndex[4]{0u, 0u, 0u, 0u};
        std::uint32_t lodIndexCount[4]{0u, 0u, 0u, 0u};
        std::int32_t  lodBaseVertex[4]{0, 0, 0, 0};
        float         lodRadius = 1.0f;
        std::uint32_t availLodMask = 0u;
        std::uint32_t sceneFlags = 0u; // bit 0 = kSceneLodFlagMultiLodActive
        std::uint32_t pad0 = 0u;
    };
    static_assert(sizeof(FiredodoGpuLodEntry) == 64u, "FiredodoGpuLodEntry must be 64B");

    // Standalone 192B binary-identical mirror of FiredodoGpuDrawPacket.
    struct FiredodoGpuScenePacketData
    {
        float         worldRow0[4]{};
        float         worldRow1[4]{};
        float         worldRow2[4]{};
        float         prevWorldRow0[4]{};
        float         prevWorldRow1[4]{};
        float         prevWorldRow2[4]{};
        float         baseColorFactor[4]{};
        float         materialParams[4]{};
        float         texCoordScaleBias[4]{};
        float         pbrEmissiveRgb[4]{};
        std::uint32_t srvHeapIndices[4]{};
        std::uint32_t metaPacked[4]{};
    };
    static_assert(sizeof(FiredodoGpuScenePacketData) == 192u, "FiredodoGpuScenePacketData must be 192B");

    // Standalone 64B binary-identical mirror of FiredodoGpuCullBounds.
    struct alignas(16) FiredodoGpuSceneBoundsData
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
    static_assert(sizeof(FiredodoGpuSceneBoundsData) == 64u, "FiredodoGpuSceneBoundsData must be 64B");

    // Compute-scatter update records uploaded into the triple-buffered dirty ring.
    struct alignas(16) FiredodoGpuDirtyPacketUpdate
    {
        std::uint32_t dstSlot = 0u;
        std::uint32_t pad[3]{0u, 0u, 0u};
        FiredodoGpuScenePacketData packet{};
    };
    static_assert(sizeof(FiredodoGpuDirtyPacketUpdate) == 208u, "FiredodoGpuDirtyPacketUpdate must be 208B");

    struct alignas(16) FiredodoGpuDirtyBoundsUpdate
    {
        std::uint32_t dstSlot = 0u;
        std::uint32_t pad[3]{0u, 0u, 0u};
        FiredodoGpuSceneBoundsData bounds{};
    };
    static_assert(sizeof(FiredodoGpuDirtyBoundsUpdate) == 80u, "FiredodoGpuDirtyBoundsUpdate must be 80B");

    struct alignas(16) FiredodoGpuDirtyLodUpdate
    {
        std::uint32_t dstSlot = 0u;
        std::uint32_t pad[3]{0u, 0u, 0u};
        FiredodoGpuLodEntry lod{};
    };
    static_assert(sizeof(FiredodoGpuDirtyLodUpdate) == 80u, "FiredodoGpuDirtyLodUpdate must be 80B");

    // Exact C++ mirror of HLSL CSScatterSceneUpdatesMain root constants (16B).
    struct alignas(16) FiredodoScatterSceneConstants
    {
        std::uint32_t dirtyPacketCount = 0u;
        std::uint32_t dirtyBoundsCount = 0u;
        std::uint32_t dirtyLodCount = 0u;
        std::uint32_t pad0 = 0u;
    };
    static_assert(sizeof(FiredodoScatterSceneConstants) == 16u, "FiredodoScatterSceneConstants must be 16B");

    // Per-draw sidecar produced on Main Thread (in cutover_scene.cpp) alongside mergedDraws/sceneDraws.
    struct FiredodoCpuDrawPersistentMeta
    {
        std::uint64_t       persistentKey64 = 0u;
        std::uint64_t       volumeObjKey64 = 0u;
        FiredodoGpuLodEntry lodEntry{};
        float               worldTranslation[3]{0.0f, 0.0f, 0.0f};
        bool                hasExactWorldTranslation = false;
        bool                isStaticPersistable = false;
    };

    // Bridge passing persistent-scene parameters cleanly to CSM indirect without editing csm_indirect_internal.h.
    struct FiredodoCsmPersistentSceneBridge
    {
        float          cameraOriginWorld[3]{0.0f, 0.0f, 0.0f};
        float          lodFactor = 1.0f;
        std::uint32_t  persistentFlags = 0u;
        ID3D12Resource* lodTableDefault = nullptr;
    };

    inline FiredodoCsmPersistentSceneBridge& activeCsmPersistentSceneBridge() noexcept
    {
        static thread_local FiredodoCsmPersistentSceneBridge sBridge{};
        return sBridge;
    }

    inline std::uint64_t hashWordsFnv1a64(const void* data, std::size_t byteCount, std::uint64_t seed = 14695981039346656037ull) noexcept
    {
        const auto* bytes = static_cast<const std::uint32_t*>(data);
        const std::size_t wordCount = byteCount / sizeof(std::uint32_t);
        std::uint64_t h = seed;
        for (std::size_t i = 0u; i < wordCount; ++i)
        {
            const std::uint32_t w = bytes[i];
            h ^= static_cast<std::uint64_t>(w);
            h *= 1099511628211ull;
            h ^= (h >> 27u);
        }
        h = (h ^ (h >> 30u)) * 0xBF58476D1CE4E5B9ull;
        return h ^ (h >> 31u);
    }

    inline std::uint64_t computeDrawPacketSignature64(const FiredodoGpuScenePacketData& pkt) noexcept
    {
        return hashWordsFnv1a64(&pkt, sizeof(pkt), 0xCBF29CE484222325ull);
    }

    inline std::uint64_t computeCullBoundsSignature64(const FiredodoGpuSceneBoundsData& bounds) noexcept
    {
        return hashWordsFnv1a64(&bounds, sizeof(bounds), 0x9E3779B97F4A7C15ull);
    }

    inline std::uint64_t computeLodEntrySignature64(const FiredodoGpuLodEntry& lod) noexcept
    {
        return hashWordsFnv1a64(&lod, sizeof(lod), 0x517CC1B727220A95ull);
    }

    // Exact reference implementation matching HLSL GPU 4-LOD selection in CSCullClassify* / CSEmitIndirectOrderedMain / CS_Csm*.
    inline std::uint32_t selectGpuLodIndex(
        const FiredodoGpuLodEntry& lod,
        const float minWorld[3],
        const float maxWorld[3],
        const float cameraOriginWorld[3],
        float lodFactor) noexcept
    {
        const float cx = 0.5f * (minWorld[0] + maxWorld[0]) - cameraOriginWorld[0];
        const float cy = 0.5f * (minWorld[1] + maxWorld[1]) - cameraOriginWorld[1];
        const float cz = 0.5f * (minWorld[2] + maxWorld[2]) - cameraOriginWorld[2];
        const float camDist = std::sqrt(cx * cx + cy * cy + cz * cz);
        const float denom = (camDist > 0.01f) ? camDist : 0.01f;
        const float tanAngle = (lodFactor * lod.lodRadius) / denom;
        std::uint32_t targetLod = 3u;
        if (tanAngle <= kSlLodThresholds[0])
        {
            targetLod = 0u;
        }
        else if (tanAngle <= kSlLodThresholds[1])
        {
            targetLod = 1u;
        }
        else if (tanAngle <= kSlLodThresholds[2])
        {
            targetLod = 2u;
        }
        const std::uint32_t avail = lod.availLodMask & 0xFu;
        if (avail == 0u || (avail & (1u << targetLod)) != 0u)
        {
            return targetLod;
        }
        for (std::uint32_t d = 1u; d <= 3u; ++d)
        {
            if (targetLod + d <= 3u && (avail & (1u << (targetLod + d))) != 0u)
            {
                return targetLod + d;
            }
            if (targetLod >= d && (avail & (1u << (targetLod - d))) != 0u)
            {
                return targetLod - d;
            }
        }
        return targetLod;
    }

    inline std::uint32_t resolveAvailableLodFromMask(std::uint32_t availMask, std::uint32_t targetLod) noexcept
    {
        const std::uint32_t avail = availMask & 0xFu;
        if (avail == 0u || (avail & (1u << targetLod)) != 0u)
        {
            return targetLod;
        }
        for (std::uint32_t d = 1u; d <= 3u; ++d)
        {
            if (targetLod + d <= 3u && (avail & (1u << (targetLod + d))) != 0u)
            {
                return targetLod + d;
            }
            if (targetLod >= d && (avail & (1u << (targetLod - d))) != 0u)
            {
                return targetLod - d;
            }
        }
        return targetLod;
    }

    // Matches the GPU shader's near-surface distance ramp in CSCullClassify* so CPU fallback draws,
    // planar mirrors, projector shadows, and DXR BLASes select the exact same LOD as the main GPU scene.
    inline std::uint32_t selectGpuLodIndexCamRel(
        const FiredodoGpuLodEntry& lod,
        const float centerCamRel[3],
        const float halfExtents[3],
        float lodFactor) noexcept
    {
        const float hx = std::isfinite(halfExtents[0]) ? std::max(0.0f, halfExtents[0]) : 0.0f;
        const float hy = std::isfinite(halfExtents[1]) ? std::max(0.0f, halfExtents[1]) : 0.0f;
        const float hz = std::isfinite(halfExtents[2]) ? std::max(0.0f, halfExtents[2]) : 0.0f;
        const float cx = std::isfinite(centerCamRel[0]) ? centerCamRel[0] : 0.0f;
        const float cy = std::isfinite(centerCamRel[1]) ? centerCamRel[1] : 0.0f;
        const float cz = std::isfinite(centerCamRel[2]) ? centerCamRel[2] : 0.0f;
        const float nx = std::clamp(0.0f, cx - hx, cx + hx);
        const float ny = std::clamp(0.0f, cy - hy, cy + hy);
        const float nz = std::clamp(0.0f, cz - hz, cz + hz);
        const float aabbSurfDist = std::sqrt(nx * nx + ny * ny + nz * nz);
        const float centerDist = std::sqrt(cx * cx + cy * cy + cz * cz);
        const float camDist = (aabbSurfDist <= 4.0f)
            ? aabbSurfDist
            : std::min(centerDist, aabbSurfDist + std::max(lod.lodRadius * 0.5f, 1.0f));
        float effDist = std::max(camDist, 0.01f);
        const float safeLodFactor = (std::isfinite(lodFactor) && lodFactor > 0.05f) ? lodFactor : 1.0f;
        const float rampDist = std::max(safeLodFactor * 2.0f, 0.01f);
        if (effDist < rampDist)
        {
            const float r = effDist / rampDist;
            effDist = r * r * rampDist;
        }
        const float tanAngle = (safeLodFactor * lod.lodRadius) / std::max(effDist, 0.01f);
        std::uint32_t targetLod = 3u;
        if (tanAngle <= kSlLodThresholds[0]) targetLod = 0u;
        else if (tanAngle <= kSlLodThresholds[1]) targetLod = 1u;
        else if (tanAngle <= kSlLodThresholds[2]) targetLod = 2u;
        return resolveAvailableLodFromMask(lod.availLodMask, targetLod);
    }

    struct FiredodoGpuLodCrossfadeResult
    {
        std::uint32_t lodA = 0u;
        std::uint32_t lodB = 0u;
        std::uint32_t ditherCovA = 0u; // 0 = solid (no crossfade); 8..246 = complementary Bayer 4x4 coverage
        std::uint32_t ditherCovB = 0u; // 254 - ditherCovA with invert bit when crossfading
        bool          crossfadeActive = false;
    };

    // Exact CPU reference mirror of HLSL resolveGpuLodCrossfadeForDraw in CSCullClassify* / CSEmitIndirectOrderedMain.
    inline FiredodoGpuLodCrossfadeResult selectGpuLodCrossfade(
        const FiredodoGpuLodEntry& lod,
        float tanAngle,
        bool enableSmoothCrossfade) noexcept
    {
        FiredodoGpuLodCrossfadeResult res{};
        const std::uint32_t avail = lod.availLodMask & 0xFu;
        std::uint32_t discreteTarget = 3u;
        if (tanAngle <= kSlLodThresholds[0]) discreteTarget = 0u;
        else if (tanAngle <= kSlLodThresholds[1]) discreteTarget = 1u;
        else if (tanAngle <= kSlLodThresholds[2]) discreteTarget = 2u;
        res.lodA = resolveAvailableLodFromMask(avail, discreteTarget);
        res.lodB = res.lodA;

        if (!enableSmoothCrossfade || (lod.sceneFlags & kSceneLodFlagMultiLodActive) == 0u)
        {
            return res;
        }

        for (std::uint32_t k = 0u; k < 3u; ++k)
        {
            const float thresh = kSlLodThresholds[k];
            const float lo = thresh * (1.0f - kSlLodCrossfadeHalfBandRatio);
            const float hi = thresh * (1.0f + kSlLodCrossfadeHalfBandRatio);
            if (tanAngle > lo && tanAngle < hi)
            {
                const std::uint32_t coarseLod = resolveAvailableLodFromMask(avail, k);
                const std::uint32_t fineLod = resolveAvailableLodFromMask(avail, k + 1u);
                if (coarseLod != fineLod &&
                    lod.lodIndexCount[coarseLod] >= 3u &&
                    lod.lodIndexCount[fineLod] >= 3u &&
                    (lod.lodFirstIndex[coarseLod] != lod.lodFirstIndex[fineLod] ||
                     lod.lodIndexCount[coarseLod] != lod.lodIndexCount[fineLod] ||
                     lod.lodBaseVertex[coarseLod] != lod.lodBaseVertex[fineLod]))
                {
                    const float u = std::clamp((tanAngle - lo) / (hi - lo), 0.0f, 1.0f);
                    const float t = u * u * (3.0f - 2.0f * u);
                    const std::uint32_t covA = static_cast<std::uint32_t>(std::lround((1.0f - t) * 254.0f));
                    if (covA >= 8u && covA <= 246u)
                    {
                        res.lodA = coarseLod;
                        res.lodB = fineLod;
                        res.ditherCovA = covA;
                        res.ditherCovB = 254u - covA;
                        res.crossfadeActive = true;
                    }
                    else
                    {
                        res.lodA = (covA > 246u) ? coarseLod : fineLod;
                        res.lodB = res.lodA;
                    }
                }
                break;
            }
        }
        return res;
    }

    // Convert camera-relative matrix into world-space matrix. When exactWorldTranslation != nullptr,
    // use exact region/world coordinates so camera motion cannot induce +-1 LSB ULP jitter.
    inline void fillWorldSpaceRowsFromCamRel(
        const float worldMatrixCamRel[16],
        const float cameraOriginWorld[3],
        const float* exactWorldTranslation,
        float outRow0[4],
        float outRow1[4],
        float outRow2[4]) noexcept
    {
        for (std::size_t c = 0u; c < 3u; ++c)
        {
            outRow0[c] = worldMatrixCamRel[0u + c];
            outRow1[c] = worldMatrixCamRel[4u + c];
            outRow2[c] = worldMatrixCamRel[8u + c];
        }
        if (exactWorldTranslation)
        {
            outRow0[3] = exactWorldTranslation[0];
            outRow1[3] = exactWorldTranslation[1];
            outRow2[3] = exactWorldTranslation[2];
        }
        else
        {
            outRow0[3] = worldMatrixCamRel[3] + cameraOriginWorld[0];
            outRow1[3] = worldMatrixCamRel[7] + cameraOriginWorld[1];
            outRow2[3] = worldMatrixCamRel[11] + cameraOriginWorld[2];
        }
    }

    // Persistent CPU slot allocator & dirty-scatter batch generator.
    // Static persistent geometry occupies slots [0 .. staticHighWater).
    // Dynamic/skinned/transient draws occupy [staticHighWater .. staticHighWater + dynamicCount).
    class FiredodoPersistentSceneSlotAllocator
    {
    public:
        struct alignas(16) SlotState
        {
            FiredodoGpuScenePacketData lastPacket{};
            FiredodoGpuSceneBoundsData lastBounds{};
            FiredodoGpuLodEntry        lastLod{};
            std::uint64_t              drawKey64 = 0u;
            std::uint64_t              packetSig64 = 0u;
            std::uint64_t              boundsSig64 = 0u;
            std::uint64_t              lodSig64 = 0u;
            bool                       occupied = false;
            bool                       seenThisFrame = false;
            std::uint8_t               pad[14]{};
        };

        void resetAll() noexcept
        {
            mSlots.clear();
            mFreeSlots.clear();
            mKeyToSlot.clear();
            mSlotHasLiveGpuData.clear();
            mDirtyPacketUpdates.clear();
            mDirtyBoundsUpdates.clear();
            mDirtyLodUpdates.clear();
            mStaticHighWater = 0u;
            mDynamicCount = 0u;
            mLastTombstoneCount = 0u;
        }

        // Invalidate GPU shadow copies while retaining slot mapping if capacity reallocated from scratch.
        void forceRescatterAllSlots() noexcept
        {
            for (std::size_t si = 0u; si < mSlots.size(); ++si)
            {
                auto& s = mSlots[si];
                s.packetSig64 = 0u;
                s.boundsSig64 = 0u;
                s.lodSig64 = 0u;
                if (!s.occupied && si < mSlotHasLiveGpuData.size())
                {
                    mSlotHasLiveGpuData[si] = 0u;
                }
            }
            if (mSlotHasLiveGpuData.size() > mSlots.size())
            {
                mSlotHasLiveGpuData.resize(mSlots.size(), 0u);
            }
        }

        void beginFrame() noexcept
        {
            mDirtyPacketUpdates.clear();
            mDirtyBoundsUpdates.clear();
            mDirtyLodUpdates.clear();
            mDynamicCount = 0u;
            mLastTombstoneCount = 0u;
            for (auto& s : mSlots)
            {
                s.seenThisFrame = false;
            }
        }

        std::uint32_t upsertStaticDraw(
            std::uint64_t drawKey64,
            const FiredodoGpuScenePacketData& pkt,
            const FiredodoGpuSceneBoundsData& boundsIn,
            const FiredodoGpuLodEntry& lod) noexcept
        {
            std::uint32_t slotIdx = 0u;
            auto it = mKeyToSlot.find(drawKey64);
            bool newlyAllocated = false;
            if (it != mKeyToSlot.end() && it->second < mSlots.size() && mSlots[it->second].occupied)
            {
                slotIdx = it->second;
            }
            else
            {
                if (!mFreeSlots.empty())
                {
                    slotIdx = mFreeSlots.back();
                    mFreeSlots.pop_back();
                }
                else
                {
                    slotIdx = static_cast<std::uint32_t>(mSlots.size());
                    mSlots.emplace_back();
                }
                SlotState& st = mSlots[slotIdx];
                st = SlotState{};
                st.occupied = true;
                st.drawKey64 = drawKey64;
                mKeyToSlot[drawKey64] = slotIdx;
                newlyAllocated = true;
            }

            if (slotIdx + 1u > mStaticHighWater)
            {
                mStaticHighWater = slotIdx + 1u;
            }
            markSlotLive(slotIdx);

            SlotState& st = mSlots[slotIdx];
            st.seenThisFrame = true;

            FiredodoGpuSceneBoundsData bounds = boundsIn;
            bounds.drawPacketIdx = slotIdx;

            const std::uint64_t pktSig = computeDrawPacketSignature64(pkt);
            const std::uint64_t bndSig = computeCullBoundsSignature64(bounds);
            const std::uint64_t lodSig = computeLodEntrySignature64(lod);

            if (newlyAllocated ||
                st.packetSig64 == 0u ||
                st.packetSig64 != pktSig ||
                std::memcmp(&st.lastPacket, &pkt, sizeof(pkt)) != 0)
            {
                FiredodoGpuDirtyPacketUpdate upd{};
                upd.dstSlot = slotIdx;
                upd.packet = pkt;
                mDirtyPacketUpdates.push_back(upd);
                st.packetSig64 = pktSig;
                st.lastPacket = pkt;
            }

            if (newlyAllocated ||
                st.boundsSig64 == 0u ||
                st.boundsSig64 != bndSig ||
                std::memcmp(&st.lastBounds, &bounds, sizeof(bounds)) != 0)
            {
                FiredodoGpuDirtyBoundsUpdate upd{};
                upd.dstSlot = slotIdx;
                upd.bounds = bounds;
                mDirtyBoundsUpdates.push_back(upd);
                st.boundsSig64 = bndSig;
                st.lastBounds = bounds;
            }

            if (newlyAllocated ||
                st.lodSig64 == 0u ||
                st.lodSig64 != lodSig ||
                std::memcmp(&st.lastLod, &lod, sizeof(lod)) != 0)
            {
                FiredodoGpuDirtyLodUpdate upd{};
                upd.dstSlot = slotIdx;
                upd.lod = lod;
                mDirtyLodUpdates.push_back(upd);
                st.lodSig64 = lodSig;
                st.lastLod = lod;
            }

            return slotIdx;
        }

        void endStaticAndTombstoneRemoved() noexcept
        {
            std::uint32_t newHighWater = 0u;
            for (std::uint32_t si = 0u; si < static_cast<std::uint32_t>(mSlots.size()); ++si)
            {
                SlotState& st = mSlots[si];
                if (!st.occupied)
                {
                    continue;
                }
                if (!st.seenThisFrame)
                {
                    // Free the removed static slot and defer GPU tombstone emission until
                    // newHighWater is final so tail slots >= newHighWater never race with
                    // appendDynamicDraw() in CSScatterSceneUpdatesMain.
                    mKeyToSlot.erase(st.drawKey64);
                    st = SlotState{};
                    mFreeSlots.push_back(si);
                }
                else
                {
                    newHighWater = si + 1u;
                }
            }
            mStaticHighWater = newHighWater;
            // Tombstone every unoccupied slot strictly inside [0 .. mStaticHighWater) that still has live GPU data.
            for (std::uint32_t si = 0u; si < newHighWater; ++si)
            {
                const bool isOccupiedStatic = (si < mSlots.size() && mSlots[si].occupied);
                if (!isOccupiedStatic && si < mSlotHasLiveGpuData.size() && mSlotHasLiveGpuData[si] != 0u)
                {
                    FiredodoGpuDirtyBoundsUpdate tombBnd{};
                    tombBnd.dstSlot = si;
                    tombBnd.bounds.indexCount = 0u;
                    tombBnd.bounds.drawPacketIdx = si;
                    tombBnd.bounds.cullFlags = kCullFlagSkipMainIndirect;
                    mDirtyBoundsUpdates.push_back(tombBnd);

                    FiredodoGpuDirtyLodUpdate tombLod{};
                    tombLod.dstSlot = si;
                    tombLod.lod = FiredodoGpuLodEntry{};
                    mDirtyLodUpdates.push_back(tombLod);

                    mSlotHasLiveGpuData[si] = 0u;
                    ++mLastTombstoneCount;
                }
            }
        }

        std::uint32_t appendDynamicDraw(
            const FiredodoGpuScenePacketData& pkt,
            const FiredodoGpuSceneBoundsData& boundsIn,
            const FiredodoGpuLodEntry& lod) noexcept
        {
            const std::uint32_t dstSlot = mStaticHighWater + mDynamicCount++;
            markSlotLive(dstSlot);
            FiredodoGpuSceneBoundsData bounds = boundsIn;
            bounds.drawPacketIdx = dstSlot;

            FiredodoGpuDirtyPacketUpdate pktUpd{};
            pktUpd.dstSlot = dstSlot;
            pktUpd.packet = pkt;
            mDirtyPacketUpdates.push_back(pktUpd);

            FiredodoGpuDirtyBoundsUpdate bndUpd{};
            bndUpd.dstSlot = dstSlot;
            bndUpd.bounds = bounds;
            mDirtyBoundsUpdates.push_back(bndUpd);

            FiredodoGpuDirtyLodUpdate lodUpd{};
            lodUpd.dstSlot = dstSlot;
            lodUpd.lod = lod;
            mDirtyLodUpdates.push_back(lodUpd);

            return dstSlot;
        }

        std::uint32_t staticHighWater() const noexcept { return mStaticHighWater; }
        std::uint32_t dynamicCount() const noexcept { return mDynamicCount; }
        std::uint32_t totalActiveSlots() const noexcept { return mStaticHighWater + mDynamicCount; }
        std::uint32_t freeSlotCount() const noexcept { return static_cast<std::uint32_t>(mFreeSlots.size()); }
        std::uint32_t lastTombstoneCount() const noexcept { return mLastTombstoneCount; }

        const std::vector<FiredodoGpuDirtyPacketUpdate>& dirtyPacketUpdates() const noexcept { return mDirtyPacketUpdates; }
        const std::vector<FiredodoGpuDirtyBoundsUpdate>& dirtyBoundsUpdates() const noexcept { return mDirtyBoundsUpdates; }
        const std::vector<FiredodoGpuDirtyLodUpdate>&    dirtyLodUpdates() const noexcept { return mDirtyLodUpdates; }

        bool hasDirtyUpdates() const noexcept
        {
            return !mDirtyPacketUpdates.empty() || !mDirtyBoundsUpdates.empty() || !mDirtyLodUpdates.empty();
        }

        std::uint64_t dirtyUploadBytesTotal() const noexcept
        {
            return static_cast<std::uint64_t>(mDirtyPacketUpdates.size()) * sizeof(FiredodoGpuDirtyPacketUpdate) +
                   static_cast<std::uint64_t>(mDirtyBoundsUpdates.size()) * sizeof(FiredodoGpuDirtyBoundsUpdate) +
                   static_cast<std::uint64_t>(mDirtyLodUpdates.size()) * sizeof(FiredodoGpuDirtyLodUpdate);
        }

        const SlotState* slotAt(std::uint32_t slotIdx) const noexcept
        {
            return (slotIdx < mSlots.size()) ? &mSlots[slotIdx] : nullptr;
        }

    private:
        void markSlotLive(std::uint32_t slotIdx) noexcept
        {
            if (slotIdx >= mSlotHasLiveGpuData.size())
            {
                mSlotHasLiveGpuData.resize(static_cast<std::size_t>(slotIdx) + 1u, 0u);
            }
            mSlotHasLiveGpuData[slotIdx] = 1u;
        }

        std::vector<SlotState>                      mSlots;
        std::vector<std::uint32_t>                  mFreeSlots;
        std::unordered_map<std::uint64_t, std::uint32_t> mKeyToSlot;
        std::vector<std::uint8_t>                   mSlotHasLiveGpuData;
        std::vector<FiredodoGpuDirtyPacketUpdate>   mDirtyPacketUpdates;
        std::vector<FiredodoGpuDirtyBoundsUpdate>   mDirtyBoundsUpdates;
        std::vector<FiredodoGpuDirtyLodUpdate>      mDirtyLodUpdates;
        std::uint32_t                               mStaticHighWater = 0u;
        std::uint32_t                               mDynamicCount = 0u;
        std::uint32_t                               mLastTombstoneCount = 0u;
    };

    // Main-Thread registry tracking volumes whose multi-LOD geometry is owned by Persistent GPU Scene.
    static constexpr std::uint32_t kRequiredOwnedLodMask = 8u; // Highest-detail LOD3 must be resident

    struct PersistentVolumeLodRegistry
    {
        std::unordered_map<std::uint64_t, std::uint32_t> ownedObjToAvailMask;
        std::unordered_set<std::uint64_t>                dirtyObjKeys;
        std::atomic<bool>                                settingEnabledMainThread{true};
    };

    inline PersistentVolumeLodRegistry& persistentVolumeLodRegistry() noexcept
    {
        static PersistentVolumeLodRegistry* sReg = new PersistentVolumeLodRegistry();
        return *sReg;
    }

    inline void setPersistentGpuSceneEnabledMainThread(bool enabled) noexcept
    {
        persistentVolumeLodRegistry().settingEnabledMainThread.store(enabled, std::memory_order_relaxed);
        if (!enabled)
        {
            persistentVolumeLodRegistry().ownedObjToAvailMask.clear();
            persistentVolumeLodRegistry().dirtyObjKeys.clear();
        }
    }

    inline bool persistentGpuSceneEnabledMainThread() noexcept
    {
        return persistentVolumeLodRegistry().settingEnabledMainThread.load(std::memory_order_relaxed);
    }

    inline void unownPersistentVolumeLod(std::uint64_t objKey64) noexcept
    {
        if (objKey64 == 0u) return;
        persistentVolumeLodRegistry().ownedObjToAvailMask.erase(objKey64);
    }

    inline void notePersistentVolumeMultiLodResident(std::uint64_t objKey64, std::uint32_t availLodMask) noexcept
    {
        if (objKey64 == 0u) return;
        if ((availLodMask & kRequiredOwnedLodMask) == 0u)
        {
            persistentVolumeLodRegistry().ownedObjToAvailMask.erase(objKey64);
            return;
        }
        persistentVolumeLodRegistry().ownedObjToAvailMask[objKey64] = availLodMask;
    }

    inline bool isVolumeOwnedWithResidentLods(std::uint64_t objKey64) noexcept
    {
        if (objKey64 == 0u || !persistentGpuSceneEnabledMainThread()) return false;
        const auto& reg = persistentVolumeLodRegistry();
        if (reg.dirtyObjKeys.find(objKey64) != reg.dirtyObjKeys.end()) return false;
        auto it = reg.ownedObjToAvailMask.find(objKey64);
        return (it != reg.ownedObjToAvailMask.end()) && ((it->second & kRequiredOwnedLodMask) != 0u);
    }

    inline void markPersistentVolumeLodDirty(std::uint64_t objKey64) noexcept
    {
        if (objKey64 == 0u) return;
        persistentVolumeLodRegistry().dirtyObjKeys.insert(objKey64);
    }

    inline bool consumePersistentVolumeLodDirty(std::uint64_t objKey64) noexcept
    {
        if (objKey64 == 0u) return false;
        return persistentVolumeLodRegistry().dirtyObjKeys.erase(objKey64) > 0u;
    }

    inline void clearPersistentVolumeLodRegistry() noexcept
    {
        persistentVolumeLodRegistry().ownedObjToAvailMask.clear();
        persistentVolumeLodRegistry().dirtyObjKeys.clear();
    }

    // Main-thread staging carrier transferred to st / CutoverScenePacketSlot per frame.
    inline std::vector<FiredodoCpuDrawPersistentMeta>& mainThreadStagedDrawPersistentMeta() noexcept
    {
        static std::vector<FiredodoCpuDrawPersistentMeta>* sVec = new std::vector<FiredodoCpuDrawPersistentMeta>();
        return *sVec;
    }

    inline float& mainThreadStagedVolumeLodFactor() noexcept
    {
        static float sLodFactor = 1.0f;
        return sLodFactor;
    }

    inline std::uint64_t makeRegionScopedVolumeKey64(const void* regionPtr, std::uint32_t localId) noexcept
    {
        if (localId == 0u)
        {
            return 0ull;
        }
        std::uint64_t regBits = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(regionPtr));
        regBits ^= regBits >> 33u;
        regBits *= 0xff51afd7ed558ccdull;
        regBits ^= regBits >> 33u;
        const std::uint32_t hi32 = (regionPtr != nullptr)
            ? std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(regBits))
            : 0u;
        return (static_cast<std::uint64_t>(hi32) << 32u) | static_cast<std::uint64_t>(localId);
    }
} // namespace firedodo_d3d12_gpu_scene

const char* firedodoGetPersistentSceneScatterComputeHlsl() noexcept;
