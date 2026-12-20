// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_drawinfo_cache.cpp
 * @brief Sharded DrawInfo extents & FastDrawInfoSliceDesc cache and public registration entrypoints (M4a).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_drawinfo_cache_internal.h"
#include "llframetimer.h"
#include "llvertexbuffer.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace firedodo_d3d12_scene
{
    std::array<FiredodoDrawInfoCacheShard, kDrawInfoCacheShardCount>& drawInfoCacheShards() noexcept
    {
        static auto* const sShards = new std::array<FiredodoDrawInfoCacheShard, kDrawInfoCacheShardCount>();
        return *sShards;
    }

    void updateDrawInfoEntryWorldTransform(
        FiredodoDrawInfoExtentsEntry& ext,
        const F32* mm,
        U32 curFrame,
        bool& outRecomputed) noexcept
    {
        const bool modelMatSame = ext.hasWorldBox &&
            ((mm == nullptr && !ext.hadModelMat) ||
             (mm != nullptr && ext.hadModelMat &&
              mm[12] == ext.lastModelMat[12] &&
              mm[13] == ext.lastModelMat[13] &&
              mm[14] == ext.lastModelMat[14] &&
              std::memcmp(mm, ext.lastModelMat.data(), 16u * sizeof(float)) == 0));
        if (!modelMatSame)
        {
            const auto& minE = ext.minE;
            const auto& maxE = ext.maxE;
            if (!mm)
            {
                ext.worldMinE = minE;
                ext.worldMaxE = maxE;
                ext.hadModelMat = false;
                ext.lastModelMatPtr = nullptr;
            }
            else
            {
                float wMin[3] = {mm[12], mm[13], mm[14]};
                float wMax[3] = {mm[12], mm[13], mm[14]};
                for (int axis = 0; axis < 3; ++axis)
                {
                    for (int col = 0; col < 3; ++col)
                    {
                        const float a = mm[col * 4 + axis] * minE[col];
                        const float b = mm[col * 4 + axis] * maxE[col];
                        wMin[axis] += std::min(a, b);
                        wMax[axis] += std::max(a, b);
                    }
                }
                ext.worldMinE = {wMin[0], wMin[1], wMin[2]};
                ext.worldMaxE = {wMax[0], wMax[1], wMax[2]};
                std::memcpy(ext.lastModelMat.data(), mm, 16u * sizeof(float));
                ext.lastModelMatPtr = mm;
                ext.hadModelMat = true;
            }
            ext.worldCenter = {
                0.5f * (ext.worldMinE[0] + ext.worldMaxE[0]),
                0.5f * (ext.worldMinE[1] + ext.worldMaxE[1]),
                0.5f * (ext.worldMinE[2] + ext.worldMaxE[2])};
            const float hx = 0.5f * std::max(0.0f, ext.worldMaxE[0] - ext.worldMinE[0]);
            const float hy = 0.5f * std::max(0.0f, ext.worldMaxE[1] - ext.worldMinE[1]);
            const float hz = 0.5f * std::max(0.0f, ext.worldMaxE[2] - ext.worldMinE[2]);
            ext.worldHalfExtents = {hx, hy, hz};
            ext.worldRadius = std::sqrt(hx * hx + hy * hy + hz * hz);
            ext.hasWorldBox = true;
            outRecomputed = true;
        }
        ext.lastValidatedFrame = curFrame;
    }

    FiredodoDrawInfoExtentsEntry* findDrawInfoBoundsInSetLocked(
        FiredodoDrawInfoCacheShard::BoundsSet& bset,
        const LLDrawInfo* info) noexcept
    {
        for (auto& way : bset.ways)
        {
            if (way.key == info)
            {
                return &way;
            }
        }
        return nullptr;
    }

    FiredodoDrawInfoExtentsEntry& allocateDrawInfoBoundsSlotLocked(
        FiredodoDrawInfoCacheShard::BoundsSet& bset,
        const LLDrawInfo* info) noexcept
    {
        for (auto& way : bset.ways)
        {
            if (way.key == info)
            {
                return way;
            }
        }
        std::size_t victimIdx = 0u;
        U32 oldestFrame = UINT32_MAX;
        for (std::size_t wi = 0u; wi < kDrawInfoBoundsWays; ++wi)
        {
            if (bset.ways[wi].key == nullptr)
            {
                return bset.ways[wi];
            }
            if (bset.ways[wi].lastUsedFrame < oldestFrame)
            {
                oldestFrame = bset.ways[wi].lastUsedFrame;
                victimIdx = wi;
            }
        }
        return bset.ways[victimIdx];
    }

    void invalidateFastDrawInfoDescInSetLocked(
        FiredodoDrawInfoCacheShard::FastDescSet& fset,
        const LLDrawInfo* info) noexcept
    {
        for (auto& way : fset.ways)
        {
            if (way.info == info)
            {
                way.info = nullptr;
            }
        }
    }

    const FastDrawInfoSliceDesc* findFastDrawInfoDescLockFree(const LLDrawInfo* info) noexcept
    {
        if (!info)
        {
            return nullptr;
        }
        const std::uint64_t h = hashDrawInfoPtr64(info);
        const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
        const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
        const auto& fset = drawInfoCacheShards()[shardIdx].fastDescSets[fastSetIdx];
        for (const auto& way : fset.ways)
        {
            if (way.info == info)
            {
                return &way;
            }
        }
        return nullptr;
    }

    void storeFastDrawInfoDesc(const FastDrawInfoSliceDesc& desc) noexcept
    {
        if (!desc.info)
        {
            return;
        }
        const std::uint64_t h = hashDrawInfoPtr64(desc.info);
        const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
        const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
        auto& shard = drawInfoCacheShards()[shardIdx];
        std::lock_guard<std::mutex> lock(shard.mutex);
        auto& fset = shard.fastDescSets[fastSetIdx];
        std::size_t victimIdx = 0u;
        U32 oldestFrame = UINT32_MAX;
        for (std::size_t wi = 0u; wi < kDrawInfoFastDescWays; ++wi)
        {
            if (fset.ways[wi].info == desc.info || fset.ways[wi].info == nullptr)
            {
                const U32 prevOwner = (fset.ways[wi].info == desc.info) ? fset.ways[wi].ownerAvatarLocalId : 0u;
                fset.ways[wi] = desc;
                if (fset.ways[wi].ownerAvatarLocalId == 0u && prevOwner != 0u)
                {
                    fset.ways[wi].ownerAvatarLocalId = prevOwner;
                }
                return;
            }
            if (fset.ways[wi].lastUsedFrame < oldestFrame)
            {
                oldestFrame = fset.ways[wi].lastUsedFrame;
                victimIdx = wi;
            }
        }
        fset.ways[victimIdx] = desc;
    }

    void updateFastDrawInfoDescOwnerIfZero(const LLDrawInfo* info, U32 ownerAvatarLocalId) noexcept
    {
        if (!info || ownerAvatarLocalId == 0u)
        {
            return;
        }
        const std::uint64_t h = hashDrawInfoPtr64(info);
        const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
        const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
        auto& shard = drawInfoCacheShards()[shardIdx];
        std::lock_guard<std::mutex> lock(shard.mutex);
        auto& fset = shard.fastDescSets[fastSetIdx];
        for (auto& way : fset.ways)
        {
            if (way.info == info)
            {
                if (way.ownerAvatarLocalId == 0u)
                {
                    way.ownerAvatarLocalId = ownerAvatarLocalId;
                }
                return;
            }
        }
    }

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
        U32 curFrame) noexcept
    {
        if (!info)
        {
            return;
        }
        const std::uint64_t h = hashDrawInfoPtr64(info);
        const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
        const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
        auto& shard = drawInfoCacheShards()[shardIdx];
        std::lock_guard<std::mutex> lock(shard.mutex);
        auto& fset = shard.fastDescSets[fastSetIdx];
        for (auto& way : fset.ways)
        {
            if (way.info == info)
            {
                way.texSlot = texSlot;
                way.normalSlot = normalSlot;
                way.ormSlot = ormSlot;
                way.emissiveSlot = emissiveSlot;
                if (screenGoalDim > way.screenGoalDim)
                {
                    way.screenGoalDim = screenGoalDim;
                    way.secondaryMinVsize = static_cast<float>(screenGoalDim) * static_cast<float>(screenGoalDim);
                }
                if (texTargetExt > 0u)
                {
                    way.texTargetExt = texTargetExt;
                    way.primaryMinVsize = static_cast<float>(texTargetExt) * static_cast<float>(texTargetExt);
                }
                if (normalTargetExt > 0u) way.normalTargetExt = normalTargetExt;
                if (ormTargetExt > 0u) way.ormTargetExt = ormTargetExt;
                if (emissiveTargetExt > 0u) way.emissiveTargetExt = emissiveTargetExt;
                way.texSlotCommitEpoch = commitEpoch;
                way.lastTexPollFrame = pollFrame;
                way.warmupPending = warmupPending;
                way.lastUsedFrame = curFrame;
                return;
            }
        }
    }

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
        U32 curFrame) noexcept
    {
        if (!info)
        {
            return;
        }
        const std::uint64_t h = hashDrawInfoPtr64(info);
        const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
        const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
        auto& shard = drawInfoCacheShards()[shardIdx];
        std::lock_guard<std::mutex> lock(shard.mutex);
        auto& fset = shard.fastDescSets[fastSetIdx];
        for (auto& way : fset.ways)
        {
            if (way.info == info && way.hasMultiTexSubBatches && way.subBatchCount == subCount)
            {
                U32 maxSubTgt = screenGoalDim;
                for (U32 si = 0u; si < subCount && si < kMaxFastDrawSubBatches; ++si)
                {
                    way.subBatches[si].texSlot = subTexSlots[si];
                    if (subTargetExts && subTargetExts[si] > 0u)
                    {
                        way.subBatches[si].texTargetExt = subTargetExts[si];
                    }
                    maxSubTgt = std::max(maxSubTgt, way.subBatches[si].texTargetExt);
                }
                way.normalSlot = normalSlot;
                way.ormSlot = ormSlot;
                way.emissiveSlot = emissiveSlot;
                if (screenGoalDim > way.screenGoalDim)
                {
                    way.screenGoalDim = screenGoalDim;
                    way.secondaryMinVsize = static_cast<float>(screenGoalDim) * static_cast<float>(screenGoalDim);
                }
                way.primaryMinVsize = static_cast<float>(maxSubTgt) * static_cast<float>(maxSubTgt);
                if (normalTargetExt > 0u) way.normalTargetExt = normalTargetExt;
                if (ormTargetExt > 0u) way.ormTargetExt = ormTargetExt;
                way.texSlotCommitEpoch = commitEpoch;
                way.lastTexPollFrame = pollFrame;
                way.warmupPending = warmupPending;
                way.lastUsedFrame = curFrame;
                return;
            }
        }
    }

    void invalidateSingleFastDrawInfoDesc(const LLDrawInfo* info) noexcept
    {
        if (!info)
        {
            return;
        }
        const std::uint64_t h = hashDrawInfoPtr64(info);
        const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
        const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
        auto& shard = drawInfoCacheShards()[shardIdx];
        std::lock_guard<std::mutex> lock(shard.mutex);
        invalidateFastDrawInfoDescInSetLocked(shard.fastDescSets[fastSetIdx], info);
    }

    void clearAllDrawInfoCacheShards() noexcept
    {
        auto& shards = drawInfoCacheShards();
        for (auto& shard : shards)
        {
            std::lock_guard<std::mutex> lock(shard.mutex);
            for (auto& bset : shard.boundsSets)
            {
                for (auto& way : bset.ways)
                {
                    way.key = nullptr;
                    way.hasLocalBounds = false;
                    way.hasWorldBox = false;
                    way.lastValidatedGlobalVboEpoch = 0u;
                }
            }
            for (auto& fset : shard.fastDescSets)
            {
                for (auto& way : fset.ways)
                {
                    way.info = nullptr;
                }
            }
        }
    }

} // namespace firedodo_d3d12_scene

