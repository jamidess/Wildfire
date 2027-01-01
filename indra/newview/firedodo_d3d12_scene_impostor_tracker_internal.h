// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_impostor_tracker_internal.h
 * @brief World-tex slot table, crowd avatar impostor tracker, suppressed snapshot, and static hash helpers (M4a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_avatar_skin_cadence_internal.h"
#include "llviewertexture.h"
#include "llvoavatar.h"
#include "llvovolume.h"
#include "lldrawable.h"
#include "pipeline.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace firedodo_d3d12_scene
{
    constexpr std::size_t kSceneBc5RecoveryTableSize = 16384u;

    void rememberWorldTexture(firedodo_d3d12_cutover::D3D12CachedWorldTexture& cached, LLViewerTexture* tex);
    std::array<firedodo_d3d12_cutover::D3D12CachedWorldTexture, kSceneBc5RecoveryTableSize>& sceneBc5RecoveryTextures() noexcept;

    struct RoWorldTexKeySlotTable
    {
        struct Entry
        {
            U64 key = 0u;
            U32 poolIdx = 0u;
            U32 gen = 0u;
        };
        enum : std::size_t
        {
            kCapPow2 = 65536u,
            kMaxProbe = 24u
        };
        std::vector<Entry> slots = std::vector<Entry>(kCapPow2);
        U32 curGen = 1u;
        U32 builtCommitSerial = 0xFFFFFFFFu;
        bool initialized = false;

        static std::size_t hashKey(U64 k) noexcept
        {
            k ^= k >> 33u;
            k *= 0xff51afd7ed558ccdULL;
            k ^= k >> 33u;
            return static_cast<std::size_t>(k);
        }

        void rebuildIfNeeded(const firedodo_d3d12_cutover::FiredodoD3D12NativeCutoverState& st) noexcept
        {
            if (slots.size() < kCapPow2)
            {
                slots.assign(kCapPow2, Entry{});
            }
            const U32 curSerial = st.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
            if (initialized && builtCommitSerial == curSerial)
            {
                return;
            }
            ++curGen;
            if (curGen == 0u)
            {
                std::memset(slots.data(), 0, slots.size() * sizeof(Entry));
                curGen = 1u;
            }
            const std::size_t mask = kCapPow2 - 1u;
            for (U32 wi = 0u; wi < kDirectNativeWorldTexSlotCount; ++wi)
            {
                const U64 k = st.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
                if (k == 0u)
                {
                    continue;
                }
                std::size_t idx = hashKey(k) & mask;
                for (std::size_t p = 0u; p < kMaxProbe; ++p)
                {
                    Entry& e = slots[idx];
                    if (e.gen != curGen || e.key == 0u || e.key == k)
                    {
                        e.key = k;
                        e.poolIdx = wi;
                        e.gen = curGen;
                        break;
                    }
                    idx = (idx + 1u) & mask;
                }
            }
            builtCommitSerial = curSerial;
            initialized = true;
        }

        U32 findSrvSlot(const firedodo_d3d12_cutover::FiredodoD3D12NativeCutoverState& st, U64 expectedKey, bool isNormalRole) const noexcept
        {
            if (!initialized || slots.size() < kCapPow2)
            {
                return 0u;
            }
            if (expectedKey == 0u)
            {
                return 0u;
            }
            const std::size_t mask = kCapPow2 - 1u;
            std::size_t idx = hashKey(expectedKey) & mask;
            for (std::size_t p = 0u; p < kMaxProbe; ++p)
            {
                const Entry& e = slots[idx];
                if (e.gen != curGen || e.key == 0u)
                {
                    return 0u;
                }
                if (e.key == expectedKey && e.poolIdx < kDirectNativeWorldTexSlotCount)
                {
                    const U32 wi = e.poolIdx;
                    if (st.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == expectedKey &&
                        !(!isNormalRole && st.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)))
                    {
                        return firedodoWorldTexPoolIdxToSrvSlot(wi);
                    }
                    return 0u;
                }
                idx = (idx + 1u) & mask;
            }
            return 0u;
        }
    };

    // Mutated strictly on the Main Thread outside parallelFor barriers; read-only inside parallelFor.
    extern RoWorldTexKeySlotTable sRoWorldTexKeyToSlot;

    inline std::array<float, 4> computeAvatarJellyDollColor(LLVOAvatar* av) noexcept
    {
        // Firestorm 7.2.5 authentic JellyDoll & RLV silhouette colors (llcolor.cpp):
        // - LLColor4::silhouette = (0.05f, 0.05f, 0.05f, 1.0f) for RLV silhouette avatars
        // - av->getMutedAVColor() if explicitly customized (!= LLColor4::white)
        // - LLColor4::grey4      = (0.30f, 0.30f, 0.30f, 1.0f) default JellyDoll color
        if (!av)
        {
            return {0.30f, 0.30f, 0.30f, 1.0f};
        }
        if (av->isRlvSilhouette())
        {
            return {0.05f, 0.05f, 0.05f, 1.0f};
        }
        const LLColor4& mc = av->getMutedAVColor();
        if (mc != LLColor4::white &&
            std::isfinite(mc.mV[0]) &&
            std::isfinite(mc.mV[1]) &&
            std::isfinite(mc.mV[2]))
        {
            return {
                std::clamp(mc.mV[0], 0.0f, 1.0f),
                std::clamp(mc.mV[1], 0.0f, 1.0f),
                std::clamp(mc.mV[2], 0.0f, 1.0f),
                1.0f};
        }
        return {0.30f, 0.30f, 0.30f, 1.0f};
    }

    struct BakedStep2aReplayDraw
    {
        LLDrawInfo* info = nullptr;
        U32 passType = 0u;
        U32 drawMode = 0u;
        U32 poolType = 0u;
        bool isRigged = false;
    };

    struct FrameAvatarDecisionEntry
    {
        LLVOAvatar* avatarp = nullptr;
        U32 avLocalId = 0u;
        std::uint64_t uuidLo = 0u;
        std::uint64_t uuidHi = 0u;
        std::array<float, 3> renderCenterWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> prevCenterWorld{0.0f, 0.0f, 0.0f};
        float halfWidth = 0.65f;
        float halfHeight = 1.10f;
        float currYawRad = 0.0f;
        float distSq = 0.0f;
        float distMeters = 0.0f;
        float rankDistSq = 0.0f;
        float selfDistSq = 0.0f;
        bool hasSelfAnchor = false;
        bool selfProximityFloorExempt = false;
        U32 crowdRank = 0u;
        U32 throttleFrames = 1u;
        // Round 28c: the avatar's skin cadence this frame (firedodo_d3d12_avatar_skin_cadence), set
        // by the crowd prepass after ranks and policy. Every site that skins a part of the avatar
        // or prepares its joint palette refreshes when (frame + skinStagger) % skinCadence == 0.
        U32 skinCadence = 1u;
        U32 skinStagger = 0u;
        bool fullRateSkinning = true;
        // Round 28: generated LOD level of this avatar's rigged slices (0 = source mesh).
        std::uint8_t generatedLodLevel = 0u;
        std::array<float, 4> jellyColor{0.30f, 0.30f, 0.30f, 1.0f};
        std::uint8_t ditherCoverage3D = 255u;
        std::uint8_t ditherCoverageImpostor = 0u;
        U32 impostorAtlasSlot = 0xFFFFFFFFu;
        U32 impostorAtlasEpoch = 0u;
        U32 bakeTargetSlot = 0xFFFFFFFFu;
        U32 bakeTargetEpoch = 0u;
        U32 bakePriorityScore = 0u;
        U32 emitted3DDrawCount = 0u;
        std::uint64_t poseHash = 1u;
        bool isSelf = false;
        bool isInvisible = false;
        // The whole body is shown through Bakes on Mesh, so skin can be told from clothes
        // (firedodo_d3d12_skin_class).
        bool bodyIsBaked = false;
        // Creator-made glossy transparent cornea overlay detected on this avatar's eyes (1-frame cache + same-frame observation).
        bool hasEyeCorneaOverlay = false;
        bool observedEyeCorneaOverlayThisFrame = false;
        bool isJellyDoll = false;
        bool isCloudUnready = false;
        bool culledOffFrustum = false;
        bool hasValidGpuImpostor = false;
        bool suppress3DInMainView = false;
        bool emitImpostorBillboard = false;
        bool isBakingImpostorThisFrame = false;
        bool preBakeUnsuppressThisFrame = false;
        bool bakeReasonCameraAngleOnly = false;
        bool bakeReasonIncompleteMesh = false;
        bool hasCompleteReadyImpostor = false;
        bool hasActiveCompleteImpostor = false;
        bool defer3DReentryOneFrame = false;
        bool resume3D = false;
        bool continuingUploadCapBake = false;
        bool inUploadCapBackoff = false;
        bool deferredAsyncRigUpload = false; // Round 46: deferred live 3D upload without hiding avatar
        S32 overallAppearance = -1;
        std::uint64_t attachmentDirtyEpoch = 0u;
        bool rosterRezzedAppearanceNoTex = false;
        bool allAttachmentsMarkedRendered = false; // Round 50: all attachment prims verified handled by Step 2bAv map
        bool useAnimatedProxy = false; // Round 128 (Step 2B): distant/overflow avatar rendered as Animated Merged 3D Proxy
        bool hasReadyAnimatedProxy = false; // Round 132: proxyMgr has a ready built proxy for this avatar
        bool proxyDiscoveryHold = false; // Round 132: emit live Animated Proxy while Step 2b discovers cold 3D slices
        bool proxyCrossfadeActive = false; // Fynd 8: emit both Full 3D (cov) and Proxy (255-cov) with complementary Bayer dither
        bool wantAnimatedProxyCandidate = false; // Round 134: wantImpostor policy flag before keepsMain3DSeat/classicKeep3D bypass
    };

    struct RoFrameAttachmentOwnerTable
    {
        enum : std::size_t
        {
            kAvCap = 2048u,
            kObjCap = 65536u,
            kUuidCap = 65536u,
            kMaxProbe = 64u
        };
        struct PtrSlot
        {
            std::uintptr_t key = 0u;
            U32 gen = 0u;
            std::uint16_t decIdx = 0u;
            std::uint8_t attachPoint = 0u;
        };
        struct U32Slot
        {
            U32 key = 0u;
            U32 gen = 0u;
            std::uint16_t decIdx = 0u;
        };
        struct UuidSlot
        {
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
            LLViewerObject* objPtr = nullptr;
            U32 gen = 0u;
            std::uint16_t decIdx = 0u;
        };

        U32 curGen = 1u;
        std::array<PtrSlot, kAvCap> avPtrSlots{};
        std::array<U32Slot, kAvCap> avLocalIdSlots{};
        std::array<PtrSlot, kObjCap> matPtrSlots{};
        std::array<U32Slot, kObjCap> objLocalIdSlots{};
        std::array<PtrSlot, kObjCap> vboPtrSlots{};
        std::array<PtrSlot, kObjCap> visitedObjPtrSlots{};
        std::array<UuidSlot, kUuidCap> uuidSlots{};

        void beginFrame() noexcept
        {
            ++curGen;
            if (curGen == 0u)
            {
                avPtrSlots.fill(PtrSlot{});
                avLocalIdSlots.fill(U32Slot{});
                matPtrSlots.fill(PtrSlot{});
                objLocalIdSlots.fill(U32Slot{});
                vboPtrSlots.fill(PtrSlot{});
                visitedObjPtrSlots.fill(PtrSlot{});
                uuidSlots.fill(UuidSlot{});
                curGen = 1u;
            }
        }

        static std::size_t hashPtr(std::uintptr_t p) noexcept
        {
            std::uint64_t k = static_cast<std::uint64_t>(p);
            k ^= k >> 33u;
            k *= 0xff51afd7ed558ccdULL;
            k ^= k >> 33u;
            return static_cast<std::size_t>(k);
        }

        static std::size_t hashU32(U32 v) noexcept
        {
            std::uint32_t x = v * 2654435761u;
            return static_cast<std::size_t>(x ^ (x >> 16u));
        }

        static std::size_t hashUuid(std::uint64_t lo, std::uint64_t hi) noexcept
        {
            std::uint64_t h = lo ^ (hi * 0x9e3779b97f4a7c15ULL);
            h ^= h >> 33u;
            h *= 0xff51afd7ed558ccdULL;
            h ^= h >> 33u;
            return static_cast<std::size_t>(h);
        }

        template <std::size_t N>
        void insertPtrPrehashed(
            std::array<PtrSlot, N>& table,
            const void* ptr,
            std::size_t preHash,
            std::uint16_t decIdx,
            std::uint8_t attachPoint = 0u) noexcept
        {
            const std::uintptr_t k = reinterpret_cast<std::uintptr_t>(ptr);
            if (k == 0u || decIdx == 0u) return;
            const std::size_t mask = N - 1u;
            std::size_t idx = preHash & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                auto& s = table[idx];
                if (s.gen != curGen || s.key == 0u || s.key == k)
                {
                    const bool sameLive = (s.gen == curGen && s.key == k);
                    s.key = k;
                    s.gen = curGen;
                    s.decIdx = decIdx;
                    if (!sameLive || attachPoint != 0u)
                    {
                        s.attachPoint = attachPoint;
                    }
                    return;
                }
                idx = (idx + 1u) & mask;
            }
        }

        template <std::size_t N>
        void insertPtr(
            std::array<PtrSlot, N>& table,
            const void* ptr,
            std::uint16_t decIdx,
            std::uint8_t attachPoint = 0u) noexcept
        {
            const std::uintptr_t k = reinterpret_cast<std::uintptr_t>(ptr);
            if (k == 0u || decIdx == 0u) return;
            insertPtrPrehashed(table, ptr, hashPtr(k), decIdx, attachPoint);
        }

        template <std::size_t N>
        std::uint16_t findPtr(const std::array<PtrSlot, N>& table, const void* ptr) const noexcept
        {
            const std::uintptr_t k = reinterpret_cast<std::uintptr_t>(ptr);
            if (k == 0u) return 0u;
            const std::size_t mask = N - 1u;
            std::size_t idx = hashPtr(k) & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                const auto& s = table[idx];
                if (s.gen != curGen || s.key == 0u)
                {
                    return 0u;
                }
                if (s.key == k)
                {
                    return s.decIdx;
                }
                idx = (idx + 1u) & mask;
            }
            return 0u;
        }

        template <std::size_t N>
        std::uint8_t findPtrAttachPoint(const std::array<PtrSlot, N>& table, const void* ptr) const noexcept
        {
            const std::uintptr_t k = reinterpret_cast<std::uintptr_t>(ptr);
            if (k == 0u) return 0u;
            const std::size_t mask = N - 1u;
            std::size_t idx = hashPtr(k) & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                const auto& s = table[idx];
                if (s.gen != curGen || s.key == 0u)
                {
                    return 0u;
                }
                if (s.key == k)
                {
                    return s.attachPoint;
                }
                idx = (idx + 1u) & mask;
            }
            return 0u;
        }

        template <std::size_t N>
        void insertU32Prehashed(
            std::array<U32Slot, N>& table,
            U32 k,
            std::size_t preHash,
            std::uint16_t decIdx) noexcept
        {
            if (k == 0u || decIdx == 0u) return;
            const std::size_t mask = N - 1u;
            std::size_t idx = preHash & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                auto& s = table[idx];
                if (s.gen != curGen || s.key == 0u || s.key == k)
                {
                    s.key = k;
                    s.gen = curGen;
                    s.decIdx = decIdx;
                    return;
                }
                idx = (idx + 1u) & mask;
            }
        }

        template <std::size_t N>
        void insertU32(std::array<U32Slot, N>& table, U32 k, std::uint16_t decIdx) noexcept
        {
            if (k == 0u || decIdx == 0u) return;
            insertU32Prehashed(table, k, hashU32(k), decIdx);
        }

        template <std::size_t N>
        std::uint16_t findU32(const std::array<U32Slot, N>& table, U32 k) const noexcept
        {
            if (k == 0u) return 0u;
            const std::size_t mask = N - 1u;
            std::size_t idx = hashU32(k) & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                const auto& s = table[idx];
                if (s.gen != curGen || s.key == 0u)
                {
                    return 0u;
                }
                if (s.key == k)
                {
                    return s.decIdx;
                }
                idx = (idx + 1u) & mask;
            }
            return 0u;
        }

        void insertUuidPrehashed(
            std::uint64_t lo,
            std::uint64_t hi,
            std::size_t preHash,
            std::uint16_t decIdx,
            LLViewerObject* objPtr = nullptr) noexcept
        {
            if ((lo | hi) == 0u || decIdx == 0u) return;
            constexpr std::size_t mask = kUuidCap - 1u;
            std::size_t idx = preHash & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                auto& s = uuidSlots[idx];
                if (s.gen != curGen || ((s.lo | s.hi) == 0u) || (s.lo == lo && s.hi == hi))
                {
                    if (s.gen != curGen || ((s.lo | s.hi) == 0u))
                    {
                        s.lo = lo;
                        s.hi = hi;
                        s.objPtr = objPtr;
                        s.gen = curGen;
                    }
                    else if (objPtr != nullptr)
                    {
                        s.objPtr = objPtr;
                    }
                    s.decIdx = decIdx;
                    return;
                }
                idx = (idx + 1u) & mask;
            }
        }

        void insertUuid(const LLUUID& id, std::uint16_t decIdx, LLViewerObject* objPtr = nullptr) noexcept
        {
            if (id.isNull() || decIdx == 0u) return;
            std::uint64_t lo = 0u, hi = 0u;
            std::memcpy(&lo, id.mData, 8u);
            std::memcpy(&hi, id.mData + 8u, 8u);
            if ((lo | hi) == 0u) return;
            insertUuidPrehashed(lo, hi, hashUuid(lo, hi), decIdx, objPtr);
        }

        const UuidSlot* findUuidSlot(const LLUUID& id) const noexcept
        {
            if (id.isNull()) return nullptr;
            std::uint64_t lo = 0u, hi = 0u;
            std::memcpy(&lo, id.mData, 8u);
            std::memcpy(&hi, id.mData + 8u, 8u);
            if ((lo | hi) == 0u) return nullptr;
            constexpr std::size_t mask = kUuidCap - 1u;
            std::size_t idx = hashUuid(lo, hi) & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                const auto& s = uuidSlots[idx];
                if (s.gen != curGen || ((s.lo | s.hi) == 0u))
                {
                    return nullptr;
                }
                if (s.lo == lo && s.hi == hi)
                {
                    return &s;
                }
                idx = (idx + 1u) & mask;
            }
            return nullptr;
        }

        std::uint16_t findUuid(const LLUUID& id) const noexcept
        {
            const UuidSlot* s = findUuidSlot(id);
            return s ? s->decIdx : 0u;
        }

        LLViewerObject* findObjectByUuid(const LLUUID& id) const noexcept
        {
            const UuidSlot* s = findUuidSlot(id);
            return s ? s->objPtr : nullptr;
        }

        std::uint16_t findByAvatar(const LLVOAvatar* av) const noexcept
        {
            return findPtr(avPtrSlots, av);
        }

        std::uint16_t findByAvatarLocalId(U32 avLocalId) const noexcept
        {
            return findU32(avLocalIdSlots, avLocalId);
        }

        std::uint16_t findByObjLocalId(U32 objLocalId) const noexcept
        {
            const std::uint16_t d = findU32(objLocalIdSlots, objLocalId);
            return (d != 0u) ? d : findU32(avLocalIdSlots, objLocalId);
        }

        std::uint16_t resolveDrawInfoOwnerDecisionIdx(
            const LLDrawInfo* info,
            U32 callerObjLocalId = 0u,
            U32 descOwnerAvatarLocalId = 0u) const noexcept
        {
            if (info && info->mAvatar.notNull())
            {
                const std::uint16_t d = findPtr(avPtrSlots, info->mAvatar.get());
                if (d != 0u) return d;
            }
            if (info && info->mFiredodoOwnerID.notNull())
            {
                const std::uint16_t d = findUuid(info->mFiredodoOwnerID);
                if (d != 0u) return d;
            }
            if (descOwnerAvatarLocalId != 0u)
            {
                const std::uint16_t d = findU32(avLocalIdSlots, descOwnerAvatarLocalId);
                if (d != 0u) return d;
            }
            if (callerObjLocalId != 0u)
            {
                const std::uint16_t d = findByObjLocalId(callerObjLocalId);
                if (d != 0u) return d;
            }
            if (info && info->mModelMatrix != nullptr)
            {
                const std::uint16_t d = findPtr(matPtrSlots, info->mModelMatrix);
                if (d != 0u) return d;
            }
            if (info && info->mVertexBuffer.notNull())
            {
                const std::uint16_t d = findPtr(vboPtrSlots, info->mVertexBuffer.get());
                if (d != 0u) return d;
            }
            return 0u;
        }
    };

    struct CrowdImpostorBillboardBounds
    {
        float centerOffsetZ = 0.05f;
        float halfWidth = 0.65f;
        float halfHeight = 1.10f;
    };

    struct CrowdAvatarRezCacheSlot
    {
        std::uint64_t rezEpochSig = 0u;
        std::uint64_t rezFastMetaSig = 0u;
        U32 cachedFrame = 0u;
        U32 cachedTexCommitSerial = 0u;
        bool valid = false;
        bool cachedRezzed = false;
        bool isSelf = false;
        bool testFullRezStatus = false;
    };

    inline constexpr U32 kCrowdRezAppearanceCacheTtlFrames = 24u;
    inline constexpr U32 kCrowdReadyTexAllReadyVerifyTtlFrames = 32u;

    inline std::uint32_t computeCrowdAvatarUuidStagger(
        std::uint64_t uuidLo,
        std::uint64_t uuidHi,
        std::uint32_t modulus) noexcept
    {
        if (modulus <= 1u)
        {
            return 0u;
        }
        std::uint64_t h = uuidLo ^ (uuidHi * 0x9e3779b97f4a7c15ULL);
        h ^= h >> 33u;
        h *= 0xff51afd7ed558ccdULL;
        h ^= h >> 33u;
        return static_cast<std::uint32_t>(h % static_cast<std::uint64_t>(modulus));
    }

    inline bool shouldReuseAvatarRezAppearanceCache(
        const CrowdAvatarRezCacheSlot& slot,
        std::uint64_t uuidLo,
        std::uint64_t uuidHi,
        std::uint64_t curRezEpochSig,
        U32 frameNum,
        U32 curTexCommitSerial,
        bool curIsSelf,
        bool curTestFullRezStatus,
        bool ignoreGlobalTexCommitSerial = false) noexcept
    {
        // Always re-evaluate immediately if uncached or previously unrezzed (false)
        // so rez transitions have zero stale cloud delay.
        if (!slot.valid || !slot.cachedRezzed)
        {
            return false;
        }
        if (slot.isSelf != curIsSelf ||
            slot.testFullRezStatus != curTestFullRezStatus ||
            slot.rezEpochSig != curRezEpochSig ||
            (!ignoreGlobalTexCommitSerial && slot.cachedTexCommitSerial != curTexCommitSerial))
        {
            return false;
        }
        if (frameNum < slot.cachedFrame ||
            (frameNum - slot.cachedFrame) >= kCrowdRezAppearanceCacheTtlFrames)
        {
            return false;
        }
        if (frameNum == slot.cachedFrame)
        {
            return true;
        }
        const U32 stagger = computeCrowdAvatarUuidStagger(
            uuidLo, uuidHi, kCrowdRezAppearanceCacheTtlFrames);
        return ((frameNum + stagger) % kCrowdRezAppearanceCacheTtlFrames) != 0u;
    }

    inline bool shouldRescanAvatarReadyTexturesNow(
        U32 frameNum,
        U32 lastScanFrame,
        std::uint64_t lastAttSig,
        std::uint64_t curAttSig,
        U32 cachedReadyTexCount,
        U32 cachedTotalTexCount,
        U32 lastCommitSerial,
        U32 curCommitSerial,
        std::uint64_t uuidLo,
        std::uint64_t uuidHi,
        bool basePolicyScanDue) noexcept
    {
        if (lastScanFrame == 0u || frameNum < lastScanFrame || lastAttSig == 0u || lastAttSig != curAttSig)
        {
            return true;
        }
        if (cachedReadyTexCount >= cachedTotalTexCount)
        {
            if (frameNum == lastScanFrame)
            {
                return false;
            }
            if ((frameNum - lastScanFrame) >= kCrowdReadyTexAllReadyVerifyTtlFrames)
            {
                return true;
            }
            const U32 stagger = computeCrowdAvatarUuidStagger(
                uuidLo, uuidHi, kCrowdReadyTexAllReadyVerifyTtlFrames);
            return ((frameNum + stagger) % kCrowdReadyTexAllReadyVerifyTtlFrames) == 0u;
        }
        if (curCommitSerial != lastCommitSerial)
        {
            return true;
        }
        return basePolicyScanDue;
    }

    struct CrowdAvatarImpostorRecord
    {
        std::uint64_t uuidLo = 0u;
        std::uint64_t uuidHi = 0u;
        U32 activeSlot = 0xFFFFFFFFu;
        U32 activeEpoch = 0u;
        U32 pendingSlot = 0xFFFFFFFFu;
        U32 pendingEpoch = 0u;
        U32 pendingScheduledFrame = 0u;
        U32 desiredEpoch = 1u;
        U32 rejectedIncompleteEpoch = 0u;
        std::uint64_t lastAppearanceHash = 0u;
        std::uint64_t lastBakePoseHash = 0u;
        U32 lastBakeFrame = 0u;
        U32 lastUnreadyRebakeFrame = 0u;
        U32 stationaryFrames = 0u;
        U32 lastSeenFrame = 0u;
        bool hasLastPos = false;
        std::array<float, 3> lastWorldPos{0.0f, 0.0f, 0.0f};
        std::array<float, 3> prevCenterWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> lastBakeCamDir{1.0f, 0.0f, 0.0f};
        std::array<float, 3> lastBakeCamUp{0.0f, 0.0f, 1.0f};
        float lastBakeDist = 0.0f;
        // Round 75: Pending GPU bake camera basis — committed into lastBakeCamDir/Up/Dist ONLY when
        // pendingSlot actually promotes to activeSlot so rejected bakes never corrupt the active angle.
        std::array<float, 3> pendingBakeCamDir{1.0f, 0.0f, 0.0f};
        std::array<float, 3> pendingBakeCamUp{0.0f, 0.0f, 1.0f};
        float pendingBakeDist = 0.0f;
        std::uint64_t pendingBakePoseHash = 0u;
        U32 activeBakeDrawCount = 0u;
        U32 pendingBakeDrawCount = 0u;
        bool hasPendingBakeCameraBasis = false;
        bool pendingBakeWasCameraAngleOnly = false;
        CrowdImpostorBillboardBounds activeBounds;
        CrowdImpostorBillboardBounds pendingBounds;
        float smoothedFade01 = 0.0f;
        bool wasImpostorMode = false;
        bool hasImpostorModeHistory = false;
        U32 lastImpostorModeChangeFrame = 0u;
        double firstSeenElapsedSec = 0.0;
        bool wasJellyDoll = false;
        U64 lastBakeTexCommitSerial = 0u;
        U32 lastBakeReadyTexCount = 0u;
        U32 cachedReadyTexCount = 0u;
        U32 cachedTotalTexCount = 0u;
        U32 lastReadyTexScanFrame = 0u;
        U32 lastReadyTexCommitSerial = 0u;
        std::uint64_t lastReadyTexAttSig = 0u;
        std::array<CrowdAvatarRezCacheSlot, 2u> rezAppearanceCache{};
        U32 lastObservedReadyFaceCount = 0u;
        U32 lastObservedReadyAttObjCount = 0u;
        U32 cachedRiggedVertCount = 0u;
        U32 incompleteTexRebakeStreak = 0u;
        U32 incompleteMeshRebakeStreak = 0u;
        U32 preBakeUnsuppressFrame = 0u;
        bool hasBakeCameraBasis = false;
        bool lastObservedUnreadyTextures = false;
        bool lastObservedIncompleteMesh = false;
        bool rejectedIncompleteTextures = false;
        bool rejectedIncompleteMesh = false;
        U32 uploadCapContinueUntilFrame = 0u;
        U32 uploadCapAbortStreak = 0u;
        U32 uploadCapBackoffUntilFrame = 0u;
        bool hasAsyncTransitionHoldStart = false;
        U32 asyncTransitionHoldStartFrame = 0u;
    };

    struct CrowdAvatarImpostorTracker
    {
        struct AtlasSlotOwner
        {
            std::uint64_t uuidLo = 0u;
            std::uint64_t uuidHi = 0u;
            U32 lastTouchFrame = 0u;
            bool inUse = false;
        };

        struct UuidKey
        {
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
            bool operator==(const UuidKey& o) const noexcept { return lo == o.lo && hi == o.hi; }
        };

        struct UuidKeyHash
        {
            std::size_t operator()(const UuidKey& k) const noexcept
            {
                std::uint64_t h = k.lo ^ (k.hi * 0x9e3779b97f4a7c15ULL);
                h ^= h >> 33u;
                h *= 0xff51afd7ed558ccdULL;
                h ^= h >> 33u;
                return static_cast<std::size_t>(h);
            }
        };

        std::array<AtlasSlotOwner, kFiredodoAvatarImpostorMaxSlots> slots{};
        std::vector<CrowdAvatarImpostorRecord> records;
        std::unordered_map<UuidKey, std::size_t, UuidKeyHash> mRecordIndexById;

        void rebuildRecordIndex() noexcept
        {
            mRecordIndexById.clear();
            mRecordIndexById.reserve(records.size());
            for (std::size_t i = 0u; i < records.size(); ++i)
            {
                mRecordIndexById[UuidKey{records[i].uuidLo, records[i].uuidHi}] = i;
            }
        }

        void resetAll() noexcept
        {
            for (U32 si = 0u; si < kFiredodoAvatarImpostorMaxSlots; ++si)
            {
                if (slots[si].inUse)
                {
                    firedodoInvalidateD3D12AvatarImpostorSlot(si);
                }
                slots[si] = AtlasSlotOwner{};
            }
            records.clear();
            mRecordIndexById.clear();
        }

        const CrowdAvatarImpostorRecord* findPtr(std::uint64_t lo, std::uint64_t hi) const noexcept
        {
            const auto it = mRecordIndexById.find(UuidKey{lo, hi});
            if (it != mRecordIndexById.end())
            {
                const std::size_t idx = it->second;
                if (idx < records.size() && records[idx].uuidLo == lo && records[idx].uuidHi == hi)
                {
                    return &records[idx];
                }
            }
            if (mRecordIndexById.size() != records.size())
            {
                for (const auto& r : records)
                {
                    if (r.uuidLo == lo && r.uuidHi == hi)
                    {
                        return &r;
                    }
                }
            }
            return nullptr;
        }

        CrowdAvatarImpostorRecord* findMutablePtr(std::uint64_t lo, std::uint64_t hi) noexcept
        {
            if (mRecordIndexById.size() != records.size())
            {
                rebuildRecordIndex();
            }
            const auto it = mRecordIndexById.find(UuidKey{lo, hi});
            if (it != mRecordIndexById.end())
            {
                const std::size_t idx = it->second;
                if (idx < records.size() && records[idx].uuidLo == lo && records[idx].uuidHi == hi)
                {
                    return &records[idx];
                }
                rebuildRecordIndex();
                const auto it2 = mRecordIndexById.find(UuidKey{lo, hi});
                if (it2 != mRecordIndexById.end() && it2->second < records.size())
                {
                    return &records[it2->second];
                }
            }
            return nullptr;
        }

        CrowdAvatarImpostorRecord& findOrCreate(std::uint64_t lo, std::uint64_t hi)
        {
            if (CrowdAvatarImpostorRecord* existing = findMutablePtr(lo, hi))
            {
                return *existing;
            }
            CrowdAvatarImpostorRecord rec{};
            rec.uuidLo = lo;
            rec.uuidHi = hi;
            const std::size_t newIdx = records.size();
            records.push_back(rec);
            mRecordIndexById.emplace(UuidKey{lo, hi}, newIdx);
            return records.back();
        }

        bool eraseRecord(std::uint64_t lo, std::uint64_t hi) noexcept
        {
            if (mRecordIndexById.size() != records.size())
            {
                rebuildRecordIndex();
            }
            const auto it = mRecordIndexById.find(UuidKey{lo, hi});
            if (it == mRecordIndexById.end())
            {
                return false;
            }
            const std::size_t idx = it->second;
            mRecordIndexById.erase(it);
            if (idx < records.size())
            {
                releaseSlot(records[idx].activeSlot);
                releaseSlot(records[idx].pendingSlot);
                const std::size_t lastIdx = records.size() - 1u;
                if (idx != lastIdx)
                {
                    records[idx] = records[lastIdx];
                    mRecordIndexById[UuidKey{records[idx].uuidLo, records[idx].uuidHi}] = idx;
                }
                records.pop_back();
            }
            return true;
        }

        void releaseSlot(U32 slotIdx) noexcept
        {
            if (slotIdx < kFiredodoAvatarImpostorMaxSlots)
            {
                slots[slotIdx] = AtlasSlotOwner{};
                firedodoInvalidateD3D12AvatarImpostorSlot(slotIdx);
            }
        }

        void touchSlot(U32 slotIdx, std::uint64_t lo, std::uint64_t hi, U32 frameNum) noexcept
        {
            if (slotIdx < kFiredodoAvatarImpostorMaxSlots)
            {
                slots[slotIdx].inUse = true;
                slots[slotIdx].uuidLo = lo;
                slots[slotIdx].uuidHi = hi;
                slots[slotIdx].lastTouchFrame = frameNum;
            }
        }

        U32 allocateSlot(std::uint64_t lo, std::uint64_t hi, U32 frameNum, U32 preserveSlot) noexcept
        {
            for (U32 si = 0u; si < kFiredodoAvatarImpostorMaxSlots; ++si)
            {
                if (si != preserveSlot && !slots[si].inUse)
                {
                    slots[si].inUse = true;
                    slots[si].uuidLo = lo;
                    slots[si].uuidHi = hi;
                    slots[si].lastTouchFrame = frameNum;
                    return si;
                }
            }
            U32 oldestSlot = 0xFFFFFFFFu;
            U32 oldestFrame = UINT32_MAX;
            for (U32 si = 0u; si < kFiredodoAvatarImpostorMaxSlots; ++si)
            {
                if (si == preserveSlot) continue;
                // RC-IMP-3: NEVER evict a slot touched this frame (lastTouchFrame == frameNum).
                if (slots[si].lastTouchFrame < frameNum && slots[si].lastTouchFrame < oldestFrame)
                {
                    oldestFrame = slots[si].lastTouchFrame;
                    oldestSlot = si;
                }
            }
            if (oldestSlot == 0xFFFFFFFFu)
            {
                return 0xFFFFFFFFu;
            }
            if (oldestSlot < kFiredodoAvatarImpostorMaxSlots)
            {
                const std::uint64_t evLo = slots[oldestSlot].uuidLo;
                const std::uint64_t evHi = slots[oldestSlot].uuidHi;
                if ((evLo | evHi) != 0u)
                {
                    sFas18Telemetry.impostorSlotEvictionsWhileActiveTotal.fetch_add(1u, std::memory_order_relaxed);
                }
                if (CrowdAvatarImpostorRecord* evRec = findMutablePtr(evLo, evHi))
                {
                    if (evRec->activeSlot == oldestSlot)
                    {
                        evRec->activeSlot = 0xFFFFFFFFu;
                        evRec->activeEpoch = 0u;
                    }
                    if (evRec->pendingSlot == oldestSlot)
                    {
                        evRec->pendingSlot = 0xFFFFFFFFu;
                        evRec->pendingEpoch = 0u;
                    }
                }
                firedodoInvalidateD3D12AvatarImpostorSlot(oldestSlot);
                slots[oldestSlot].inUse = true;
                slots[oldestSlot].uuidLo = lo;
                slots[oldestSlot].uuidHi = hi;
                slots[oldestSlot].lastTouchFrame = frameNum;
            }
            return oldestSlot;
        }

        void pruneStale(U32 frameNum) noexcept
        {
            std::size_t writeIdx = 0u;
            for (std::size_t i = 0u; i < records.size(); ++i)
            {
                auto& r = records[i];
                if (frameNum > r.lastSeenFrame + 300u)
                {
                    releaseSlot(r.activeSlot);
                    releaseSlot(r.pendingSlot);
                    mRecordIndexById.erase(UuidKey{r.uuidLo, r.uuidHi});
                    continue;
                }
                if (writeIdx != i)
                {
                    records[writeIdx] = r;
                    mRecordIndexById[UuidKey{r.uuidLo, r.uuidHi}] = writeIdx;
                }
                ++writeIdx;
            }
            records.resize(writeIdx);
            if (mRecordIndexById.size() != records.size())
            {
                rebuildRecordIndex();
            }
        }
    };

    struct D3D12SuppressedAvatarSnapshot
    {
        static constexpr std::size_t kTableCapPow2 = 2048u;
        static constexpr std::size_t kMaxProbe = 32u;

        struct UuidEntry
        {
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
        };

        std::array<std::array<UuidEntry, kTableCapPow2>, 2u> buffers{};
        std::atomic<std::uint32_t> activeBufferIdx{0u};
        std::atomic<std::uint64_t> publishedFrame{0u};
        std::atomic<bool> hasSnapshot{false};

        static std::size_t hashUuid(std::uint64_t lo, std::uint64_t hi) noexcept
        {
            std::uint64_t h = lo ^ (hi * 0x9e3779b97f4a7c15ULL);
            h ^= h >> 33u;
            h *= 0xff51afd7ed558ccdULL;
            h ^= h >> 33u;
            return static_cast<std::size_t>(h);
        }

        void clear() noexcept
        {
            hasSnapshot.store(false, std::memory_order_release);
            publishedFrame.store(0u, std::memory_order_relaxed);
        }

        void beginWriteBuffer(std::uint32_t& outWriteIdx) noexcept
        {
            const std::uint32_t cur = activeBufferIdx.load(std::memory_order_relaxed) & 1u;
            outWriteIdx = cur ^ 1u;
            buffers[outWriteIdx].fill(UuidEntry{});
        }

        void insertIntoWriteBuffer(std::uint32_t writeIdx, const LLUUID& id) noexcept
        {
            if (id.isNull())
            {
                return;
            }
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
            std::memcpy(&lo, id.mData, 8u);
            std::memcpy(&hi, id.mData + 8u, 8u);
            if ((lo | hi) == 0u)
            {
                return;
            }
            auto& tbl = buffers[writeIdx & 1u];
            constexpr std::size_t mask = kTableCapPow2 - 1u;
            std::size_t idx = hashUuid(lo, hi) & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                auto& e = tbl[idx];
                if (((e.lo | e.hi) == 0u) || (e.lo == lo && e.hi == hi))
                {
                    e.lo = lo;
                    e.hi = hi;
                    return;
                }
                idx = (idx + 1u) & mask;
            }
        }

        void publishWriteBuffer(std::uint32_t writeIdx, std::uint64_t frameIndex) noexcept
        {
            publishedFrame.store(frameIndex, std::memory_order_relaxed);
            activeBufferIdx.store(writeIdx & 1u, std::memory_order_release);
            hasSnapshot.store(true, std::memory_order_release);
        }

        bool contains(const LLUUID& id, std::uint64_t currentFrameHint) const noexcept
        {
            if (id.isNull() || !hasSnapshot.load(std::memory_order_acquire))
            {
                return false;
            }
            const std::uint64_t pubFrame = publishedFrame.load(std::memory_order_relaxed);
            if (currentFrameHint > pubFrame + 8u && pubFrame != 0u)
            {
                return false;
            }
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
            std::memcpy(&lo, id.mData, 8u);
            std::memcpy(&hi, id.mData + 8u, 8u);
            if ((lo | hi) == 0u)
            {
                return false;
            }
            const auto& tbl = buffers[activeBufferIdx.load(std::memory_order_acquire) & 1u];
            constexpr std::size_t mask = kTableCapPow2 - 1u;
            std::size_t idx = hashUuid(lo, hi) & mask;
            for (std::size_t pr = 0u; pr < kMaxProbe; ++pr)
            {
                const auto& e = tbl[idx];
                if ((e.lo | e.hi) == 0u)
                {
                    return false;
                }
                if (e.lo == lo && e.hi == hi)
                {
                    return true;
                }
                idx = (idx + 1u) & mask;
            }
            return false;
        }
    };

    extern D3D12SuppressedAvatarSnapshot sSuppressedAvatarSnapshot;
    // Round 135: Lock-free snapshot of settled Animated Merged 3D Avatar Proxies whose 3D attachment
    // subtrees (pipeline stateSort, LLSpatialBridge, LLVOVolume, LLDrawable, flexi, tex-anim,
    // rebuildRiggedAttachments) are suppressed while their avatar skeleton keeps animating at 2..4f cadence.
    extern D3D12SuppressedAvatarSnapshot sSettledAnimatedProxySnapshot;

    // Mutated strictly on the Main Thread outside parallelFor barriers; read-only inside parallelFor.
    extern std::vector<FrameAvatarDecisionEntry> sRoFrameAvatarDecisions;
    extern std::vector<std::vector<BakedStep2aReplayDraw>> sRoFrameAvatarBakeReplays;
    extern RoFrameAttachmentOwnerTable sRoFrameAttachmentOwners;
    extern CrowdAvatarImpostorTracker sCrowdImpostorTracker;

    // Fas 19 worker-safe dual-key wanted-by-visible-alpha/mask marker (marks explicit key, native handle, and LLViewerTexture* identity).
    inline U32 markDualKeyVisibleAlphaOrMask(const LLViewerTexture* tex, U64 explicitKey, U32 frameNum) noexcept
    {
        U32 newlyMarked = 0u;
        auto markOne = [&](U64 k) noexcept {
            if (k == 0u) return;
            if (!firedodoIsD3D12TextureWantedByVisibleAlphaOrMask(k, frameNum))
            {
                ++newlyMarked;
            }
            firedodoMarkD3D12TextureWantedByVisibleAlphaOrMask(k, frameNum);
        };
        markOne(explicitKey);
        if (tex)
        {
            const U64 nativeKey = tex->getNativeCopyTextureResource();
            if (nativeKey != 0u && nativeKey != explicitKey)
            {
                markOne(nativeKey);
            }
            const U64 ptrKey = static_cast<U64>(reinterpret_cast<std::uintptr_t>(tex));
            if (ptrKey != 0u && ptrKey != explicitKey && ptrKey != nativeKey)
            {
                markOne(ptrKey);
            }
        }
        return newlyMarked;
    }

    // Camera-independent quantized world transform hash for static-arena shadow caching.
    inline U64 computeStaticWorldTransformHash(
        float r00, float r01, float r02, float wx,
        float r10, float r11, float r12, float wy,
        float r20, float r21, float r22, float wz) noexcept
    {
        auto quantize = [](float v) noexcept -> U64 {
            if (!std::isfinite(v))
            {
                return 0u;
            }
            if (std::fabs(v) >= 1.0e11f)
            {
                U32 bits = 0u;
                std::memcpy(&bits, &v, sizeof(bits));
                return static_cast<U64>(bits);
            }
            return static_cast<U64>(static_cast<std::int64_t>(std::llround(static_cast<double>(v) * 10000.0)));
        };
        const float vals[12] = {r00, r01, r02, wx, r10, r11, r12, wy, r20, r21, r22, wz};
        U64 h = 14695981039346656037ULL;
        for (float v : vals)
        {
            U64 k = quantize(v);
            k = (k ^ (k >> 30u)) * 0xBF58476D1CE4E5B9ULL;
            k = (k ^ (k >> 27u)) * 0x94D049BB133111EBULL;
            k ^= (k >> 31u);
            h ^= k;
            h *= 1099511628211ULL;
        }
        return (h == 0u) ? 1u : h;
    }

    inline U64 computeStaticWorldTransformHashFromSliceMm(
        const F32* mm,
        bool usesModelOrigin,
        const std::array<float, 3>& refOrigin) noexcept
    {
        if (mm)
        {
            const float wx = usesModelOrigin
                ? mm[12]
                : (mm[0] * refOrigin[0] + mm[4] * refOrigin[1] + mm[8]  * refOrigin[2] + mm[12]);
            const float wy = usesModelOrigin
                ? mm[13]
                : (mm[1] * refOrigin[0] + mm[5] * refOrigin[1] + mm[9]  * refOrigin[2] + mm[13]);
            const float wz = usesModelOrigin
                ? mm[14]
                : (mm[2] * refOrigin[0] + mm[6] * refOrigin[1] + mm[10] * refOrigin[2] + mm[14]);
            return computeStaticWorldTransformHash(
                mm[0], mm[4], mm[8],  wx,
                mm[1], mm[5], mm[9],  wy,
                mm[2], mm[6], mm[10], wz);
        }
        return computeStaticWorldTransformHash(
            1.0f, 0.0f, 0.0f, refOrigin[0],
            0.0f, 1.0f, 0.0f, refOrigin[1],
            0.0f, 0.0f, 1.0f, refOrigin[2]);
    }

    inline bool isDrawableMovingShadowState(const LLDrawable* d) noexcept
    {
        if (d == nullptr || d->isDead())
        {
            return false;
        }
        if (d->isState(LLDrawable::ON_MOVE_LIST | LLDrawable::MOVE_UNDAMPED | LLDrawable::EARLY_MOVE | LLDrawable::ANIMATED_CHILD))
        {
            return true;
        }
        const LLViewerObject* vo = d->getVObj();
        if (vo == nullptr || vo->isDead())
        {
            return false;
        }
        const LLPCode pcode = vo->getPCode();
        if (pcode == LL_PCODE_LEGACY_TREE || pcode == LL_PCODE_TREE_NEW)
        {
            return true;
        }
        if (vo->isAnimatedObject() || vo->getAngularVelocity().magVecSquared() > 1e-6f)
        {
            return true;
        }
        if (pcode == LL_PCODE_VOLUME)
        {
            const auto* vov = static_cast<const LLVOVolume*>(vo);
            if (vov->isFlexibleFast() || vov->mTextureAnimp != nullptr)
            {
                return true;
            }
        }
        return false;
    }

    struct FrameTrackedVelocityDraw
    {
        std::size_t drawIndex = 0u;
        std::uint64_t velocityKey = 0u;
    };

} // namespace firedodo_d3d12_scene
