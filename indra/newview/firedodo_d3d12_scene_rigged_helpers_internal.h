// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_rigged_helpers_internal.h
 * @brief Rigged bind diagnostics, arena span coalescing, bone palette hashes, and Phase 14/Fas 17 helpers (M4a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_rigged_bind_diagnostics.h"
#include "llcontrolavatar.h"
#include "llvoavatar.h"
#include "llviewerobject.h"
#include "llvovolume.h"
#include "lldrawable.h"
#include "llmeshrepository.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

struct FiredodoSwapRiggedBindVertex64
{
    float pos[3];
    std::uint32_t colorPacked;
    float norm[3];
    std::uint32_t jointsPacked;
    float uv[2];
    std::uint32_t pad[2];
    float weights[4];
};
static_assert(sizeof(::FiredodoSwapRiggedBindVertex64) == 64u, "FiredodoSwapRiggedBindVertex64 must be 64 bytes");

namespace firedodo_d3d12_scene
{
    constexpr U32 kSceneMatFlagUnlitFullbright = (1u << 20);
    constexpr U32 kFiredodoGpuSkinnedArenaFlag = (1u << 24);
    constexpr U32 kSceneRiggedNoShadowFlag = (1u << 30);
    // Round 37: FIREDODO_D3D12_RIGGED_ARENA_CAP_DIVISOR=N (2-1000, read once at startup, tests
    // only) divides the three rigged arena caps below by N, so the small avatars of a fixture fill
    // the arenas the way a club does. Unset or out of range keeps the full caps.
    // The skinned output arena holds one slot per drawn rigged slice, so it never needs more
    // vertices than the bind arena. Its cap was 6M: in the R35 club the drawn avatars alone took
    // about 4-6M vertices (generated LOD levels plus the own avatar), the arena was reset 1-16
    // times per 600 frames and parts that found no slot were not drawn. It now has the bind cap.
    // Round 147: SL rigged mesh attachments average 4.5-4.7 indices/vertex (not 4.0). With a 40M
    // index cap, 7.2-7.7M live club vertices hit 34-36M live indices (~90% of the index cap) while
    // vertices were only ~72% full, triggering 21 hard=1 compactions + 6,715 Pass-3 evictions +
    // 44 MB re-upload storms during club walking. Raising kMaxRiggedBindArenaIndices to 56M aligns
    // index headroom with the 10M vertex cap (ReservedRiggedIB commits 16 MB tiles on demand, so
    // lighter scenes use 0 extra VRAM).
    U32 riggedArenaCapDivisor() noexcept;
    inline const U32 kMaxRiggedBindArenaVerts = 10000000u / riggedArenaCapDivisor();
    inline const U32 kMaxRiggedBindArenaIndices = 56000000u / riggedArenaCapDivisor();
    inline const U32 kMaxGpuSkinnedOutputVerts = 10000000u / riggedArenaCapDivisor();
    // Paket C: Runtime VRAM-adaptive rigged arena ceilings (16M verts / 76M indices / 16M skinned
    // on >=12 GB GPUs; keeps 10M / 56M / 10M on 8 GB GPUs and whenever CAP_DIVISOR is active).
    // Reserved D3D12 arenas commit 16-32 MiB tiles on demand, so lighter scenes use zero extra VRAM.
    U32 riggedArenaEffectiveVertCap() noexcept;
    U32 riggedArenaEffectiveIndexCap() noexcept;
    U32 riggedArenaEffectiveSkinnedCap() noexcept;
    // Round 38: the top of the bind arena that only the own avatar's slices may use. In the R37
    // club others filled the arena to its cap and took the space freed by compactions first, so
    // the own avatar could not place a 42,832-vertex slice for about 8 minutes.
    inline const U32 kSelfRiggedBindReserveVerts = 262144u / riggedArenaCapDivisor();
    inline const U32 kSelfRiggedBindReserveIndices = 1048576u / riggedArenaCapDivisor();
    constexpr U32 kMaxRiggedBindUploadVertsPerFrame = 1048576u;
    constexpr U64 kMaxRiggedBindUploadBytesPerFrame = 48ull * 1024ull * 1024ull;
    constexpr U32 kMaxBakeBurstBindUploadVertsPerFrame = 196608u;
    constexpr U64 kMaxBakeBurstBindUploadBytesPerFrame = 12ull * 1024ull * 1024ull;
    constexpr U32 kSteadyRiggedBindUploadVertsPerFrame = 131072u;
    constexpr U64 kSteadyRiggedBindUploadBytesPerFrame = 3ull * 1024ull * 1024ull;
    constexpr U64 kMaxRetainedRiggedCpuStagingHeapBytes = 24ull * 1024ull * 1024ull;
    constexpr U32 kMaxEmergencyCpuSkinnedVertsPerFrame = 16384u;
    constexpr U32 kImpostorBindRetentionFrames = 1800u;
    constexpr U32 kOffFrustumNear3DRetentionFrames = 600u;
    // Round 46: immediate neighbors standing next to the user's own avatar (<= 14 m) stay warm
    // across 1-2 minutes of zooming into a distant cluster so pressing Esc snaps back instantly.
    constexpr U32 kOffFrustumSelfAnchorRetentionFrames = 3600u;
    constexpr float kSelfAnchorRetainMetersSq = 14.0f * 14.0f;
    constexpr U32 kCameraSnapBackBurstFrames = 24u;
    inline thread_local U32 sRiggedCameraJumpBurstFrames = kCameraSnapBackBurstFrames + 1u;
    inline void advanceRiggedCameraJumpBurst(bool snappedBackToSelf) noexcept
    {
        if (snappedBackToSelf)
        {
            sRiggedCameraJumpBurstFrames = 0u;
        }
        else if (sRiggedCameraJumpBurstFrames <= kCameraSnapBackBurstFrames)
        {
            ++sRiggedCameraJumpBurstFrames;
        }
    }
    inline bool isRiggedCameraJumpBurstActive() noexcept
    {
        return sRiggedCameraJumpBurstFrames <= kCameraSnapBackBurstFrames;
    }
    constexpr U64 kImpostorBindRetentionBytes = 512ull * 1024ull * 1024ull;
    constexpr U32 kImpostorBindRetentionSlices = 12288u;
    constexpr bool kRetainBindFromPartialImpostorBakes = true;
    constexpr bool kCacheAttachmentOwnerHierarchy = true;
    inline constexpr U32 kRetiredArenaSpanSafeDelayFrames = 6u;

    using RiggedBindMiss = firedodo_rigged_bind_diagnostics::Reason;
    using RiggedBindPressure = firedodo_rigged_bind_diagnostics::PressureCause;
    struct RiggedBindMissCause
    {
        RiggedBindMiss reason = RiggedBindMiss::Other;
        RiggedBindPressure pressure = RiggedBindPressure::None;
    };
    struct RiggedBindMissTotal
    {
        U32 slices = 0;
        U64 bytes = 0;
    };
    using RiggedBindMissTotals = std::array<RiggedBindMissTotal, static_cast<std::size_t>(RiggedBindMiss::Count)>;
    using RiggedBindPressureTotals =
        std::array<RiggedBindMissTotal, static_cast<std::size_t>(RiggedBindPressure::Count) - 1u>;

    // Keep only evidence about discarded allocations. These keys are never used
    // to resolve render data. A new or untracked identity is reported as first observed.
    class RiggedBindMissHistory
    {
        struct Entry
        {
            U64 key = 0;
            U64 serial = 0;
            LLUUID owner;
            U32 epoch = 0;
            U32 frame = 0;
            RiggedBindMissCause cause;
        };
        static constexpr std::size_t kBucketCount = 4096;
        std::array<std::array<Entry, 4>, kBucketCount> mEntries{};

        auto& bucket(U64 key) noexcept
        {
            return mEntries[(key ^ (key >> 32u)) & (kBucketCount - 1u)];
        }

    public:
        void clear() noexcept
        {
            for (auto& slots : mEntries)
            {
                for (auto& slot : slots) slot.serial = 0;
            }
        }

        void remember(U64 key, U64 serial, const LLUUID& owner, U32 epoch, U32 frame, RiggedBindMissCause cause) noexcept
        {
            if (serial == 0 || owner.isNull()) return;
            auto& slots = bucket(key);
            Entry* replacement = &slots.front();
            for (auto& slot : slots)
            {
                if (slot.key == key && slot.serial == serial && slot.owner == owner)
                {
                    replacement = &slot;
                    break;
                }
                if (replacement->serial != 0 &&
                    (slot.serial == 0 || frame - slot.frame > frame - replacement->frame)) replacement = &slot;
            }
            *replacement = {key, serial, owner, epoch, frame, cause};
        }

        RiggedBindMissCause consume(U64 key, U64 serial, const LLUUID& owner, U32 epoch) noexcept
        {
            if (serial == 0 || owner.isNull()) return {};
            for (auto& slot : bucket(key))
            {
                if (slot.key == key && slot.serial == serial && slot.owner == owner)
                {
                    const auto cause = slot.epoch != epoch
                        ? RiggedBindMissCause{RiggedBindMiss::GeometryChanged} : slot.cause;
                    slot.serial = 0;
                    return cause;
                }
            }
            return {RiggedBindMiss::FirstObserved};
        }
    };

    struct RetiredRiggedArenaSpan
    {
        U32 offset = 0u;
        U32 count = 0u;
        U32 retiredFrame = 0u;
    };

    template <typename PtrT>
    struct ScopedResetSlotPtr
    {
        PtrT*& slot;
        ~ScopedResetSlotPtr() noexcept { slot = nullptr; }
    };

    struct FastProbeVolCand
    {
        const LLVOVolume* object = nullptr;
        LLVector3 position;
        LLVector3 scale;
        float distance = 0.0f;
    };

    void setTlsViewerObjCallback(void* ctx, void (*fn)(void*, LLViewerObject*) noexcept) noexcept;
    void clearTlsViewerObjCallback() noexcept;
    void invokeTlsViewerObjCallback(LLDrawable* d) noexcept;

    struct ScopedTlsViewerObjCallback
    {
        template <typename Fn>
        explicit ScopedTlsViewerObjCallback(Fn& fn) noexcept
        {
            setTlsViewerObjCallback(&fn, [](void* ctx, LLViewerObject* obj) noexcept {
                (*static_cast<Fn*>(ctx))(obj);
            });
        }

        ~ScopedTlsViewerObjCallback() noexcept
        {
            clearTlsViewerObjCallback();
        }

        static void onDrawable(LLDrawable* d) noexcept
        {
            invokeTlsViewerObjCallback(d);
        }
    };

    struct FrameAvatarSkinPaletteEntry
    {
        const LLVOAvatar* avatarPtr = nullptr;
        const LLMeshSkinInfo* skinInfoPtr = nullptr;
        U64 skinKey = 0u;
        std::size_t invBindCount = 0u;
        U32 gen = 0u;
        const LLMatrix4a* palettePtr = nullptr;
        U32 paletteJointCount = 0u;
        U64 skinHash = 0u;
        std::uint64_t historyKey = 0u;
        std::uint64_t palettePoseHash = 0u;
        std::uint64_t exactPoseHash = 0u;
        std::uint64_t cachedHistExactPoseHash = 0u;
        std::uint64_t cachedHistPoseHash = 0u;
        U32 cachedHistJointCount = 0u;
        std::array<float, 3> cachedHistPelvisWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> cachedHistRootWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> cachedHistJointWorldMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> cachedHistJointWorldMax{0.0f, 0.0f, 0.0f};
        std::array<float, 3> pelvisWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> rootWorld{0.0f, 0.0f, 0.0f};
        std::array<float, 3> anchorJumpDelta{0.0f, 0.0f, 0.0f};
        std::array<float, 3> jointWorldMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> jointWorldMax{0.0f, 0.0f, 0.0f};
        U32 emittedPaletteRowOffset = 0u;
        bool hasCachedHistPelvisWorld = false;
        bool hasCachedHistRootWorld = false;
        bool hasCachedHistJointWorldBBox = false;
        bool hasPelvisWorld = false;
        bool hasRootWorld = false;
        bool hasAnchorJumpDelta = false;
        bool hasJointWorldBBox = false;
        bool emittedToGpu = false;
        bool hasValidPrevPal = false;
        U32 jointQuantHashCount = 0u;
        std::array<std::uint32_t, 160u> jointQuantHashes32{};
        LLMatrix4a* mutablePaletteOut = nullptr;
        U32 prepackedRowsOffset = 0u;
        U32 prepackedRowsFloatCount = 0u;
        bool needsParallelSkinPaletteBuild = false;
        bool hasPrepackedRows = false;
    };

    struct FrameAvatarSkinPaletteCache
    {
        // R152: 8192 slots + 64-probe window keeps 48+ avatar clubs collision-free
        // without clobbering queued parallel palette entries in place.
        static constexpr std::size_t kSlotCount = 8192u;
        static constexpr std::size_t kSlotMask = kSlotCount - 1u;
        static constexpr std::size_t kMaxProbeCount = 64u;
        std::array<FrameAvatarSkinPaletteEntry, kSlotCount> slots{};
        U32 curGen = 1u;

        void resetFrame() noexcept
        {
            ++curGen;
            if (curGen == 0u)
            {
                slots.fill(FrameAvatarSkinPaletteEntry{});
                curGen = 1u;
            }
        }

        static std::size_t hashPair(const LLVOAvatar* av, U64 skinKey) noexcept
        {
            std::uint64_t h = 14695981039346656037ULL;
            h = (h ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(av))) * 1099511628211ULL;
            h = (h ^ skinKey) * 1099511628211ULL;
            h ^= (h >> 32u);
            return static_cast<std::size_t>(h) & kSlotMask;
        }

        FrameAvatarSkinPaletteEntry* findOrInsert(const LLVOAvatar* av, const LLMeshSkinInfo* si, bool& outExisted) noexcept
        {
            outExisted = false;
            if (!av || !si)
            {
                return nullptr;
            }
            const U64 skinKey = (si->mHash != 0u)
                ? si->mHash
                : static_cast<U64>(reinterpret_cast<std::uintptr_t>(si));
            const std::size_t invCount = si->mInvBindMatrix.size();
            const std::size_t baseIdx = hashPair(av, skinKey);
            std::size_t safeFallbackIdx = baseIdx;
            bool foundSafeFallback = false;
            for (std::size_t probe = 0u; probe < kMaxProbeCount; ++probe)
            {
                const std::size_t idx = (baseIdx + probe) & kSlotMask;
                FrameAvatarSkinPaletteEntry& e = slots[idx];
                if (e.gen != curGen)
                {
                    e = FrameAvatarSkinPaletteEntry{};
                    e.avatarPtr = av;
                    e.skinInfoPtr = si;
                    e.skinKey = skinKey;
                    e.invBindCount = invCount;
                    e.gen = curGen;
                    return &e;
                }
                if (e.avatarPtr == av && e.skinKey == skinKey && e.invBindCount == invCount)
                {
                    outExisted = true;
                    return &e;
                }
                if (!foundSafeFallback && !e.needsParallelSkinPaletteBuild)
                {
                    safeFallbackIdx = idx;
                    foundSafeFallback = true;
                }
            }
            if (!foundSafeFallback)
            {
                // Every probed slot holds an active parallel-build pointer queued in
                // sPreppedSkinPalEntries; never clobber it in place (caller falls back to sync).
                return nullptr;
            }
            FrameAvatarSkinPaletteEntry& fallback = slots[safeFallbackIdx];
            fallback = FrameAvatarSkinPaletteEntry{};
            fallback.avatarPtr = av;
            fallback.skinInfoPtr = si;
            fallback.skinKey = skinKey;
            fallback.invBindCount = invCount;
            fallback.gen = curGen;
            return &fallback;
        }
    };

    struct Fas17SceneTelemetryCounters
    {
        std::atomic<std::uint64_t> riggedTexPollRetainedValidSlotTotal{0u};
        std::atomic<std::uint64_t> staleModeImpostorRejectsTotal{0u};
        std::atomic<std::uint64_t> unreadyTexImpostorRebakesTotal{0u};
        std::atomic<std::uint64_t> workerThreadBlockScopeTlsAccessCount{0u};
        std::atomic<std::uint32_t> selfRiggedSlicesProtectedCount{0u};
        std::atomic<std::uint32_t> activeNormalImpostorsCount{0u};
        std::atomic<std::uint32_t> activeJellyDollImpostorsCount{0u};
        std::atomic<std::uint32_t> jellyDoll3DEmitsLastFrame{0u};
        std::atomic<std::uint32_t> rlvSilhouetteJellyDollsLastFrame{0u};
        std::atomic<std::uint32_t> maxNonImpostorsEffective{0u};
        std::atomic<std::uint8_t> limitNonImpostorsActive{0u};
    };
    extern Fas17SceneTelemetryCounters sFas17SceneTelemetry;

    inline void classifyAvatarVisibilityMode(LLVOAvatar* av, bool& outInvisible, bool& outJellyDoll) noexcept
    {
        outInvisible = false;
        outJellyDoll = false;
        if (!av || av->isSelf())
        {
            return;
        }
        if (av->isControlAvatar())
        {
            auto* ctrlAv = dynamic_cast<LLControlAvatar*>(av);
            LLVOAvatar* attOwner = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
            if (!attOwner || attOwner->isSelf())
            {
                return;
            }
            av = attOwner;
        }
        if (av->isRlvSilhouette())
        {
            outJellyDoll = true;
            return;
        }
        const LLVOAvatar::AvatarOverallAppearance app = av->getOverallAppearance();
        if (app == LLVOAvatar::AOA_INVISIBLE || av->isInMuteList())
        {
            outInvisible = true;
            return;
        }
        if (app == LLVOAvatar::AOA_JELLYDOLL ||
            av->isVisuallyMuted() ||
            (app != LLVOAvatar::AOA_NORMAL && av->isTooComplex()))
        {
            outJellyDoll = true;
        }
    }

    inline std::uint64_t makeRegionScopedObjKey64(const LLViewerRegion* regionPtr, U32 localId) noexcept
    {
        if (localId == 0u)
        {
            return 0ULL;
        }
        std::uint64_t regBits = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(regionPtr));
        regBits ^= regBits >> 33u;
        regBits *= 0xff51afd7ed558ccdULL;
        regBits ^= regBits >> 33u;
        const std::uint32_t hi32 = (regionPtr != nullptr)
            ? std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(regBits))
            : 0u;
        return (static_cast<std::uint64_t>(hi32) << 32u) | static_cast<std::uint64_t>(localId);
    }

    inline std::uint64_t makeObjKey64(const LLViewerObject* obj) noexcept
    {
        if (!obj)
        {
            return 0ULL;
        }
        return makeRegionScopedObjKey64(obj->getRegion(), static_cast<U32>(obj->getLocalID()));
    }

    inline std::int64_t quantizePoseScalar1e4(float v) noexcept
    {
        if (!std::isfinite(v))
        {
            return 0;
        }
        // 0.5mm (2000.0/m) quantization filters sub-0.2mm idle breathing noise while preserving sub-millimeter motion fidelity.
        const double scaled = std::clamp(static_cast<double>(v) * 2000.0, -9.0e14, 9.0e14);
#if defined(_M_X64) || defined(__x86_64__)
        return static_cast<std::int64_t>(_mm_cvtsd_si64(_mm_set_sd(scaled)));
#else
        return static_cast<std::int64_t>(std::llround(scaled));
#endif
    }

    inline std::uint32_t hashSingleQuantizedBoneMatrix3x4To32(const float* m) noexcept
    {
        if (!m)
        {
            return 0u;
        }
        std::uint64_t h = 14695981039346656037ULL;
        constexpr int kIndices[9] = {0, 1, 2, 5, 6, 10, 12, 13, 14};
        for (int idx : kIndices)
        {
            const std::uint64_t q = static_cast<std::uint64_t>(quantizePoseScalar1e4(m[idx]));
            h = (h ^ q) * 1099511628211ULL;
        }
        return static_cast<std::uint32_t>(h ^ (h >> 32u));
    }

    inline std::uint64_t hashQuantizedBoneMatrix3x4(std::uint64_t h, const float* m) noexcept
    {
        if (!m)
        {
            return h;
        }
        constexpr int kIndices[9] = {0, 1, 2, 5, 6, 10, 12, 13, 14};
        for (int idx : kIndices)
        {
            const std::uint64_t q = static_cast<std::uint64_t>(quantizePoseScalar1e4(m[idx]));
            h = (h ^ q) * 1099511628211ULL;
        }
        return h;
    }

    inline std::uint64_t hashExactBoneMatrix3x4(std::uint64_t h, const float* m) noexcept
    {
        if (!m)
        {
            return h;
        }
        constexpr int kExactIndices[12] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14};
        for (int idx : kExactIndices)
        {
            const float v = m[idx];
            std::uint32_t bits = 0u;
            if (std::isfinite(v))
            {
                std::memcpy(&bits, &v, sizeof(bits));
                if (bits == 0x80000000u) bits = 0u;
            }
            else
            {
                bits = 0x7FC00000u;
            }
            h = (h ^ static_cast<std::uint64_t>(bits)) * 1099511628211ULL;
        }
        return h;
    }

    inline void computeBonePalettePoseAndExactHashes(
        const LLMatrix4a* palettePtr,
        U32 jointCount,
        std::uint64_t& outPoseHash,
        std::uint64_t& outExactHash,
        std::uint32_t* outJointQuantHashes32 = nullptr,
        U32 maxJointQuantHashes = 0u,
        U32* outJointQuantHashCount = nullptr) noexcept
    {
        std::uint64_t poseHash = 14695981039346656037ULL;
        std::uint64_t exactHash = 14695981039346656037ULL;
        U32 storedJointCount = 0u;
        if (palettePtr)
        {
            for (U32 bi = 0u; bi < jointCount; ++bi)
            {
                const float* m = palettePtr[bi].getF32ptr();
                if (outJointQuantHashes32 && bi < maxJointQuantHashes)
                {
                    std::uint64_t jh = 14695981039346656037ULL;
                    constexpr int kIndices[9] = {0, 1, 2, 5, 6, 10, 12, 13, 14};
                    for (int idx : kIndices)
                    {
                        const std::uint64_t q = static_cast<std::uint64_t>(quantizePoseScalar1e4(m[idx]));
                        poseHash = (poseHash ^ q) * 1099511628211ULL;
                        jh = (jh ^ q) * 1099511628211ULL;
                    }
                    outJointQuantHashes32[bi] = static_cast<std::uint32_t>(jh ^ (jh >> 32u));
                    storedJointCount = bi + 1u;
                }
                else
                {
                    poseHash = hashQuantizedBoneMatrix3x4(poseHash, m);
                }
                exactHash = hashExactBoneMatrix3x4(exactHash, m);
            }
        }
        if (outJointQuantHashCount)
        {
            *outJointQuantHashCount = storedJointCount;
        }
        outPoseHash = (poseHash != 0u) ? poseHash : 1ULL;
        outExactHash = (exactHash != 0u) ? exactHash : 1ULL;
    }

    inline void coalesceRetiredRiggedArenaSpansImpl(std::vector<RetiredRiggedArenaSpan>& spans, U32 frameNum) noexcept
    {
        if (spans.size() < 2u)
        {
            return;
        }
        std::sort(
            spans.begin(),
            spans.end(),
            [](const RetiredRiggedArenaSpan& a, const RetiredRiggedArenaSpan& b) {
                return a.offset < b.offset;
            });
        std::size_t writeIdx = 0u;
        for (std::size_t readIdx = 0u; readIdx < spans.size(); ++readIdx)
        {
            const RetiredRiggedArenaSpan& cur = spans[readIdx];
            if (cur.count == 0u)
            {
                continue;
            }
            if (writeIdx > 0u)
            {
                RetiredRiggedArenaSpan& prev = spans[writeIdx - 1u];
                const bool bothMature =
                    (frameNum >= prev.retiredFrame + kRetiredArenaSpanSafeDelayFrames) &&
                    (frameNum >= cur.retiredFrame + kRetiredArenaSpanSafeDelayFrames);
                if (prev.offset + prev.count == cur.offset &&
                    (bothMature || prev.retiredFrame == cur.retiredFrame))
                {
                    prev.count += cur.count;
                    prev.retiredFrame = std::max(prev.retiredFrame, cur.retiredFrame);
                    continue;
                }
            }
            spans[writeIdx++] = cur;
        }
        spans.resize(writeIdx);
    }

    inline void trimTrailingFreeRiggedArenaSpansImpl(
        std::vector<RetiredRiggedArenaSpan>& spans,
        U32& ioTotal,
        U32& ioDead,
        U32 frameNum) noexcept
    {
        if (spans.empty() || ioTotal == 0u)
        {
            return;
        }
        coalesceRetiredRiggedArenaSpansImpl(spans, frameNum);
        while (!spans.empty())
        {
            const RetiredRiggedArenaSpan& tail = spans.back();
            if (tail.count == 0u)
            {
                spans.pop_back();
                continue;
            }
            if (frameNum >= tail.retiredFrame + kRetiredArenaSpanSafeDelayFrames && tail.offset + tail.count == ioTotal)
            {
                ioTotal = tail.offset;
                ioDead = (ioDead > tail.count) ? (ioDead - tail.count) : 0u;
                spans.pop_back();
                continue;
            }
            break;
        }
        if (ioDead > ioTotal)
        {
            ioDead = ioTotal;
        }
    }

    inline bool allocRetiredRiggedArenaSpanOrBumpImpl(
        std::vector<RetiredRiggedArenaSpan>& spans,
        U32& bumpTotal,
        U32 maxCap,
        U32 wantCount,
        U32& outOffset,
        U32& deadCounter,
        U32 frameNum,
        U32 maxCandidateSpanCount = 0u) noexcept
    {
        if (wantCount == 0u || wantCount > maxCap)
        {
            return false;
        }
        auto tryFindMatureSpan = [&](U32 spanCap) noexcept -> std::size_t {
            std::size_t bestIdx = spans.size();
            U32 bestCount = 0xFFFFFFFFu;
            // Round 148: When a fragmented free list grows large (>64 spans), stop scanning as soon
            // as we find a tight mature fit (<= 1.25x wantCount) instead of O(N) scanning every hole
            // on every slice allocation.
            const U32 goodEnoughCount =
                (spans.size() > 64u && wantCount <= 0xC0000000u)
                    ? (wantCount + (wantCount >> 2u))
                    : wantCount;
            for (std::size_t si = 0u; si < spans.size(); ++si)
            {
                const RetiredRiggedArenaSpan& sp = spans[si];
                if (frameNum >= sp.retiredFrame + kRetiredArenaSpanSafeDelayFrames &&
                    sp.count >= wantCount &&
                    (spanCap == 0u || sp.count <= spanCap) &&
                    sp.count < bestCount)
                {
                    bestIdx = si;
                    bestCount = sp.count;
                    if (bestCount <= goodEnoughCount)
                    {
                        break;
                    }
                }
            }
            return bestIdx;
        };
        std::size_t bestIdx = tryFindMatureSpan(maxCandidateSpanCount);
        if (bestIdx >= spans.size() &&
            static_cast<U64>(bumpTotal) + static_cast<U64>(wantCount) > static_cast<U64>(maxCap) &&
            maxCandidateSpanCount != 0u)
        {
            bestIdx = tryFindMatureSpan(0u);
        }
        if (bestIdx < spans.size())
        {
            RetiredRiggedArenaSpan& sp = spans[bestIdx];
            outOffset = sp.offset;
            deadCounter = (deadCounter >= wantCount) ? (deadCounter - wantCount) : 0u;
            if (sp.count > wantCount)
            {
                sp.offset += wantCount;
                sp.count -= wantCount;
            }
            else
            {
                sp = spans.back();
                spans.pop_back();
            }
            return true;
        }
        if (static_cast<U64>(bumpTotal) + static_cast<U64>(wantCount) <= static_cast<U64>(maxCap))
        {
            outOffset = bumpTotal;
            bumpTotal += wantCount;
            return true;
        }
        return false;
    }

    // Paket E: 12-bucket power-of-2 segregated free-span pool for StaticArena.
    // Gives O(1) tight-fit reuse for every mesh size regardless of how many small holes sit
    // in lower buckets, avoiding both O(N) linear scans and bump-allocation VRAM bloat.
    struct StaticArenaBucketedFreeSpans
    {
        static constexpr std::size_t kBucketCount = 12u;

        std::array<std::vector<RetiredRiggedArenaSpan>, kBucketCount> buckets{};
        std::size_t totalSpans = 0u;

        static constexpr std::size_t bucketForCount(U32 count) noexcept
        {
            if (count < 64u)    return 0u;
            if (count < 128u)   return 1u;
            if (count < 256u)   return 2u;
            if (count < 512u)   return 3u;
            if (count < 1024u)  return 4u;
            if (count < 2048u)  return 5u;
            if (count < 4096u)  return 6u;
            if (count < 8192u)  return 7u;
            if (count < 16384u) return 8u;
            if (count < 32768u) return 9u;
            if (count < 65536u) return 10u;
            return 11u;
        }

        static constexpr U32 bucketMinCount(std::size_t b) noexcept
        {
            return (b == 0u) ? 1u : (32u << b);
        }

        std::size_t size() const noexcept { return totalSpans; }
        bool empty() const noexcept { return totalSpans == 0u; }

        void clear() noexcept
        {
            for (auto& b : buckets)
            {
                b.clear();
            }
            totalSpans = 0u;
        }

        std::vector<RetiredRiggedArenaSpan>& bucketVec(std::size_t b) noexcept
        {
            return buckets[b < kBucketCount ? b : (kBucketCount - 1u)];
        }

        void pushRaw(const RetiredRiggedArenaSpan& sp)
        {
            if (sp.count == 0u) return;
            buckets[bucketForCount(sp.count)].push_back(sp);
            ++totalSpans;
        }

        // Call immediately after firedodo_d3d12_cpu_c6::pushOrCoalesceRetiredSpan(bucketVec(b), ...).
        // Re-buckets any recently coalesced span that crossed its bucket's upper bound.
        void notePushOrCoalesceResult(std::size_t b, bool coalesced)
        {
            if (b >= kBucketCount) return;
            if (!coalesced)
            {
                ++totalSpans;
                return;
            }
            auto& vec = buckets[b];
            const std::size_t n = vec.size();
            const std::size_t start = (n > 8u) ? (n - 8u) : 0u;
            for (std::size_t i = n; i-- > start;)
            {
                const std::size_t targetB = bucketForCount(vec[i].count);
                if (targetB != b)
                {
                    const RetiredRiggedArenaSpan moved = vec[i];
                    vec[i] = vec.back();
                    vec.pop_back();
                    buckets[targetB].push_back(moved);
                }
            }
        }

        bool allocOrBump(
            U32& bumpTotal,
            U32 maxCap,
            U32 wantCount,
            U32& outOffset,
            U32& deadCounter,
            U32 frameNum,
            U32 maxCandidateSpanCount = 0u)
        {
            if (wantCount == 0u || wantCount > maxCap)
            {
                return false;
            }
            const std::size_t b0 = bucketForCount(wantCount);
            const U32 goodEnoughCount =
                (wantCount <= 0xC0000000u) ? (wantCount + (wantCount >> 2u)) : wantCount;

            auto searchBuckets = [&](U32 spanCap, std::size_t probeLimit, std::size_t& outB, std::size_t& outIdx) noexcept -> bool {
                outB = kBucketCount;
                outIdx = 0u;
                U32 bestCount = 0xFFFFFFFFu;
                for (std::size_t b = b0; b < kBucketCount; ++b)
                {
                    if (spanCap != 0u && bucketMinCount(b) > spanCap)
                    {
                        break;
                    }
                    const auto& vec = buckets[b];
                    if (vec.empty())
                    {
                        continue;
                    }
                    const std::size_t effLimit = (probeLimit == 0u)
                        ? vec.size()
                        : std::min<std::size_t>(
                              vec.size(),
                              (b + 1u == kBucketCount) ? std::max<std::size_t>(probeLimit, 256u) : probeLimit);
                    for (std::size_t si = 0u; si < effLimit; ++si)
                    {
                        const RetiredRiggedArenaSpan& sp = vec[si];
                        if (frameNum >= sp.retiredFrame + kRetiredArenaSpanSafeDelayFrames &&
                            sp.count >= wantCount &&
                            (spanCap == 0u || sp.count <= spanCap) &&
                            sp.count < bestCount)
                        {
                            outB = b;
                            outIdx = si;
                            bestCount = sp.count;
                            if (bestCount <= goodEnoughCount)
                            {
                                return true;
                            }
                        }
                    }
                    if (outB == b)
                    {
                        return true;
                    }
                }
                return outB < kBucketCount;
            };

            std::size_t bestB = kBucketCount;
            std::size_t bestIdx = 0u;
            bool found = searchBuckets(maxCandidateSpanCount, 64u, bestB, bestIdx);
            if (!found &&
                static_cast<U64>(bumpTotal) + static_cast<U64>(wantCount) > static_cast<U64>(maxCap))
            {
                found = searchBuckets(0u, 0u, bestB, bestIdx);
            }
            if (found)
            {
                auto& vec = buckets[bestB];
                const RetiredRiggedArenaSpan sp = vec[bestIdx];
                vec[bestIdx] = vec.back();
                vec.pop_back();
                if (totalSpans > 0u) --totalSpans;
                outOffset = sp.offset;
                deadCounter = (deadCounter >= wantCount) ? (deadCounter - wantCount) : 0u;
                if (sp.count > wantCount)
                {
                    const RetiredRiggedArenaSpan rem{sp.offset + wantCount, sp.count - wantCount, sp.retiredFrame};
                    buckets[bucketForCount(rem.count)].push_back(rem);
                    ++totalSpans;
                }
                return true;
            }
            if (static_cast<U64>(bumpTotal) + static_cast<U64>(wantCount) <= static_cast<U64>(maxCap))
            {
                outOffset = bumpTotal;
                bumpTotal += wantCount;
                return true;
            }
            return false;
        }

        void trimTrailing(U32& ioTotal, U32& ioDead, U32 frameNum)
        {
            if (totalSpans == 0u || ioTotal == 0u)
            {
                return;
            }
            static thread_local std::vector<RetiredRiggedArenaSpan> sFlatScratch;
            sFlatScratch.clear();
            sFlatScratch.reserve(totalSpans);
            for (auto& vec : buckets)
            {
                sFlatScratch.insert(sFlatScratch.end(), vec.begin(), vec.end());
                vec.clear();
            }
            totalSpans = 0u;
            trimTrailingFreeRiggedArenaSpansImpl(sFlatScratch, ioTotal, ioDead, frameNum);
            for (const RetiredRiggedArenaSpan& sp : sFlatScratch)
            {
                if (sp.count > 0u)
                {
                    buckets[bucketForCount(sp.count)].push_back(sp);
                    ++totalSpans;
                }
            }
        }
    };

    inline void appendCoalescedRiggedCopySpanImpl(
        std::vector<FiredodoRiggedBindCopySpan>& copySpans,
        U32 dstBase,
        U32 srcDelta,
        U32 elemCount)
    {
        if (elemCount == 0u)
        {
            return;
        }
        if (!copySpans.empty())
        {
            FiredodoRiggedBindCopySpan& back = copySpans.back();
            if (back.dstBaseOffset + back.elementCount == dstBase &&
                back.srcDeltaOffset + back.elementCount == srcDelta)
            {
                back.elementCount += elemCount;
                return;
            }
        }
        copySpans.push_back(FiredodoRiggedBindCopySpan{dstBase, srcDelta, elemCount});
    }

    using GpuRiggedBindVertex64 = ::FiredodoSwapRiggedBindVertex64;
    static_assert(sizeof(GpuRiggedBindVertex64) == 64u);

    struct GpuSkinJob32
    {
        std::uint32_t bindBaseVert;
        std::uint32_t vertexCount;
        std::uint32_t outSkinnedBaseVert;
        std::uint32_t currPaletteRowOffset; // index in float4 array (3 float4 rows per joint!)
        std::uint32_t prevPaletteRowOffset; // index in float4 array (previous frame's palette, or == curr on first appearance!)
        std::uint32_t maxPaletteJoints;
        std::uint32_t flags;
        std::uint32_t pad1;
    };
    static_assert(sizeof(GpuSkinJob32) == 32u);

    inline std::uint64_t makeDrawVelocityKey(
        std::uint64_t primaryIdentity,
        U32 objLocalId,
        U32 subIdx) noexcept
    {
        if (primaryIdentity == 0u && objLocalId == 0u)
        {
            return 0u;
        }
        std::uint64_t h = 14695981039346656037ULL;
        h = (h ^ primaryIdentity) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(objLocalId)) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(subIdx)) * 1099511628211ULL;
        return (h != 0u) ? h : 1ULL;
    }

    inline LLVOVolume* fastAsVolume(LLViewerObject* obj) noexcept
    {
        return (obj && obj->getPCode() == LL_PCODE_VOLUME) ? static_cast<LLVOVolume*>(obj) : nullptr;
    }

    inline const LLVOVolume* fastAsVolume(const LLViewerObject* obj) noexcept
    {
        return (obj && obj->getPCode() == LL_PCODE_VOLUME) ? static_cast<const LLVOVolume*>(obj) : nullptr;
    }

} // namespace firedodo_d3d12_scene