using namespace firedodo_d3d12_scene;

void firedodoUnregisterDrawInfoExtents(const LLDrawInfo* info) noexcept
{
    if (!info)
    {
        return;
    }
    const std::uint64_t h = hashDrawInfoPtr64(info);
    const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
    const std::size_t setIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoBoundsSetsPerShard - 1u));
    const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
    {
        auto& shard = drawInfoCacheShards()[shardIdx];
        std::lock_guard<std::mutex> lock(shard.mutex);
        for (auto& way : shard.boundsSets[setIdx].ways)
        {
            if (way.key == info)
            {
                way.key = nullptr;
                way.hasLocalBounds = false;
                way.hasWorldBox = false;
                way.lastValidatedGlobalVboEpoch = 0u;
            }
        }
        for (auto& way : shard.fastDescSets[fastSetIdx].ways)
        {
            if (way.info == info)
            {
                // Do not retire way.sliceCacheKey here: staticVboSliceCache is keyed by VBO
                // identity/epoch, not LLDrawInfo*. llvovolume.cpp:6769/7471 and ~LLDrawInfo()
                // unregister still-live draw infos, which caused massive StaticArena churn,
                // periodic GPU compactions, and DXR BLAS wipes. Mutated/destroyed VBOs are
                // retired by onVboSerialInvalidatedHook; idle slices by pruneStaticAndRiggedSliceCaches().
                way.info = nullptr;
            }
        }
    }
}

