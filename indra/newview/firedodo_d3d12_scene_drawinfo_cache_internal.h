// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_drawinfo_cache_internal.h
 * @brief Sharded DrawInfo extents & FastDrawInfoSliceDesc cache and flat stamp tables (M4a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "llrender.h"
#include "pipeline.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>

extern void firedodoQueryVertexBufferSerialAndEpoch(
    const LLVertexBuffer* vb,
    uint64_t& outSerial,
    uint32_t& outEpoch) noexcept;
extern uint64_t firedodoGetGlobalVboEpoch() noexcept;
extern uint64_t firedodoGetDrawInfoBoundsVboEpoch() noexcept;
extern void firedodoMarkVboTrackedForDrawInfoBounds(const LLVertexBuffer* vb) noexcept;

namespace firedodo_d3d12_scene
{
    struct FiredodoDrawInfoExtentsEntry
    {
        const LLDrawInfo* key = nullptr;
        const LLVertexBuffer* vb = nullptr;
        uint64_t vboSerial = 0u;
        uint32_t vboEpoch = 0u;
        uint64_t lastValidatedGlobalVboEpoch = 0u;
        U16 vStart = 0u;
        U16 vEnd = 0u;
        U32 iCount = 0u;
        U32 iOffset = 0u;
        bool hasLocalBounds = false;
        std::array<float, 3> minE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> maxE{0.0f, 0.0f, 0.0f};
        bool hasWorldBox = false;
        bool hadModelMat = false;
        const F32* lastModelMatPtr = nullptr;
        std::array<float, 16> lastModelMat{};
        std::array<float, 3> worldMinE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> worldMaxE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> worldCenter{0.0f, 0.0f, 0.0f};
        std::array<float, 3> worldHalfExtents{0.0f, 0.0f, 0.0f};
        float worldRadius = 0.0f;
        U32 lastUsedFrame = 0u;
        U32 lastValidatedFrame = 0u;
        U32 lastDistFrame = 0u;
        float cachedDistSq = 1e12f;
        std::array<float, 3> lastDistCamOrigin{0.0f, 0.0f, 0.0f};
    };

    constexpr std::size_t kMaxFastDrawSubBatches = 32u;

    struct FastDrawSubBatchDesc
    {
        U32 textureListIndex = 0u;
        U32 firstIndexInSlice = 0u;
        U32 indexCount = 0u;
        const LLViewerTexture* texPtr = nullptr;
        U32 texSlot = 2u;
        U64 texKey = 0u;
        U32 texTargetExt = 0u;
        U32 basePipelineKind = 0u;
        float baseAlphaCutoff = 0.0f;
        U32 pipelineKind = 0u;
        float alphaCutoff = 0.0f;
        std::array<float, 3> localCenterOffset{0.0f, 0.0f, 0.0f};
        std::array<float, 3> subMinE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> subMaxE{0.0f, 0.0f, 0.0f};
    };

    inline std::uint8_t classifyDrawInfoAlphaBlendMode(U32 srcFactor, U32 dstFactor) noexcept
    {
        if (dstFactor == static_cast<U32>(LLRender::BF_ONE))
        {
            if (srcFactor == static_cast<U32>(LLRender::BF_ONE) ||
                srcFactor == static_cast<U32>(LLRender::BF_ONE_MINUS_DEST_COLOR) ||
                srcFactor == static_cast<U32>(LLRender::BF_SOURCE_COLOR))
            {
                return firedodo_d3d12_cutover::kFiredodoBlendAdditiveOneOne;
            }
            return firedodo_d3d12_cutover::kFiredodoBlendAdditiveSrcAlpha;
        }
        if ((srcFactor == static_cast<U32>(LLRender::BF_DEST_COLOR) &&
             (dstFactor == static_cast<U32>(LLRender::BF_ZERO) ||
              dstFactor == static_cast<U32>(LLRender::BF_SOURCE_COLOR) ||
              dstFactor == static_cast<U32>(LLRender::BF_SOURCE_ALPHA))) ||
            (srcFactor == static_cast<U32>(LLRender::BF_ZERO) &&
             dstFactor == static_cast<U32>(LLRender::BF_SOURCE_COLOR)))
        {
            return firedodo_d3d12_cutover::kFiredodoBlendModulateDestColor;
        }
        return firedodo_d3d12_cutover::kFiredodoBlendAlphaInvSrcAlpha;
    }

    struct FastDrawInfoSliceDesc
    {
        const LLDrawInfo* info = nullptr;
        const LLVertexBuffer* vb = nullptr;
        uint64_t vboSerial = 0u;
        uint32_t vboEpoch = 0u;
        std::uint64_t arenaGeneration = 0u;
        U64 dxrRangeRevision = 0u;
        U16 vStart = 0u;
        U16 vEnd = 0u;
        U32 vCount = 0u;
        U32 iOffset = 0u;
        U32 iCount = 0u;
        U32 emittedIndexCount = 0u;
        U32 passDrawMode = 0u;
        U32 passPoolType = 0u;
        const LLGLTFMaterial* gltfMatPtr = nullptr;
        const LLMaterial* legacyMatPtr = nullptr;
        const LLViewerTexture* primaryTexPtr = nullptr;
        const LLViewerTexture* normalTexPtr = nullptr;
        const LLViewerTexture* ormTexPtr = nullptr;
        const LLViewerTexture* emissiveTexPtr = nullptr;
        bool hadTexMat = false;
        bool hasGltfBaseUvXform = false;
        std::array<float, 5> gltfBaseUvParams{1.0f, 1.0f, 0.0f, 0.0f, 0.0f};
        std::uint64_t gltfStateHash = 0u;
        U8 bump = 0u;
        U8 shiny = 0u;
        std::uint8_t blendFuncSrc = static_cast<std::uint8_t>(LLRender::BF_SOURCE_ALPHA);
        std::uint8_t blendFuncDst = static_cast<std::uint8_t>(LLRender::BF_ONE_MINUS_SOURCE_ALPHA);
        std::uint8_t blendMode = 0u;
        bool fullbright = false;
        bool hasGlow = false;
        float infoAlphaMaskCutoff = 0.0f;
        U32 texSlot = 0u;
        U32 normalSlot = 0u;
        U32 ormSlot = 0u;
        U32 emissiveSlot = 0u;
        U64 texKey = 0u;
        U64 normalKey = 0u;
        U64 ormKey = 0u;
        U64 emissiveKey = 0u;
        U32 texTargetExt = 0u;
        U32 normalTargetExt = 0u;
        U32 ormTargetExt = 0u;
        U32 emissiveTargetExt = 0u;
        U32 screenGoalDim = 1024u;
        float worldRadius = 1.0f;
        float primaryMinVsize = 0.0f;
        float secondaryMinVsize = 0.0f;
        U32 texSlotCommitEpoch = 0u;
        U32 lastTexPollFrame = 0u;
        bool warmupPending = false;
        bool requiresPrimaryAlpha = false;
        bool isPbrMatDraw = false;
        bool canPromoteBlinnAlpha = false;
        bool canAutoPromoteMask = false;
        bool canDemoteOpaqueBc1Alpha = false;
        float autoMaskCutoff = 0.20f;
        U32 localObjId = 0u;
        U32 ownerAvatarLocalId = 0u;
        S32 arenaBaseVert = 0;
        U32 arenaFirstIdx = 0u;
        bool usesModelOrigin = false;
        std::array<float, 3> refOrigin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localCenterOffset{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localMinE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localMaxE{0.0f, 0.0f, 0.0f};
        bool checkSingleSidedDet = false;
        bool doubleSidedMaterialOrTree = false;
        bool geomFurShell = false;
        firedodo_d3d12_fur_shell_class::FurShellTier geomFurShellTier =
            firedodo_d3d12_fur_shell_class::FurShellTier::FineKnit;
        std::shared_ptr<const firedodo_d3d12_fur_shell_class::FurShellCollapseData> furShellCollapse;
        U32 baseMatFlags = 0u;
        U32 basePipelineKind = 0u;
        float baseAlphaCutoff = 0.0f;
        U32 pipelineKind = 0u;
        std::array<float, 4> baseColor{1.0f, 1.0f, 1.0f, 1.0f};
        std::array<float, 4> materialParams{0.65f, 0.05f, 0.0f, 0.0f};
        std::array<float, 4> pbrEmissiveRgb{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<float, 4> texCoordScaleBias{1.0f, 1.0f, 0.0f, 0.0f};
        bool hasPbrRoleUvPair = false;
        PbrRoleUvPair pbrRoleUvPair{};
        bool hasMultiTexSubBatches = false;
        U32 numTextureListExpected = 0u;
        U32 subBatchCount = 0u;
        std::array<FastDrawSubBatchDesc, kMaxFastDrawSubBatches> subBatches{};
        std::uint64_t sliceCacheKey = 0u;
        std::uint64_t velocityKey = 0u;
        U32 velocityBaseId = 0u;
        std::uint64_t velocityBaseKey64 = 0u;
        U32 lastUsedFrame = 0u;
    };

    constexpr std::size_t kDrawInfoCacheShardCount = 64u;
    constexpr std::size_t kDrawInfoBoundsSetsPerShard = 256u;
    constexpr std::size_t kDrawInfoBoundsWays = 8u;
    constexpr std::size_t kDrawInfoFastDescSetsPerShard = 128u;
    constexpr std::size_t kDrawInfoFastDescWays = 8u;

    struct alignas(64) FiredodoDrawInfoCacheShard
    {
        struct BoundsSet
        {
            std::array<FiredodoDrawInfoExtentsEntry, kDrawInfoBoundsWays> ways{};
        };
        struct FastDescSet
        {
            std::array<FastDrawInfoSliceDesc, kDrawInfoFastDescWays> ways{};
        };

        std::mutex mutex;
        std::array<BoundsSet, kDrawInfoBoundsSetsPerShard> boundsSets{};
        std::array<FastDescSet, kDrawInfoFastDescSetsPerShard> fastDescSets{};
    };

    inline std::uint64_t hashDrawInfoPtr64(const LLDrawInfo* info) noexcept
    {
        std::uint64_t v = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(info));
        v ^= v >> 33u;
        v *= 0xff51afd7ed558ccdULL;
        v ^= v >> 33u;
        v *= 0xc4ceb9fe1a85ec53ULL;
        v ^= v >> 33u;
        return v;
    }

    std::array<FiredodoDrawInfoCacheShard, kDrawInfoCacheShardCount>& drawInfoCacheShards() noexcept;

    void updateDrawInfoEntryWorldTransform(
        FiredodoDrawInfoExtentsEntry& ext,
        const F32* mm,
        U32 curFrame,
        bool& outRecomputed) noexcept;

    FiredodoDrawInfoExtentsEntry* findDrawInfoBoundsInSetLocked(
        FiredodoDrawInfoCacheShard::BoundsSet& bset,
        const LLDrawInfo* info) noexcept;

    FiredodoDrawInfoExtentsEntry& allocateDrawInfoBoundsSlotLocked(
        FiredodoDrawInfoCacheShard::BoundsSet& bset,
        const LLDrawInfo* info) noexcept;

    void invalidateFastDrawInfoDescInSetLocked(
        FiredodoDrawInfoCacheShard::FastDescSet& fset,
        const LLDrawInfo* info) noexcept;

    const FastDrawInfoSliceDesc* findFastDrawInfoDescLockFree(
        const LLDrawInfo* info) noexcept;

    void storeFastDrawInfoDesc(const FastDrawInfoSliceDesc& desc) noexcept;
    void updateFastDrawInfoDescOwnerIfZero(const LLDrawInfo* info, U32 ownerAvatarLocalId) noexcept;
    void updateFastDrawInfoDescWarmupSlots(
        const LLDrawInfo* info,
        U32 texSlot,
        U32 normalSlot,
        U32 ormSlot,
        U32 emissiveSlot,
        U32 screenGoalDim,
        U32 texTargetExt,
        U32 normalTargetExt,
        U32 ormTargetExt,
        U32 emissiveTargetExt,
        U32 commitEpoch,
        U32 pollFrame,
        bool warmupPending,
        U32 curFrame) noexcept;
    void updateFastDrawInfoDescMultiTexWarmupSlots(
        const LLDrawInfo* info,
        const U32* subTexSlots,
        const U32* subTargetExts,
        U32 subCount,
        U32 normalSlot,
        U32 ormSlot,
        U32 emissiveSlot,
        U32 screenGoalDim,
        U32 normalTargetExt,
        U32 ormTargetExt,
        U32 commitEpoch,
        U32 pollFrame,
        bool warmupPending,
        U32 curFrame) noexcept;
    void invalidateSingleFastDrawInfoDesc(const LLDrawInfo* info) noexcept;
    void clearAllDrawInfoCacheShards() noexcept;

    void firedodoSceneQueueRetiredStaticSliceKey(U64 retiredSliceKey) noexcept;

    // Round 34: which slots of a flat stamp table hold a key of the current stamp, one bit per slot.
    // A word of bits counts only while its own stamp is the table's current stamp, so clearing the
    // table stays O(1). A bit is set exactly when its slot's stamp is the current one (slots are only
    // freed by clear()), so the tables read the bit instead of the slot's stamp: a lookup whose probe
    // reaches a free slot ends without reading that slot, and an insert into a free slot writes it
    // without reading it first. The large per-frame tables are mostly empty and mostly cold, so a
    // lookup no longer costs a cache miss on a random slot line; the results are unchanged.
    template <std::size_t CapPow2>
    struct FiredodoFlatStampOccupancy
    {
        struct Word
        {
            std::uint64_t bits = 0u;
            U32 stamp = 0u;
        };
        std::vector<Word> words = std::vector<Word>((CapPow2 + 63u) / 64u);

        bool holds(std::size_t idx, U32 curStamp) const noexcept
        {
            const Word& w = words[idx >> 6u];
            return w.stamp == curStamp && ((w.bits >> (idx & 63u)) & 1u) != 0u;
        }

        void mark(std::size_t idx, U32 curStamp) noexcept
        {
            Word& w = words[idx >> 6u];
            if (w.stamp != curStamp)
            {
                w.bits = 0u;
                w.stamp = curStamp;
            }
            w.bits |= std::uint64_t{1u} << (idx & 63u);
        }

        void reset() noexcept
        {
            std::memset(words.data(), 0, words.size() * sizeof(Word));
        }
    };

    template <typename Key, std::size_t CapPow2>
    struct FiredodoFlatStampSet
    {
        static_assert((CapPow2 & (CapPow2 - 1u)) == 0u, "CapPow2 must be power of two");
        struct Slot
        {
            Key key{};
            U32 stamp = 0u;
        };
        std::vector<Slot> slots = std::vector<Slot>(CapPow2);
        FiredodoFlatStampOccupancy<CapPow2> occupancy;
        U32 curStamp = 1u;

        void clear() noexcept
        {
            ++curStamp;
            if (curStamp == 0u)
            {
                std::memset(slots.data(), 0, slots.size() * sizeof(Slot));
                occupancy.reset();
                curStamp = 1u;
            }
        }

        static std::size_t hashKey(const Key& k) noexcept
        {
            std::uint64_t v = 0u;
            if constexpr (std::is_pointer_v<Key>)
            {
                v = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(k));
            }
            else
            {
                v = static_cast<std::uint64_t>(k);
            }
            v ^= v >> 33u;
            v *= 0xff51afd7ed558ccdULL;
            v ^= v >> 33u;
            return static_cast<std::size_t>(v);
        }

        void insert(const Key& k) noexcept
        {
            const std::size_t mask = CapPow2 - 1u;
            std::size_t idx = hashKey(k) & mask;
            for (std::size_t probe = 0u; probe < CapPow2; ++probe)
            {
                Slot& s = slots[idx];
                if (!occupancy.holds(idx, curStamp))
                {
                    s.key = k;
                    s.stamp = curStamp;
                    occupancy.mark(idx, curStamp);
                    return;
                }
                if (s.key == k)
                {
                    return;
                }
                idx = (idx + 1u) & mask;
            }
        }

        bool contains(const Key& k) const noexcept
        {
            const std::size_t mask = CapPow2 - 1u;
            std::size_t idx = hashKey(k) & mask;
            for (std::size_t probe = 0u; probe < CapPow2; ++probe)
            {
                if (!occupancy.holds(idx, curStamp))
                {
                    return false;
                }
                if (slots[idx].key == k)
                {
                    return true;
                }
                idx = (idx + 1u) & mask;
            }
            return false;
        }
    };

    template <typename Key, typename Val, std::size_t CapPow2>
    struct FiredodoFlatStampMap
    {
        static_assert((CapPow2 & (CapPow2 - 1u)) == 0u, "CapPow2 must be power of two");
        struct Slot
        {
            Key key{};
            Val val{};
            U32 stamp = 0u;
        };
        std::vector<Slot> slots = std::vector<Slot>(CapPow2);
        FiredodoFlatStampOccupancy<CapPow2> occupancy; // Round 34: see FiredodoFlatStampOccupancy
        U32 curStamp = 1u;

        void clear() noexcept
        {
            ++curStamp;
            if (curStamp == 0u)
            {
                std::memset(slots.data(), 0, slots.size() * sizeof(Slot));
                occupancy.reset();
                curStamp = 1u;
            }
        }

        void set(const Key& k, const Val& v) noexcept
        {
            const std::size_t mask = CapPow2 - 1u;
            std::size_t idx = FiredodoFlatStampSet<Key, CapPow2>::hashKey(k) & mask;
            for (std::size_t probe = 0u; probe < CapPow2; ++probe)
            {
                Slot& s = slots[idx];
                if (!occupancy.holds(idx, curStamp) || s.key == k)
                {
                    s.key = k;
                    s.val = v;
                    s.stamp = curStamp;
                    occupancy.mark(idx, curStamp);
                    return;
                }
                idx = (idx + 1u) & mask;
            }
        }

        Val exchangeOrInsert(const Key& k, const Val& newVal, const Val& defaultOldVal) noexcept
        {
            const std::size_t mask = CapPow2 - 1u;
            std::size_t idx = FiredodoFlatStampSet<Key, CapPow2>::hashKey(k) & mask;
            for (std::size_t probe = 0u; probe < CapPow2; ++probe)
            {
                Slot& s = slots[idx];
                if (!occupancy.holds(idx, curStamp))
                {
                    s.key = k;
                    s.val = newVal;
                    s.stamp = curStamp;
                    occupancy.mark(idx, curStamp);
                    return defaultOldVal;
                }
                if (s.key == k)
                {
                    const Val oldVal = s.val;
                    s.val = newVal;
                    return oldVal;
                }
                idx = (idx + 1u) & mask;
            }
            return defaultOldVal;
        }

        Val& operator[](const Key& k) noexcept
        {
            const std::size_t mask = CapPow2 - 1u;
            std::size_t idx = FiredodoFlatStampSet<Key, CapPow2>::hashKey(k) & mask;
            for (std::size_t probe = 0u; probe < CapPow2; ++probe)
            {
                Slot& s = slots[idx];
                if (!occupancy.holds(idx, curStamp))
                {
                    s.key = k;
                    s.val = Val{};
                    s.stamp = curStamp;
                    occupancy.mark(idx, curStamp);
                    return s.val;
                }
                if (s.key == k)
                {
                    return s.val;
                }
                idx = (idx + 1u) & mask;
            }
            return slots[0].val;
        }

        const Val* findPtr(const Key& k) const noexcept
        {
            const std::size_t mask = CapPow2 - 1u;
            std::size_t idx = FiredodoFlatStampSet<Key, CapPow2>::hashKey(k) & mask;
            for (std::size_t probe = 0u; probe < CapPow2; ++probe)
            {
                if (!occupancy.holds(idx, curStamp))
                {
                    return nullptr;
                }
                const Slot& s = slots[idx];
                if (s.key == k)
                {
                    return &s.val;
                }
                idx = (idx + 1u) & mask;
            }
            return nullptr;
        }
    };

} // namespace firedodo_d3d12_scene