extern uint64_t firedodoGetDrawInfoBoundsVboShardEpoch(const LLVertexBuffer* vb) noexcept;

namespace
{
struct FiredodoThreadLastVboSerialCache
{
    const LLVertexBuffer* vb = nullptr;
    U32 frame = 0xFFFFFFFFu;
    uint64_t shardEpoch = 0u;
    uint64_t serial = 0u;
    uint32_t epoch = 0u;
};

constexpr std::size_t kThreadWorldSphereVboCacheSlots = 8u;
thread_local std::array<FiredodoThreadLastVboSerialCache, kThreadWorldSphereVboCacheSlots> sThreadLastWorldSphereVboCache{};

inline std::size_t threadWorldSphereVboSlotIdx(const LLVertexBuffer* vb) noexcept
{
    const auto addr = static_cast<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(vb));
    return static_cast<std::size_t>(((addr >> 6u) ^ (addr >> 13u)) & (kThreadWorldSphereVboCacheSlots - 1u));
}
}

void firedodoRegisterDrawInfoExtents(
    const LLDrawInfo* info,
    const F32* extMin,
    const F32* extMax,
    bool expandExisting) noexcept
{
    if (!info)
    {
        return;
    }
    if (!extMin || !extMax)
    {
        firedodoUnregisterDrawInfoExtents(info);
        return;
    }
    const LLVertexBuffer* vbPtr = info->mVertexBuffer.get();
    firedodoMarkVboTrackedForDrawInfoBounds(vbPtr);
    const uint64_t curGlobalVboEpoch = firedodoGetDrawInfoBoundsVboShardEpoch(vbPtr);
    uint64_t vboSerial = 0u;
    uint32_t vboEpoch = 0u;
    firedodoQueryVertexBufferSerialAndEpoch(vbPtr, vboSerial, vboEpoch);

    const U32 curFrame = static_cast<U32>(LLFrameTimer::getFrameCount());
    if (vbPtr != nullptr)
    {
        auto& vboSlot = sThreadLastWorldSphereVboCache[threadWorldSphereVboSlotIdx(vbPtr)];
        if (vboSlot.vb == vbPtr)
        {
            vboSlot.frame = curFrame;
            vboSlot.shardEpoch = curGlobalVboEpoch;
            vboSlot.serial = vboSerial;
            vboSlot.epoch = vboEpoch;
        }
    }
    const std::uint64_t h = hashDrawInfoPtr64(info);
    const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
    const std::size_t setIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoBoundsSetsPerShard - 1u));
    const std::size_t fastSetIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoFastDescSetsPerShard - 1u));
    auto& shard = drawInfoCacheShards()[shardIdx];
    std::lock_guard<std::mutex> lock(shard.mutex);
    invalidateFastDrawInfoDescInSetLocked(shard.fastDescSets[fastSetIdx], info);
    auto& bset = shard.boundsSets[setIdx];

    if (!expandExisting)
    {
        auto& slot = allocateDrawInfoBoundsSlotLocked(bset, info);
        FiredodoDrawInfoExtentsEntry entry{};
        entry.key = info;
        entry.vb = vbPtr;
        entry.vboSerial = vboSerial;
        entry.vboEpoch = vboEpoch;
        entry.lastValidatedGlobalVboEpoch = curGlobalVboEpoch;
        entry.vStart = info->mStart;
        entry.vEnd = info->mEnd;
        entry.iCount = info->mCount;
        entry.iOffset = info->mOffset;
        entry.hasLocalBounds = true;
        entry.minE = {extMin[0], extMin[1], extMin[2]};
        entry.maxE = {extMax[0], extMax[1], extMax[2]};
        entry.lastUsedFrame = curFrame;
        slot = entry;
        return;
    }

    auto* existing = findDrawInfoBoundsInSetLocked(bset, info);
    if (!existing ||
        !existing->hasLocalBounds ||
        existing->vb != vbPtr ||
        existing->vboSerial != vboSerial ||
        existing->vboEpoch != vboEpoch)
    {
        auto& slot = existing ? *existing : allocateDrawInfoBoundsSlotLocked(bset, info);
        FiredodoDrawInfoExtentsEntry entry{};
        entry.key = info;
        entry.vb = vbPtr;
        entry.vboSerial = vboSerial;
        entry.vboEpoch = vboEpoch;
        entry.lastValidatedGlobalVboEpoch = curGlobalVboEpoch;
        entry.vStart = info->mStart;
        entry.vEnd = info->mEnd;
        entry.iCount = info->mCount;
        entry.iOffset = info->mOffset;
        entry.hasLocalBounds = true;
        entry.minE = {extMin[0], extMin[1], extMin[2]};
        entry.maxE = {extMax[0], extMax[1], extMax[2]};
        entry.lastUsedFrame = curFrame;
        slot = entry;
    }
    else
    {
        existing->vEnd = info->mEnd;
        existing->iCount = info->mCount;
        existing->minE[0] = std::min(existing->minE[0], extMin[0]);
        existing->minE[1] = std::min(existing->minE[1], extMin[1]);
        existing->minE[2] = std::min(existing->minE[2], extMin[2]);
        existing->maxE[0] = std::max(existing->maxE[0], extMax[0]);
        existing->maxE[1] = std::max(existing->maxE[1], extMax[1]);
        existing->maxE[2] = std::max(existing->maxE[2], extMax[2]);
        existing->hasWorldBox = false;
        existing->lastDistFrame = 0u;
        existing->lastUsedFrame = curFrame;
        existing->lastValidatedGlobalVboEpoch = curGlobalVboEpoch;
    }
}

bool firedodoQueryOrCacheDrawInfoWorldSphere(
    const LLDrawInfo* drawInfo,
    const F32* rawVboPosBytes,
    U32 vboPosStrideBytes,
    F32 outWorldCenter[3],
    F32* outWorldRadius)
{
    if (!drawInfo || !outWorldCenter || !outWorldRadius)
    {
        return false;
    }

    const LLVertexBuffer* vbPtr = drawInfo->mVertexBuffer.get();
    const U32 curFrame = static_cast<U32>(LLFrameTimer::getFrameCount());
    const F32* mm = drawInfo->mModelMatrix ? &drawInfo->mModelMatrix->mMatrix[0][0] : nullptr;
    const std::uint64_t h = hashDrawInfoPtr64(drawInfo);
    const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
    const std::size_t setIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoBoundsSetsPerShard - 1u));
    auto& shard = drawInfoCacheShards()[shardIdx];
    const uint64_t curGlobalVboEpoch = firedodoGetDrawInfoBoundsVboShardEpoch(vbPtr);

    // Main-thread lock-free fast path during stateSort (boundsSets are only mutated on main thread):
    // when the global VBO epoch has not advanced since this entry was validated, skip both
    // firedodoQueryVertexBufferSerialAndEpoch (global VBO registry mutex) and shard.mutex.
    if (curGlobalVboEpoch != 0u)
    {
        auto* existingFast = findDrawInfoBoundsInSetLocked(shard.boundsSets[setIdx], drawInfo);
        if (existingFast &&
            existingFast->hasLocalBounds &&
            existingFast->vb == vbPtr &&
            existingFast->lastValidatedGlobalVboEpoch == curGlobalVboEpoch &&
            existingFast->vStart == drawInfo->mStart &&
            existingFast->vEnd == drawInfo->mEnd)
        {
            existingFast->lastUsedFrame = curFrame;
            bool worldBoxRecomputed = false;
            updateDrawInfoEntryWorldTransform(*existingFast, mm, curFrame, worldBoxRecomputed);
            if (worldBoxRecomputed)
            {
                existingFast->lastDistFrame = 0u;
            }
            outWorldCenter[0] = existingFast->worldCenter[0];
            outWorldCenter[1] = existingFast->worldCenter[1];
            outWorldCenter[2] = existingFast->worldCenter[2];
            *outWorldRadius = existingFast->worldRadius;
            return true;
        }
    }

    uint64_t vboSerial = 0u;
    uint32_t vboEpoch = 0u;
    auto& vboSlot = sThreadLastWorldSphereVboCache[threadWorldSphereVboSlotIdx(vbPtr)];
    if (vbPtr != nullptr &&
        vboSlot.vb == vbPtr &&
        vboSlot.frame == curFrame &&
        vboSlot.shardEpoch == curGlobalVboEpoch)
    {
        vboSerial = vboSlot.serial;
        vboEpoch = vboSlot.epoch;
    }
    else
    {
        firedodoMarkVboTrackedForDrawInfoBounds(vbPtr);
        firedodoQueryVertexBufferSerialAndEpoch(vbPtr, vboSerial, vboEpoch);
        if (vbPtr != nullptr)
        {
            vboSlot.vb = vbPtr;
            vboSlot.frame = curFrame;
            vboSlot.shardEpoch = curGlobalVboEpoch;
            vboSlot.serial = vboSerial;
            vboSlot.epoch = vboEpoch;
        }
    }

    {
        std::lock_guard<std::mutex> lock(shard.mutex);
        auto* existing = findDrawInfoBoundsInSetLocked(shard.boundsSets[setIdx], drawInfo);
        if (existing &&
            existing->hasLocalBounds &&
            existing->vb == vbPtr &&
            existing->vboSerial == vboSerial &&
            existing->vboEpoch == vboEpoch &&
            existing->vStart == drawInfo->mStart &&
            existing->vEnd == drawInfo->mEnd)
        {
            existing->lastUsedFrame = curFrame;
            existing->lastValidatedGlobalVboEpoch = curGlobalVboEpoch;
            bool worldBoxRecomputed = false;
            updateDrawInfoEntryWorldTransform(*existing, mm, curFrame, worldBoxRecomputed);
            if (worldBoxRecomputed)
            {
                existing->lastDistFrame = 0u;
            }
            outWorldCenter[0] = existing->worldCenter[0];
            outWorldCenter[1] = existing->worldCenter[1];
            outWorldCenter[2] = existing->worldCenter[2];
            *outWorldRadius = existing->worldRadius;
            return true;
        }
    }

    const U32 vStart = drawInfo->mStart;
    const U32 vEnd = drawInfo->mEnd;
    if (vEnd < vStart)
    {
        return false;
    }
    const U8* posByteBase = reinterpret_cast<const U8*>(rawVboPosBytes);
    U32 strideBytes = vboPosStrideBytes;
    if ((!posByteBase || strideBytes < 12u) &&
        vbPtr &&
        vbPtr->hasDataType(LLVertexBuffer::TYPE_VERTEX) &&
        vbPtr->getMappedData())
    {
        posByteBase = vbPtr->getMappedData() + vbPtr->getOffset(LLVertexBuffer::TYPE_VERTEX);
        strideBytes = static_cast<U32>(sizeof(LLVector4a));
    }
    if (!posByteBase || strideBytes < 12u)
    {
        return false;
    }
    if (vbPtr)
    {
        const U32 numVertsTotal = vbPtr->getNumVerts();
        if (vStart >= numVertsTotal || vEnd >= numVertsTotal)
        {
            return false;
        }
    }

    float lMinX = 1e30f, lMinY = 1e30f, lMinZ = 1e30f;
    float lMaxX = -1e30f, lMaxY = -1e30f, lMaxZ = -1e30f;
    bool anyValid = false;
    auto sampleVertex = [&](U32 vi) noexcept {
        const F32* p = reinterpret_cast<const F32*>(posByteBase + static_cast<std::size_t>(vi) * strideBytes);
        if (!p || !std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
        {
            return;
        }
        lMinX = std::min(lMinX, p[0]);
        lMinY = std::min(lMinY, p[1]);
        lMinZ = std::min(lMinZ, p[2]);
        lMaxX = std::max(lMaxX, p[0]);
        lMaxY = std::max(lMaxY, p[1]);
        lMaxZ = std::max(lMaxZ, p[2]);
        anyValid = true;
    };

    const U32 span = (vEnd - vStart) + 1u;
    const U32 step = (span <= 4096u) ? 1u : std::max<U32>(1u, span / 1024u);
    for (U32 vi = vStart; vi <= vEnd; vi += step)
    {
        sampleVertex(vi);
    }
    if (step > 1u)
    {
        sampleVertex(vEnd);
    }
    if (!anyValid ||
        lMinX < -1e6f || lMinY < -1e6f || lMinZ < -1e6f ||
        lMaxX > 1e6f || lMaxY > 1e6f || lMaxZ > 1e6f)
    {
        return false;
    }

    FiredodoDrawInfoExtentsEntry newEntry{};
    newEntry.key = drawInfo;
    newEntry.vb = vbPtr;
    newEntry.vboSerial = vboSerial;
    newEntry.vboEpoch = vboEpoch;
    newEntry.lastValidatedGlobalVboEpoch = curGlobalVboEpoch;
    newEntry.vStart = drawInfo->mStart;
    newEntry.vEnd = drawInfo->mEnd;
    newEntry.iCount = drawInfo->mCount;
    newEntry.iOffset = drawInfo->mOffset;
    newEntry.hasLocalBounds = true;
    newEntry.minE = {lMinX, lMinY, lMinZ};
    newEntry.maxE = {lMaxX, lMaxY, lMaxZ};
    newEntry.lastUsedFrame = curFrame;
    bool dummyRecomputed = false;
    updateDrawInfoEntryWorldTransform(newEntry, mm, curFrame, dummyRecomputed);

    outWorldCenter[0] = newEntry.worldCenter[0];
    outWorldCenter[1] = newEntry.worldCenter[1];
    outWorldCenter[2] = newEntry.worldCenter[2];
    *outWorldRadius = newEntry.worldRadius;

    std::lock_guard<std::mutex> lock(shard.mutex);
    auto& slot = allocateDrawInfoBoundsSlotLocked(shard.boundsSets[setIdx], drawInfo);
    slot = newEntry;
    return true;
}

