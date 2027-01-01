// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_d3d12_step2a_cache_internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <locale>
#include <mutex>
#include <sstream>

namespace firedodo_step2a_cache
{
namespace
{
    std::atomic<std::uint64_t> sVolumeOctreeEpoch{1u};
    std::atomic<std::uint64_t> sBridgePartitionRevision{1u};
    std::atomic<std::uint64_t> sLateVboInvalidationEpoch{1u};
    std::atomic<std::uint64_t> sGltfMaterialMutationEpoch{1u};
    std::atomic<std::uint64_t> sOwnerFaceBindingEpoch{1u};
    std::atomic<int> sRetainedStep2bOctTestOverride{-1};

    inline std::int32_t quantizeFloat(float value, float scale) noexcept
    {
        if (!std::isfinite(value))
        {
            return 0;
        }
        const double scaled = std::clamp(
            static_cast<double>(value) * static_cast<double>(scale),
            -2000000000.0,
            2000000000.0);
        return static_cast<std::int32_t>(std::llround(scaled));
    }

    inline std::uint64_t fnvMixU64(std::uint64_t h, std::uint64_t v) noexcept
    {
        h ^= v;
        h *= 1099511628211ULL;
        return h;
    }

    inline std::array<double, 6> pbrRoleUvMatrixDouble(
        double scaleU,
        double scaleV,
        double rot,
        double offsetU,
        double offsetV) noexcept
    {
        const double c = std::cos(rot);
        const double s = std::sin(rot);
        return {
            c * scaleU,
            -s * scaleV,
            s * scaleV + offsetU,
            s * scaleU,
            c * scaleV,
            1.0 - c * scaleV - offsetV};
    }
} // namespace

void noteVolumeOctreeMutation() noexcept
{
    sVolumeOctreeEpoch.fetch_add(1u, std::memory_order_release);
}

std::uint64_t volumeOctreeEpoch() noexcept
{
    return sVolumeOctreeEpoch.load(std::memory_order_acquire);
}

void noteBridgePartitionMutation() noexcept
{
    sBridgePartitionRevision.fetch_add(1u, std::memory_order_release);
}

std::uint64_t bridgePartitionRevision() noexcept
{
    return sBridgePartitionRevision.load(std::memory_order_acquire);
}

void noteLateVboInvalidation() noexcept
{
    sLateVboInvalidationEpoch.fetch_add(1u, std::memory_order_release);
}

std::uint64_t lateVboInvalidationEpoch() noexcept
{
    return sLateVboInvalidationEpoch.load(std::memory_order_acquire);
}

void noteGltfMaterialMutation() noexcept
{
    sGltfMaterialMutationEpoch.fetch_add(1u, std::memory_order_release);
}

std::uint64_t gltfMaterialMutationEpoch() noexcept
{
    return sGltfMaterialMutationEpoch.load(std::memory_order_acquire);
}

void noteOwnerFaceBindingMutation(
    const void* obj,
    std::uint32_t ownerAvatarLocalId) noexcept
{
    sOwnerFaceBindingEpoch.fetch_add(1u, std::memory_order_release);
    threadAttachmentInvalidationTracker().noteFaceBindingMutation(obj, ownerAvatarLocalId);
}

std::uint64_t ownerFaceBindingEpoch() noexcept
{
    return sOwnerFaceBindingEpoch.load(std::memory_order_acquire);
}

// ---------------------------------------------------------------------------
// Mirror-probe distance cache
// ---------------------------------------------------------------------------
bool MirrorPlaneCacheKey::operator==(const MirrorPlaneCacheKey& o) const noexcept
{
    return regionHandle == o.regionHandle &&
        probeLocalId == o.probeLocalId &&
        normAxisIdx == o.normAxisIdx &&
        centerMm[0] == o.centerMm[0] &&
        centerMm[1] == o.centerMm[1] &&
        centerMm[2] == o.centerMm[2] &&
        normQ[0] == o.normQ[0] &&
        normQ[1] == o.normQ[1] &&
        normQ[2] == o.normQ[2] &&
        rotQ[0] == o.rotQ[0] &&
        rotQ[1] == o.rotQ[1] &&
        rotQ[2] == o.rotQ[2] &&
        rotQ[3] == o.rotQ[3] &&
        scaleMm[0] == o.scaleMm[0] &&
        scaleMm[1] == o.scaleMm[1] &&
        scaleMm[2] == o.scaleMm[2];
}

MirrorPlaneCacheKey makeMirrorPlaneCacheKey(
    std::uint64_t regionHandle,
    std::uint32_t probeLocalId,
    const float planeCenter[3],
    const float planeNorm[3],
    const float boxRotXYZW[4],
    const float boxScales[3],
    int normAxisIdx) noexcept
{
    MirrorPlaneCacheKey key{};
    key.regionHandle = regionHandle;
    key.probeLocalId = probeLocalId;
    key.normAxisIdx = static_cast<std::int32_t>(normAxisIdx);
    if (planeCenter)
    {
        key.centerMm[0] = quantizeFloat(planeCenter[0], 1000.0f);
        key.centerMm[1] = quantizeFloat(planeCenter[1], 1000.0f);
        key.centerMm[2] = quantizeFloat(planeCenter[2], 1000.0f);
    }
    if (planeNorm)
    {
        std::int32_t n[3] = {
            quantizeFloat(planeNorm[0], 10000.0f),
            quantizeFloat(planeNorm[1], 10000.0f),
            quantizeFloat(planeNorm[2], 10000.0f)};
        // Round 10: Canonicalize plane normal sign so walking past a mirror plane (+N vs -N)
        // shares the exact same cache key instead of thrashing 3 misses per crossing.
        bool flipNorm = false;
        for (int i = 2; i >= 0; --i)
        {
            if (n[i] != 0)
            {
                flipNorm = (n[i] < 0);
                break;
            }
        }
        if (flipNorm)
        {
            for (int i = 0; i < 3; ++i)
            {
                n[i] = -n[i];
            }
        }
        key.normQ[0] = n[0];
        key.normQ[1] = n[1];
        key.normQ[2] = n[2];
    }
    if (boxRotXYZW)
    {
        std::int32_t q[4] = {
            quantizeFloat(boxRotXYZW[0], 10000.0f),
            quantizeFloat(boxRotXYZW[1], 10000.0f),
            quantizeFloat(boxRotXYZW[2], 10000.0f),
            quantizeFloat(boxRotXYZW[3], 10000.0f)};
        // Canonicalize quaternion sign so q and -q share the exact same cache key.
        bool flipSign = false;
        for (int i = 3; i >= 0; --i)
        {
            if (q[i] != 0)
            {
                flipSign = (q[i] < 0);
                break;
            }
        }
        if (flipSign)
        {
            for (int i = 0; i < 4; ++i)
            {
                q[i] = -q[i];
            }
        }
        for (int i = 0; i < 4; ++i)
        {
            key.rotQ[i] = q[i];
        }
    }
    if (boxScales)
    {
        key.scaleMm[0] = quantizeFloat(boxScales[0], 1000.0f);
        key.scaleMm[1] = quantizeFloat(boxScales[1], 1000.0f);
        key.scaleMm[2] = quantizeFloat(boxScales[2], 1000.0f);
    }
    return key;
}

std::uint64_t MirrorProbeDistanceCache::hashKey(const MirrorPlaneCacheKey& key) noexcept
{
    std::uint64_t h = 14695981039346656037ULL;
    h = fnvMixU64(h, key.regionHandle);
    h = fnvMixU64(h, (static_cast<std::uint64_t>(key.probeLocalId) << 32u) |
                     static_cast<std::uint32_t>(key.normAxisIdx));
    for (int i = 0; i < 3; ++i)
    {
        h = fnvMixU64(h, static_cast<std::uint32_t>(key.centerMm[i]));
        h = fnvMixU64(h, static_cast<std::uint32_t>(key.normQ[i]));
        h = fnvMixU64(h, static_cast<std::uint32_t>(key.scaleMm[i]));
    }
    for (int i = 0; i < 4; ++i)
    {
        h = fnvMixU64(h, static_cast<std::uint32_t>(key.rotQ[i]));
    }
    h ^= (h >> 33u);
    h *= 0xff51afd7ed558ccdULL;
    h ^= (h >> 33u);
    h *= 0xc4ceb9fe1a85ec53ULL;
    h ^= (h >> 33u);
    return (h != 0u) ? h : 1ULL;
}

bool MirrorProbeDistanceCache::lookup(
    const MirrorPlaneCacheKey& key,
    std::uint64_t curVolumeOctreeEpoch,
    std::uint32_t frameNum,
    std::int32_t numObjects,
    std::uint32_t deadObjectCount,
    float& outMinDist) noexcept
{
    const std::uint64_t h = hashKey(key);
    const std::size_t startIdx = static_cast<std::size_t>(h & (kCapacity - 1u));
    for (std::size_t probe = 0u; probe < 8u; ++probe)
    {
        Entry& e = mEntries[(startIdx + probe) & (kCapacity - 1u)];
        if (!e.occupied)
        {
            break;
        }
        if (e.keyHash == h && e.key == key)
        {
            const bool epochOk = (e.volumeOctreeEpoch == curVolumeOctreeEpoch);
            const bool frameOk = (frameNum >= e.cachedFrame) &&
                ((frameNum - e.cachedFrame) < kMaxStaleFrames);
            const bool smallWorldOk = (numObjects > kSmallWorldLinearLimit) ||
                (e.smallWorldObjCount == numObjects && e.smallWorldDeadCount == deadObjectCount);
            if (epochOk && frameOk && smallWorldOk)
            {
                outMinDist = e.minDist;
                ++mStats.hits;
                return true;
            }
            ++mStats.staleEvictions;
            ++mStats.misses;
            return false;
        }
    }
    ++mStats.misses;
    return false;
}

void MirrorProbeDistanceCache::store(
    const MirrorPlaneCacheKey& key,
    std::uint64_t curVolumeOctreeEpoch,
    std::uint32_t frameNum,
    std::int32_t numObjects,
    std::uint32_t deadObjectCount,
    float minDist) noexcept
{
    const std::uint64_t h = hashKey(key);
    const std::size_t startIdx = static_cast<std::size_t>(h & (kCapacity - 1u));
    std::size_t exactIdx = kCapacity;
    std::size_t firstEmptyIdx = kCapacity;
    std::size_t firstStaleIdx = kCapacity;
    std::size_t oldestIdx = startIdx;
    std::uint32_t oldestFrame = mEntries[startIdx].cachedFrame;

    for (std::size_t probe = 0u; probe < 8u; ++probe)
    {
        const std::size_t idx = (startIdx + probe) & (kCapacity - 1u);
        Entry& e = mEntries[idx];
        if (!e.occupied)
        {
            firstEmptyIdx = idx;
            break;
        }
        if (e.keyHash == h && e.key == key)
        {
            exactIdx = idx;
            break;
        }
        if (firstStaleIdx == kCapacity &&
            (e.volumeOctreeEpoch != curVolumeOctreeEpoch ||
             frameNum < e.cachedFrame ||
             (frameNum - e.cachedFrame) >= kMaxStaleFrames))
        {
            firstStaleIdx = idx;
        }
        if (e.cachedFrame < oldestFrame)
        {
            oldestFrame = e.cachedFrame;
            oldestIdx = idx;
        }
    }
    std::size_t targetIdx = oldestIdx;
    if (exactIdx != kCapacity)
    {
        targetIdx = exactIdx;
    }
    else if (firstStaleIdx != kCapacity)
    {
        targetIdx = firstStaleIdx;
    }
    else if (firstEmptyIdx != kCapacity)
    {
        targetIdx = firstEmptyIdx;
    }

    Entry& dst = mEntries[targetIdx];
    dst.key = key;
    dst.keyHash = h;
    dst.volumeOctreeEpoch = curVolumeOctreeEpoch;
    dst.cachedFrame = frameNum;
    dst.smallWorldObjCount = numObjects;
    dst.smallWorldDeadCount = deadObjectCount;
    dst.minDist = minDist;
    dst.occupied = true;
    ++mStats.stores;
}

void MirrorProbeDistanceCache::clear() noexcept
{
    for (Entry& e : mEntries)
    {
        e.occupied = false;
    }
    mNextOverwriteCursor = 0u;
}

MirrorProbeDistanceCache& threadMirrorProbeCache() noexcept
{
    static thread_local MirrorProbeDistanceCache sCache;
    return sCache;
}

// ---------------------------------------------------------------------------
// Selective attachment-owner invalidation tracker
// ---------------------------------------------------------------------------
void AttachmentOwnerInvalidationTracker::registerAvatar(const void* avatarPtr, std::uint32_t avatarLocalId) noexcept
{
    if (!avatarPtr)
    {
        return;
    }
    try
    {
        mTrackedAvatars[avatarPtr] = avatarLocalId;
    }
    catch (...)
    {
        mPendingFullBranchFlush = true;
        mPendingOwnerTableDirty = true;
    }
}

void AttachmentOwnerInvalidationTracker::registerSinglePrimRoot(const void* rootPtr, std::uint32_t avatarLocalId) noexcept
{
    if (!rootPtr)
    {
        return;
    }
    try
    {
        mNodeToRoot[rootPtr] = rootPtr;
        mRootToAvatarLocalId[rootPtr] = avatarLocalId;
    }
    catch (...)
    {
        mPendingFullBranchFlush = true;
        mPendingOwnerTableDirty = true;
    }
}

void AttachmentOwnerInvalidationTracker::unregisterSinglePrimRoot(const void* rootPtr) noexcept
{
    if (!rootPtr)
    {
        return;
    }
    if (mRootToNodes.find(rootPtr) != mRootToNodes.end())
    {
        return;
    }
    auto itMap = mNodeToRoot.find(rootPtr);
    if (itMap != mNodeToRoot.end() && itMap->second == rootPtr)
    {
        mNodeToRoot.erase(itMap);
    }
    mRootToAvatarLocalId.erase(rootPtr);
}

void AttachmentOwnerInvalidationTracker::unregisterAvatarSinglePrims(std::uint32_t avatarLocalId) noexcept
{
    if (avatarLocalId == 0u)
    {
        return;
    }
    for (auto it = mRootToAvatarLocalId.begin(); it != mRootToAvatarLocalId.end();)
    {
        if (it->second == avatarLocalId && mRootToNodes.find(it->first) == mRootToNodes.end())
        {
            auto itMap = mNodeToRoot.find(it->first);
            if (itMap != mNodeToRoot.end() && itMap->second == it->first)
            {
                mNodeToRoot.erase(itMap);
            }
            it = mRootToAvatarLocalId.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void AttachmentOwnerInvalidationTracker::registerBranch(
    const void* rootPtr,
    const void* const* nodePtrs,
    std::size_t nodeCount,
    std::uint32_t avatarLocalId) noexcept
{
    if (!rootPtr)
    {
        return;
    }
    unregisterBranch(rootPtr);
    try
    {
        auto& storedNodes = mRootToNodes[rootPtr];
        storedNodes.reserve(nodeCount + 1u);
        storedNodes.push_back(rootPtr);
        mNodeToRoot[rootPtr] = rootPtr;
        if (nodePtrs)
        {
            for (std::size_t i = 0u; i < nodeCount; ++i)
            {
                const void* np = nodePtrs[i];
                if (!np || np == rootPtr)
                {
                    continue;
                }
                storedNodes.push_back(np);
                mNodeToRoot[np] = rootPtr;
            }
        }
        mRootToAvatarLocalId[rootPtr] = avatarLocalId;
    }
    catch (...)
    {
        mPendingFullBranchFlush = true;
        mPendingOwnerTableDirty = true;
    }
}

void AttachmentOwnerInvalidationTracker::unregisterBranch(const void* rootPtr) noexcept
{
    if (!rootPtr)
    {
        return;
    }
    auto itNodes = mRootToNodes.find(rootPtr);
    if (itNodes != mRootToNodes.end())
    {
        for (const void* np : itNodes->second)
        {
            auto itMap = mNodeToRoot.find(np);
            if (itMap != mNodeToRoot.end() && itMap->second == rootPtr)
            {
                mNodeToRoot.erase(itMap);
            }
        }
        mRootToNodes.erase(itNodes);
    }
    else
    {
        auto itMap = mNodeToRoot.find(rootPtr);
        if (itMap != mNodeToRoot.end() && itMap->second == rootPtr)
        {
            mNodeToRoot.erase(itMap);
        }
    }
    mRootToAvatarLocalId.erase(rootPtr);
}

void AttachmentOwnerInvalidationTracker::clearTrackedAvatarsAndSinglePrims() noexcept
{
    mTrackedAvatars.clear();
    // Remove single-prim roots (entries in mRootToAvatarLocalId that are not multi-prim branches in mRootToNodes).
    for (auto it = mRootToAvatarLocalId.begin(); it != mRootToAvatarLocalId.end();)
    {
        if (mRootToNodes.find(it->first) == mRootToNodes.end())
        {
            auto itMap = mNodeToRoot.find(it->first);
            if (itMap != mNodeToRoot.end() && itMap->second == it->first)
            {
                mNodeToRoot.erase(itMap);
            }
            it = mRootToAvatarLocalId.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void AttachmentOwnerInvalidationTracker::clearTrackedBranches() noexcept
{
    mNodeToRoot.clear();
    mRootToNodes.clear();
    mRootToAvatarLocalId.clear();
}

void AttachmentOwnerInvalidationTracker::clearAll() noexcept
{
    mNodeToRoot.clear();
    mRootToNodes.clear();
    mRootToAvatarLocalId.clear();
    mTrackedAvatars.clear();
    mPendingDirtyRoots.clear();
    mPendingDirtyAvatarLocalIds.clear();
    mPendingFaceBindingVerifyAvatarLocalIds.clear();
    mPendingOwnerTableDirty = false;
    mPendingFullBranchFlush = false;
    mPendingAnyFaceBindingVerify = false;
    mFaceBindingMutSinceConsume = 0u;
}

bool AttachmentOwnerInvalidationTracker::isTrackedObject(const void* obj) const noexcept
{
    if (!obj)
    {
        return false;
    }
    return (mNodeToRoot.find(obj) != mNodeToRoot.end()) ||
        (mTrackedAvatars.find(obj) != mTrackedAvatars.end());
}

std::uint32_t AttachmentOwnerInvalidationTracker::findAvatarLocalIdForRoot(const void* rootPtr) const noexcept
{
    if (!rootPtr)
    {
        return 0u;
    }
    const auto it = mRootToAvatarLocalId.find(rootPtr);
    return (it != mRootToAvatarLocalId.end()) ? it->second : 0u;
}

void AttachmentOwnerInvalidationTracker::markAvatarIdDirtyLocked(std::uint32_t avatarLocalId) noexcept
{
    if (avatarLocalId == 0u || mPendingFullBranchFlush)
    {
        return;
    }
    if (std::find(mPendingDirtyAvatarLocalIds.begin(), mPendingDirtyAvatarLocalIds.end(), avatarLocalId) !=
        mPendingDirtyAvatarLocalIds.end())
    {
        return;
    }
    if (mPendingDirtyAvatarLocalIds.size() >= kMaxDirtyRootsBeforeFullFlush)
    {
        mPendingFullBranchFlush = true;
        mPendingDirtyRoots.clear();
        mPendingDirtyAvatarLocalIds.clear();
        return;
    }
    try
    {
        mPendingDirtyAvatarLocalIds.push_back(avatarLocalId);
    }
    catch (...)
    {
        mPendingFullBranchFlush = true;
        mPendingDirtyRoots.clear();
        mPendingDirtyAvatarLocalIds.clear();
    }
}

void AttachmentOwnerInvalidationTracker::markRootDirtyLocked(const void* rootPtr) noexcept
{
    if (!rootPtr || mPendingFullBranchFlush)
    {
        return;
    }
    const auto itAv = mRootToAvatarLocalId.find(rootPtr);
    if (itAv != mRootToAvatarLocalId.end() && itAv->second != 0u)
    {
        markAvatarIdDirtyLocked(itAv->second);
        if (mPendingFullBranchFlush)
        {
            return;
        }
    }
    if (std::find(mPendingDirtyRoots.begin(), mPendingDirtyRoots.end(), rootPtr) != mPendingDirtyRoots.end())
    {
        return;
    }
    if (mPendingDirtyRoots.size() >= kMaxDirtyRootsBeforeFullFlush)
    {
        mPendingFullBranchFlush = true;
        mPendingDirtyRoots.clear();
        mPendingDirtyAvatarLocalIds.clear();
        return;
    }
    try
    {
        mPendingDirtyRoots.push_back(rootPtr);
    }
    catch (...)
    {
        mPendingFullBranchFlush = true;
        mPendingDirtyRoots.clear();
        mPendingDirtyAvatarLocalIds.clear();
    }
}

void AttachmentOwnerInvalidationTracker::markAvatarRootsDirtyLocked(std::uint32_t avatarLocalId) noexcept
{
    if (avatarLocalId == 0u || mPendingFullBranchFlush)
    {
        return;
    }
    markAvatarIdDirtyLocked(avatarLocalId);
    if (mPendingFullBranchFlush)
    {
        return;
    }
    for (const auto& kv : mRootToAvatarLocalId)
    {
        if (kv.second != avatarLocalId || !kv.first)
        {
            continue;
        }
        if (std::find(mPendingDirtyRoots.begin(), mPendingDirtyRoots.end(), kv.first) != mPendingDirtyRoots.end())
        {
            continue;
        }
        if (mPendingDirtyRoots.size() >= kMaxDirtyRootsBeforeFullFlush)
        {
            mPendingFullBranchFlush = true;
            mPendingDirtyRoots.clear();
            mPendingDirtyAvatarLocalIds.clear();
            return;
        }
        try
        {
            mPendingDirtyRoots.push_back(kv.first);
        }
        catch (...)
        {
            mPendingFullBranchFlush = true;
            mPendingDirtyRoots.clear();
            mPendingDirtyAvatarLocalIds.clear();
            return;
        }
    }
}

bool AttachmentOwnerInvalidationTracker::noteChildrenMutation(
    const void* parentObj,
    const void* childObj,
    bool involvesAvatarOrAttachment,
    std::uint32_t ownerAvatarLocalId) noexcept
{
    const auto itParentNode = parentObj ? mNodeToRoot.find(parentObj) : mNodeToRoot.end();
    const auto itChildNode = childObj ? mNodeToRoot.find(childObj) : mNodeToRoot.end();
    const auto itParentAv = parentObj ? mTrackedAvatars.find(parentObj) : mTrackedAvatars.end();
    const auto itChildAv = childObj ? mTrackedAvatars.find(childObj) : mTrackedAvatars.end();

    const bool parentTracked = (itParentNode != mNodeToRoot.end()) || (itParentAv != mTrackedAvatars.end());
    const bool childTracked = (itChildNode != mNodeToRoot.end()) || (itChildAv != mTrackedAvatars.end());

    if (!involvesAvatarOrAttachment && !parentTracked && !childTracked)
    {
        ++mSkippedWorldSinceConsume;
        ++mTotalSkippedWorldMutations;
        return false;
    }

    ++mAttachmentRevision;
    ++mAttachmentMutSinceConsume;
    ++mTotalAttachmentMutations;
    mPendingOwnerTableDirty = true;

    bool targetedAny = false;
    if (ownerAvatarLocalId != 0u)
    {
        markAvatarIdDirtyLocked(ownerAvatarLocalId);
    }
    if (itParentNode != mNodeToRoot.end())
    {
        markRootDirtyLocked(itParentNode->second);
        targetedAny = true;
    }
    if (itChildNode != mNodeToRoot.end())
    {
        markRootDirtyLocked(itChildNode->second);
        targetedAny = true;
    }
    if (itParentAv != mTrackedAvatars.end())
    {
        markAvatarIdDirtyLocked(itParentAv->second);
        // A direct attach/detach on a tracked avatar does not alter other avatars' cached branches.
        // If childObj was a tracked root it was already dirtied above; if it is a new/unknown root
        // the incremental owner update will pick it up while reusing all other untouched branches.
        if (itChildNode == mNodeToRoot.end() && childObj != nullptr)
        {
            markRootDirtyLocked(childObj);
        }
        targetedAny = true;
    }
    if (itChildAv != mTrackedAvatars.end())
    {
        markAvatarRootsDirtyLocked(itChildAv->second);
        targetedAny = true;
    }
    if (!targetedAny)
    {
        if (ownerAvatarLocalId != 0u)
        {
            markAvatarRootsDirtyLocked(ownerAvatarLocalId);
            if (parentObj != nullptr) markRootDirtyLocked(parentObj);
            if (childObj != nullptr) markRootDirtyLocked(childObj);
        }
        else
        {
            mPendingFullBranchFlush = true;
        }
    }
    return true;
}

bool AttachmentOwnerInvalidationTracker::noteObjectMarkedDead(
    const void* obj,
    bool involvesAvatarOrAttachment,
    std::uint32_t ownerAvatarLocalId) noexcept
{
    if (!obj)
    {
        return false;
    }
    const auto itNode = mNodeToRoot.find(obj);
    const auto itAv = mTrackedAvatars.find(obj);
    const bool tracked = (itNode != mNodeToRoot.end()) || (itAv != mTrackedAvatars.end());
    if (!involvesAvatarOrAttachment && !tracked)
    {
        return false;
    }

    ++mAttachmentRevision;
    ++mAttachmentMutSinceConsume;
    ++mTotalAttachmentMutations;
    mPendingOwnerTableDirty = true;

    if (ownerAvatarLocalId != 0u)
    {
        markAvatarIdDirtyLocked(ownerAvatarLocalId);
    }
    if (itNode != mNodeToRoot.end())
    {
        markRootDirtyLocked(itNode->second);
    }
    if (itAv != mTrackedAvatars.end())
    {
        const std::uint32_t avId = (itAv->second != 0u) ? itAv->second : ownerAvatarLocalId;
        if (avId != 0u)
        {
            markAvatarRootsDirtyLocked(avId);
        }
        else
        {
            mPendingFullBranchFlush = true;
        }
        mTrackedAvatars.erase(itAv);
    }
    else if (itNode == mNodeToRoot.end())
    {
        if (ownerAvatarLocalId != 0u)
        {
            markAvatarRootsDirtyLocked(ownerAvatarLocalId);
            markRootDirtyLocked(obj);
        }
        else if (involvesAvatarOrAttachment)
        {
            mPendingFullBranchFlush = true;
        }
    }
    return true;
}

void AttachmentOwnerInvalidationTracker::markAvatarFaceBindingVerifyLocked(std::uint32_t avatarLocalId) noexcept
{
    if (avatarLocalId == 0u || mPendingAnyFaceBindingVerify)
    {
        return;
    }
    if (std::find(
            mPendingFaceBindingVerifyAvatarLocalIds.begin(),
            mPendingFaceBindingVerifyAvatarLocalIds.end(),
            avatarLocalId) != mPendingFaceBindingVerifyAvatarLocalIds.end())
    {
        return;
    }
    if (mPendingFaceBindingVerifyAvatarLocalIds.size() >= kMaxDirtyRootsBeforeFullFlush)
    {
        mPendingAnyFaceBindingVerify = true;
        mPendingFaceBindingVerifyAvatarLocalIds.clear();
        return;
    }
    try
    {
        mPendingFaceBindingVerifyAvatarLocalIds.push_back(avatarLocalId);
    }
    catch (...)
    {
        mPendingAnyFaceBindingVerify = true;
        mPendingFaceBindingVerifyAvatarLocalIds.clear();
    }
}

void AttachmentOwnerInvalidationTracker::noteFaceBindingMutation(
    const void* obj,
    std::uint32_t ownerAvatarLocalId) noexcept
{
    ++mFaceBindingMutSinceConsume;
    bool targeted = false;
    if (ownerAvatarLocalId != 0u)
    {
        markAvatarFaceBindingVerifyLocked(ownerAvatarLocalId);
        targeted = true;
    }
    if (obj != nullptr)
    {
        const auto itNode = mNodeToRoot.find(obj);
        if (itNode != mNodeToRoot.end())
        {
            const std::uint32_t rootAvId = findAvatarLocalIdForRoot(itNode->second);
            if (rootAvId != 0u)
            {
                markAvatarFaceBindingVerifyLocked(rootAvId);
                targeted = true;
            }
        }
        const auto itAv = mTrackedAvatars.find(obj);
        if (itAv != mTrackedAvatars.end() && itAv->second != 0u)
        {
            markAvatarFaceBindingVerifyLocked(itAv->second);
            targeted = true;
        }
    }
    if (!targeted)
    {
        mPendingAnyFaceBindingVerify = true;
    }
}

void AttachmentOwnerInvalidationTracker::consumePending(AttachmentInvalidationDelta& outDelta) noexcept
{
    outDelta.ownerTableDirty = mPendingOwnerTableDirty;
    outDelta.fullBranchFlushRequired = mPendingFullBranchFlush;
    outDelta.anyFaceBindingVerifyRequired = mPendingAnyFaceBindingVerify;
    outDelta.dirtyBranchRoots.swap(mPendingDirtyRoots);
    mPendingDirtyRoots.clear();
    outDelta.dirtyAvatarLocalIds.swap(mPendingDirtyAvatarLocalIds);
    mPendingDirtyAvatarLocalIds.clear();
    outDelta.faceBindingVerifyAvatarLocalIds.swap(mPendingFaceBindingVerifyAvatarLocalIds);
    mPendingFaceBindingVerifyAvatarLocalIds.clear();
    outDelta.skippedWorldMutationsSinceLastConsume = mSkippedWorldSinceConsume;
    outDelta.attachmentMutationsSinceLastConsume = mAttachmentMutSinceConsume;
    outDelta.faceBindingMutationsSinceLastConsume = mFaceBindingMutSinceConsume;

    mPendingOwnerTableDirty = false;
    mPendingFullBranchFlush = false;
    mPendingAnyFaceBindingVerify = false;
    mSkippedWorldSinceConsume = 0u;
    mAttachmentMutSinceConsume = 0u;
    mFaceBindingMutSinceConsume = 0u;
}

static thread_local bool sAttachmentInvalidationTrackerDestroyed = false;

AttachmentOwnerInvalidationTracker& threadAttachmentInvalidationTracker() noexcept
{
    static thread_local AttachmentOwnerInvalidationTracker sTracker;
    struct DestroyGuard
    {
        ~DestroyGuard() noexcept
        {
            sAttachmentInvalidationTrackerDestroyed = true;
        }
    };
    static thread_local DestroyGuard sGuard;
    return sTracker;
}

void noteObjectChildrenMutation(
    const void* parentObj,
    const void* childObj,
    bool involvesAvatarOrAttachment,
    std::uint32_t ownerAvatarLocalId) noexcept
{
    if (sAttachmentInvalidationTrackerDestroyed)
    {
        return;
    }
    (void)threadAttachmentInvalidationTracker().noteChildrenMutation(
        parentObj, childObj, involvesAvatarOrAttachment, ownerAvatarLocalId);
}

void noteObjectMarkedDead(
    const void* obj,
    bool involvesAvatarOrAttachment,
    std::uint32_t ownerAvatarLocalId) noexcept
{
    if (sAttachmentInvalidationTrackerDestroyed)
    {
        return;
    }
    (void)threadAttachmentInvalidationTracker().noteObjectMarkedDead(
        obj, involvesAvatarOrAttachment, ownerAvatarLocalId);
}

std::uint64_t attachmentHierarchyRevision() noexcept
{
    if (sAttachmentInvalidationTrackerDestroyed)
    {
        return 0u;
    }
    return threadAttachmentInvalidationTracker().attachmentRevision();
}

namespace
{
    std::mutex sDxrStaticEvictionMutex;
    std::vector<DxrStaticEvictionEvent> sDxrStaticEvictionQueue;
    bool sDxrStaticEvictionOverflowed = false;
    std::atomic<std::uint64_t> sDxrStaticEvictionSerial{0u};
}

void noteDxrStaticObjectEvicted(
    std::uint32_t localId,
    float wx,
    float wy,
    float wz,
    bool hasWorldPos) noexcept
{
    if (localId == 0u && !hasWorldPos)
    {
        return;
    }
    try
    {
        std::lock_guard<std::mutex> lock(sDxrStaticEvictionMutex);
        constexpr std::size_t kMaxPendingDxrEvictions = 2048u;
        if (sDxrStaticEvictionQueue.size() >= kMaxPendingDxrEvictions)
        {
            sDxrStaticEvictionQueue.clear();
            sDxrStaticEvictionOverflowed = true;
        }
        sDxrStaticEvictionQueue.push_back(DxrStaticEvictionEvent{localId, wx, wy, wz, hasWorldPos});
        sDxrStaticEvictionSerial.fetch_add(1u, std::memory_order_release);
    }
    catch (...)
    {
    }
}

std::uint64_t dxrStaticEvictionSerial() noexcept
{
    return sDxrStaticEvictionSerial.load(std::memory_order_acquire);
}

bool drainDxrStaticObjectEvictions(std::vector<DxrStaticEvictionEvent>& outEvents) noexcept
{
    outEvents.clear();
    try
    {
        std::lock_guard<std::mutex> lock(sDxrStaticEvictionMutex);
        outEvents.swap(sDxrStaticEvictionQueue);
        const bool overflowed = sDxrStaticEvictionOverflowed;
        sDxrStaticEvictionOverflowed = false;
        return overflowed;
    }
    catch (...)
    {
        return false;
    }
}

// ---------------------------------------------------------------------------
// Retained spatial-group helpers
// ---------------------------------------------------------------------------
RetainedScreenGoalDecision evaluateRetainedScreenGoalEscalation(
    std::uint32_t curGoal,
    std::uint32_t cachedScreenGoalDim,
    std::uint64_t primaryKey,
    std::uint32_t primaryTargetExt,
    std::uint64_t normalKey,
    std::uint32_t normalTargetExt,
    std::uint64_t ormKey,
    std::uint32_t ormTargetExt,
    std::uint64_t emissiveKey,
    std::uint32_t emissiveTargetExt) noexcept
{
    RetainedScreenGoalDecision out{};
    out.nextScreenGoalDim = std::max(curGoal, cachedScreenGoalDim);
    if (curGoal <= cachedScreenGoalDim)
    {
        return out;
    }
    if (primaryKey != 0u && primaryTargetExt < curGoal) out.upgradedRoleMask |= 1u;
    if (normalKey != 0u && normalTargetExt < curGoal) out.upgradedRoleMask |= 2u;
    if (ormKey != 0u && ormTargetExt < curGoal) out.upgradedRoleMask |= 4u;
    if (emissiveKey != 0u && emissiveTargetExt < curGoal) out.upgradedRoleMask |= 8u;
    out.needsTextureUpgrade = (out.upgradedRoleMask != 0u);
    if (out.needsTextureUpgrade)
    {
        out.nextMinVsize = static_cast<float>(curGoal) * static_cast<float>(curGoal);
    }
    return out;
}

RetainedScreenGoalDecision evaluateRetainedMultiSubScreenGoalEscalation(
    std::uint32_t curGoal,
    std::uint32_t cachedScreenGoalDim,
    const std::uint64_t* subKeys,
    const std::uint32_t* subTargetExts,
    std::size_t subCount,
    std::uint64_t normalKey,
    std::uint32_t normalTargetExt,
    std::uint64_t ormKey,
    std::uint32_t ormTargetExt,
    std::uint64_t emissiveKey,
    std::uint32_t emissiveTargetExt) noexcept
{
    RetainedScreenGoalDecision out{};
    out.nextScreenGoalDim = std::max(curGoal, cachedScreenGoalDim);
    if (curGoal <= cachedScreenGoalDim)
    {
        return out;
    }
    if (subKeys && subTargetExts)
    {
        for (std::size_t i = 0u; i < subCount; ++i)
        {
            if (subKeys[i] != 0u && subTargetExts[i] < curGoal)
            {
                out.upgradedRoleMask |= 1u;
                break;
            }
        }
    }
    if (normalKey != 0u && normalTargetExt < curGoal) out.upgradedRoleMask |= 2u;
    if (ormKey != 0u && ormTargetExt < curGoal) out.upgradedRoleMask |= 4u;
    if (emissiveKey != 0u && emissiveTargetExt < curGoal) out.upgradedRoleMask |= 8u;
    out.needsTextureUpgrade = (out.upgradedRoleMask != 0u);
    if (out.needsTextureUpgrade)
    {
        out.nextMinVsize = static_cast<float>(curGoal) * static_cast<float>(curGoal);
    }
    return out;
}

bool isIdentityTexMatrix2x3(const std::array<float, 6>& m) noexcept
{
    constexpr float kEps = 1.0e-5f;
    return std::fabs(m[0] - 1.0f) <= kEps &&
        std::fabs(m[1]) <= kEps &&
        std::fabs(m[2]) <= kEps &&
        std::fabs(m[3]) <= kEps &&
        std::fabs(m[4] - 1.0f) <= kEps &&
        std::fabs(m[5]) <= kEps;
}

std::array<float, 6> extractRetainedGpuTexMatrix2x3(
    const float* texMat16,
    bool hasGltfBase,
    float gScaleU,
    float gScaleV,
    float gRot,
    float gOffU,
    float gOffV) noexcept
{
    constexpr std::array<float, 6> kIdent{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    if (!texMat16)
    {
        return kIdent;
    }
    const double t00 = static_cast<double>(texMat16[0]);
    const double t01 = static_cast<double>(texMat16[4]);
    const double t02 = static_cast<double>(texMat16[12]);
    const double t10 = static_cast<double>(texMat16[1]);
    const double t11 = static_cast<double>(texMat16[5]);
    const double t12 = static_cast<double>(texMat16[13]);
    if (!std::isfinite(t00) || !std::isfinite(t01) || !std::isfinite(t02) ||
        !std::isfinite(t10) || !std::isfinite(t11) || !std::isfinite(t12))
    {
        return kIdent;
    }
    std::array<double, 6> m{t00, t01, t02, t10, t11, t12};
    if (hasGltfBase)
    {
        const auto g = pbrRoleUvMatrixDouble(gScaleU, gScaleV, gRot, gOffU, gOffV);
        const double det = g[0] * g[4] - g[1] * g[3];
        if (std::isfinite(det) && std::abs(det) >= 1.0e-8)
        {
            const double inv00 = g[4] / det;
            const double inv01 = -g[1] / det;
            const double inv02 = (g[1] * g[5] - g[4] * g[2]) / det;
            const double inv10 = -g[3] / det;
            const double inv11 = g[0] / det;
            const double inv12 = (g[3] * g[2] - g[0] * g[5]) / det;
            const double tg00 = t00 * inv00 + t01 * inv10;
            const double tg01 = t00 * inv01 + t01 * inv11;
            const double tg02 = t00 * inv02 + t01 * inv12 + t02;
            const double tg10 = t10 * inv00 + t11 * inv10;
            const double tg11 = t10 * inv01 + t11 * inv11;
            const double tg12 = t10 * inv02 + t11 * inv12 + t12;
            m = {
                g[0] * tg00 + g[1] * tg10,
                g[0] * tg01 + g[1] * tg11,
                g[0] * tg02 + g[1] * tg12 + g[2],
                g[3] * tg00 + g[4] * tg10,
                g[3] * tg01 + g[4] * tg11,
                g[3] * tg02 + g[4] * tg12 + g[5]};
        }
    }
    std::array<float, 6> out{};
    for (std::size_t i = 0u; i < 6u; ++i)
    {
        if (!std::isfinite(m[i]) || std::abs(m[i]) > 65536.0)
        {
            return kIdent;
        }
        out[i] = static_cast<float>(m[i]);
    }
    return out;
}

bool refreshRetainedDrawTexMatrix(
    const float* texMat16,
    bool hasGltfBase,
    const float gltfBaseUvParams[5],
    std::array<float, 6>& ioTexMatrix2x3,
    bool& ioHasTexMatrix2x3,
    std::uint32_t& ioMaterialFlags,
    std::uint32_t flagAuthoredTexAnim,
    std::uint32_t flagHasTexMatrix2x3) noexcept
{
    ioMaterialFlags &= ~(flagAuthoredTexAnim | flagHasTexMatrix2x3);
    if (!texMat16)
    {
        ioTexMatrix2x3 = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        ioHasTexMatrix2x3 = false;
        return false;
    }
    ioMaterialFlags |= flagAuthoredTexAnim;
    const float sU = gltfBaseUvParams ? gltfBaseUvParams[0] : 1.0f;
    const float sV = gltfBaseUvParams ? gltfBaseUvParams[1] : 1.0f;
    const float rot = gltfBaseUvParams ? gltfBaseUvParams[2] : 0.0f;
    const float oU = gltfBaseUvParams ? gltfBaseUvParams[3] : 0.0f;
    const float oV = gltfBaseUvParams ? gltfBaseUvParams[4] : 0.0f;
    ioTexMatrix2x3 = extractRetainedGpuTexMatrix2x3(texMat16, hasGltfBase, sU, sV, rot, oU, oV);
    const bool nonIdentity = !isIdentityTexMatrix2x3(ioTexMatrix2x3);
    ioHasTexMatrix2x3 = nonIdentity;
    if (nonIdentity)
    {
        ioMaterialFlags |= flagHasTexMatrix2x3;
    }
    return nonIdentity;
}

bool refreshRetainedDrawTexMatrixIfChanged(
    const float* texMat16,
    bool hasGltfBase,
    const float gltfBaseUvParams[5],
    RetainedDrawTexMatCacheState& ioCache,
    std::array<float, 6>& ioTexMatrix2x3,
    bool& ioHasTexMatrix2x3,
    std::uint32_t& ioMaterialFlags,
    std::uint32_t flagAuthoredTexAnim,
    std::uint32_t flagHasTexMatrix2x3) noexcept
{
    if (!texMat16)
    {
        const bool alreadyCleared =
            !ioHasTexMatrix2x3 &&
            ((ioMaterialFlags & (flagAuthoredTexAnim | flagHasTexMatrix2x3)) == 0u) &&
            isIdentityTexMatrix2x3(ioTexMatrix2x3);
        if (alreadyCleared)
        {
            ioCache.lastRawTexMat6 = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
            ioCache.lastHadTexMat = false;
            ioCache.initialized = true;
            return false;
        }
        (void)refreshRetainedDrawTexMatrix(
            nullptr,
            hasGltfBase,
            gltfBaseUvParams,
            ioTexMatrix2x3,
            ioHasTexMatrix2x3,
            ioMaterialFlags,
            flagAuthoredTexAnim,
            flagHasTexMatrix2x3);
        ioCache.lastRawTexMat6 = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        ioCache.lastHadTexMat = false;
        ioCache.initialized = true;
        return true;
    }

    const std::array<float, 6> raw6{
        texMat16[0], texMat16[4], texMat16[12],
        texMat16[1], texMat16[5], texMat16[13]};
    bool allFinite = true;
    for (float v : raw6)
    {
        if (!std::isfinite(v))
        {
            allFinite = false;
            break;
        }
    }
    if (allFinite && ioCache.initialized && ioCache.lastHadTexMat)
    {
        bool sameRaw = true;
        for (std::size_t i = 0u; i < 6u; ++i)
        {
            if (raw6[i] != ioCache.lastRawTexMat6[i])
            {
                sameRaw = false;
                break;
            }
        }
        if (sameRaw)
        {
            return false;
        }
    }
    if (allFinite && !ioCache.initialized && !hasGltfBase &&
        isIdentityTexMatrix2x3(raw6) &&
        !ioHasTexMatrix2x3 &&
        isIdentityTexMatrix2x3(ioTexMatrix2x3) &&
        ((ioMaterialFlags & flagAuthoredTexAnim) != 0u) &&
        ((ioMaterialFlags & flagHasTexMatrix2x3) == 0u))
    {
        ioCache.lastRawTexMat6 = raw6;
        ioCache.lastHadTexMat = true;
        ioCache.initialized = true;
        return false;
    }

    (void)refreshRetainedDrawTexMatrix(
        texMat16,
        hasGltfBase,
        gltfBaseUvParams,
        ioTexMatrix2x3,
        ioHasTexMatrix2x3,
        ioMaterialFlags,
        flagAuthoredTexAnim,
        flagHasTexMatrix2x3);
    ioCache.lastRawTexMat6 = allFinite
        ? raw6
        : std::array<float, 6>{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    ioCache.lastHadTexMat = true;
    ioCache.initialized = true;
    return true;
}

bool canUseRetainedGroupEpochFastPath(
    const RetainedGroupEpochSnapshot& cached,
    const RetainedGroupEpochLiveState& live,
    std::uint32_t maxFastFrames) noexcept
{
    if (!cached.valid ||
        live.hasHiddenIntervals ||
        live.hasGlowIntervals ||
        live.hasGroupTextureSlotChanged ||
        live.frameNum < cached.lastFullValidationFrame ||
        (maxFastFrames > 0u && (live.frameNum - cached.lastFullValidationFrame) >= maxFastFrames) ||
        cached.arenaGeneration != live.arenaGeneration ||
        cached.worldMediaKey != live.worldMediaKey ||
        cached.failedGltfCount != live.failedGltfCount ||
        cached.expectedDrawMapBuckets != live.liveDrawMapBuckets ||
        cached.expectedOctreeElements != live.liveOctreeElements)
    {
        return false;
    }
    // Round 147: Only groups carrying a glTF/legacy material depend on in-place scalar
    // gltfMatMutationEpoch bumps elsewhere in the region (live fast-path validation still checks
    // di->mGLTFMaterial != rd.expectedGltfMat and di->mMaterial != rd.expectedLegacyMat on every
    // draw every frame so newly-assigned materials invalidate on Frame 1).
    if (live.hasAnyGltfOrLegacyMat &&
        cached.gltfMatMutationEpoch != live.gltfMatMutationEpoch)
    {
        return false;
    }
    // Pure static PARTITION_VOLUME groups (hasAttachmentOwnedFaces == false) do not depend on
    // global avatar attachment churn (ownerTableGeneration).
    if (cached.hasAttachmentOwnedFaces &&
        cached.ownerTableGeneration != live.ownerTableGeneration)
    {
        return false;
    }
    // Per-group texture residency & upgrade decoupling:
    // Revalidate immediately if any slot on THIS group drifted/evicted (`hasGroupTextureSlotChanged`),
    // or if THIS group has a pending/fallback texture or unfinished goal upgrade when textures commit.
    // Fully-resident static groups ignore unrelated distant worldTexCommitEpoch & worldTexEvictionEpoch advances.
    if ((cached.hasPendingTextureSlot || cached.hasPendingGoalUpgrade) &&
        cached.worldTexCommitEpoch != live.worldTexCommitEpoch)
    {
        return false;
    }
    // Camera approach guard: if camera moved meaningfully closer (>~15% closer => distSq < 0.72x)
    // and this group has not reached maxWorldTexDim, drop to full validation so sRetainedGoalUpgrades
    // promotes blurry mips promptly.
    if (cached.lastValidatedGroupDistSq > 0.0f &&
        live.liveGroupDistSq >= 0.0f &&
        (live.maxWorldTexDim == 0u || cached.maxTemplateScreenGoalDim < live.maxWorldTexDim) &&
        live.liveGroupDistSq < (cached.lastValidatedGroupDistSq * 0.72f))
    {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Per-avatar rigged vert budget cache & settled-impostor cadence policy
// ---------------------------------------------------------------------------
bool AvatarRiggedVertBudgetCache::lookup(
    std::uint64_t uuidLo,
    std::uint64_t uuidHi,
    std::uint64_t attachmentSig,
    std::uint32_t frameNum,
    std::uint32_t& outRiggedVerts) noexcept
{
    if ((uuidLo | uuidHi) == 0u || attachmentSig == 0u)
    {
        ++mMisses;
        return false;
    }
    auto it = mEntries.find(AvatarUuidKey{uuidLo, uuidHi});
    if (it == mEntries.end())
    {
        ++mMisses;
        return false;
    }
    Entry& e = it->second;
    if (e.attachmentSig == attachmentSig &&
        frameNum >= e.cachedFrame &&
        (frameNum - e.cachedFrame) < kMaxEntryAgeFrames)
    {
        e.lastSeenFrame = frameNum;
        outRiggedVerts = e.riggedVerts;
        ++mHits;
        return true;
    }
    ++mMisses;
    return false;
}

void AvatarRiggedVertBudgetCache::store(
    std::uint64_t uuidLo,
    std::uint64_t uuidHi,
    std::uint64_t attachmentSig,
    std::uint32_t frameNum,
    std::uint32_t riggedVerts) noexcept
{
    if ((uuidLo | uuidHi) == 0u || attachmentSig == 0u)
    {
        return;
    }
    try
    {
        Entry& e = mEntries[AvatarUuidKey{uuidLo, uuidHi}];
        e.attachmentSig = attachmentSig;
        e.riggedVerts = riggedVerts;
        e.cachedFrame = frameNum;
        e.lastSeenFrame = frameNum;
    }
    catch (...)
    {
    }
}

void AvatarRiggedVertBudgetCache::invalidateAvatar(std::uint64_t uuidLo, std::uint64_t uuidHi) noexcept
{
    mEntries.erase(AvatarUuidKey{uuidLo, uuidHi});
}

void AvatarRiggedVertBudgetCache::pruneStale(std::uint32_t frameNum, std::uint32_t maxUnusedFrames) noexcept
{
    for (auto it = mEntries.begin(); it != mEntries.end();)
    {
        if (frameNum < it->second.lastSeenFrame ||
            (frameNum - it->second.lastSeenFrame) >= maxUnusedFrames)
        {
            it = mEntries.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void AvatarRiggedVertBudgetCache::clear() noexcept
{
    mEntries.clear();
}

AvatarRiggedVertBudgetCache& threadAvatarRiggedVertBudgetCache() noexcept
{
    static thread_local AvatarRiggedVertBudgetCache sCache;
    return sCache;
}

bool shouldRunAvatarAppearanceRefresh(const AvatarPolicyCadenceInput& in) noexcept
{
    if (!in.hasCachedAppearanceHash || in.wasJellyDoll || in.attachmentOrBakedSigChanged)
    {
        return true;
    }
    if (in.lastObservedIncompleteMesh)
    {
        if (in.incompleteMeshRebakeStreak == 0u)
        {
            if (in.lastRefreshFrame == 0u || in.frameNum < in.lastRefreshFrame)
            {
                return true;
            }
            if (in.isNearOrActive3D)
            {
                return (in.frameNum - in.lastRefreshFrame) >= 16u;
            }
            return (in.frameNum - in.lastRefreshFrame) >= 2u;
        }
        if (in.incompleteMeshRebakeStreak == 1u)
        {
            return ((in.frameNum + in.avatarSlotIndex) & 7u) == 0u;
        }
        return ((in.frameNum + in.avatarSlotIndex) & 15u) == 0u;
    }
    if (in.hasCompleteSettledImpostor && !in.isNearOrActive3D)
    {
        return ((in.frameNum + in.avatarSlotIndex * 3u) & 63u) == 0u;
    }
    return ((in.frameNum + in.avatarSlotIndex * 3u) & 15u) == 0u;
}

bool shouldSampleAvatarPoseHash(const AvatarPolicyCadenceInput& in) noexcept
{
    if (!in.hasCachedPoseHash ||
        !in.hasValidGpuImpostor ||
        !in.hasCompleteSettledImpostor ||
        in.isNearOrActive3D ||
        in.movedOrTurned ||
        in.attachmentOrBakedSigChanged)
    {
        return true;
    }
    if (in.framesSinceLastBake + 8u < in.posePeriodFrames)
    {
        return false;
    }
    return ((in.frameNum + in.avatarSlotIndex) & 7u) == 0u;
}

bool shouldRunAvatarReadyTexScanNow(
    const AvatarPolicyCadenceInput& in,
    bool basePolicyScanDue,
    std::uint32_t backoffScansIssuedThisFrame,
    std::uint32_t maxBackoffScansPerFrame) noexcept
{
    if (!basePolicyScanDue)
    {
        return false;
    }
    if (in.isNearOrActive3D ||
        in.incompleteTexRebakeStreak < 2u ||
        in.attachmentOrBakedSigChanged)
    {
        return true;
    }
    if (backoffScansIssuedThisFrame >= maxBackoffScansPerFrame)
    {
        return false;
    }
    return ((in.frameNum + in.avatarSlotIndex) & 7u) == 0u;
}

// ---------------------------------------------------------------------------
// Safe LLPipeline::stateSort / rebuildPriorityGroups distant-static throttle
// ---------------------------------------------------------------------------
bool isDistantStaticGroupThrottleableForLod(
    const StateSortGroupThrottleInput& in,
    float minDistantMeters) noexcept
{
    if (!in.isVolumePartition ||
        in.isBridge ||
        in.isHud ||
        in.isSelfAvatar ||
        !in.hasDrawMap ||
        in.hasNewDrawInfo ||
        in.hasGeomOrMeshDirty ||
        in.hasUrgentDrawable)
    {
        return false;
    }
    if (!std::isfinite(in.groupDistance) || in.groupDistance <= minDistantMeters)
    {
        return false;
    }
    if (!std::isfinite(in.lastUpdateDistance) || in.lastUpdateDistance <= 0.0f)
    {
        return false;
    }
    const float distDelta = std::fabs(in.groupDistance - in.lastUpdateDistance);
    if (distDelta >= (in.groupDistance * 0.25f))
    {
        return false;
    }
    return true;
}

bool shouldRunDistantStaticGroupLodThisFrame(
    const StateSortGroupThrottleInput& in,
    bool budgetRemaining,
    std::uint32_t cadenceShift,
    float minDistantMeters) noexcept
{
    if (!isDistantStaticGroupThrottleableForLod(in, minDistantMeters))
    {
        return true;
    }
    if (!budgetRemaining)
    {
        return false;
    }
    const std::uint32_t shift = (cadenceShift > 6u) ? 6u : cadenceShift;
    const std::uint32_t mask = (1u << shift) - 1u;
    const std::uint32_t mix = static_cast<std::uint32_t>(in.groupHash ^ (in.groupHash >> 32u));
    return (((mix ^ in.frameNum) & mask) == 0u);
}

bool isPriorityRebuildGroupUrgent(
    const StateSortGroupThrottleInput& in,
    float nearDistMeters) noexcept
{
    if (in.isHud ||
        in.isSelfAvatar ||
        !in.isVolumePartition ||
        in.isBridge ||
        !in.hasDrawMap ||
        in.hasNewDrawInfo ||
        in.hasUrgentDrawable)
    {
        return true;
    }
    if (!std::isfinite(in.groupDistance) || in.groupDistance <= nearDistMeters)
    {
        return true;
    }
    return false;
}

bool canSkipStateSortElementWalkForLod(
    const StateSortGroupThrottleInput& quickIn,
    bool budgetRemaining,
    std::uint32_t cadenceShift,
    float minDistantMeters) noexcept
{
    // If O(1) fields already disqualify the group from LOD throttling, we will run LOD
    // immediately without scanning any octree elements.
    if (!isDistantStaticGroupThrottleableForLod(quickIn, minDistantMeters))
    {
        return true;
    }
    // If budget remains AND this group hits its cadence slot this frame, LOD will run
    // either way (whether urgent or distant static), so skip element scanning too.
    if (budgetRemaining)
    {
        const std::uint32_t shift = (cadenceShift > 6u) ? 6u : cadenceShift;
        const std::uint32_t mask = (1u << shift) - 1u;
        const std::uint32_t mix = static_cast<std::uint32_t>(quickIn.groupHash ^ (quickIn.groupHash >> 32u));
        if (((mix ^ quickIn.frameNum) & mask) == 0u)
        {
            return true;
        }
    }
    return false;
}

bool shouldScanStateSortLodGroupWindow(
    std::size_t groupIndex,
    std::size_t totalGroups,
    std::uint32_t frameNum,
    std::size_t scanWindowSize) noexcept
{
    if (scanWindowSize == 0u || totalGroups == 0u || groupIndex >= totalGroups)
    {
        return false;
    }
    if (totalGroups <= scanWindowSize)
    {
        return true;
    }
    const std::size_t start =
        (static_cast<std::size_t>(frameNum) * scanWindowSize) % totalGroups;
    const std::size_t distFromStart =
        (groupIndex >= start) ? (groupIndex - start) : (groupIndex + (totalGroups - start));
    return distFromStart < scanWindowSize;
}

// ---------------------------------------------------------------------------
// Steg 2A Retained Dirty-Tracked Step-2bOct Cache & Owner/Post-Cand Policies
// ---------------------------------------------------------------------------
bool isRetainedStep2bOctEnabled() noexcept
{
    const int ov = sRetainedStep2bOctTestOverride.load(std::memory_order_acquire);
    if (ov >= 0)
    {
        return ov != 0;
    }
    static const bool sEnvEnabled = []() noexcept -> bool {
        const char* env = std::getenv("FIREDODO_D3D12_RETAINED_STEP2BOCT");
        if (!env || env[0] == '\0')
        {
            return true;
        }
        return !(env[0] == '0' && env[1] == '\0');
    }();
    return sEnvEnabled;
}

void setRetainedStep2bOctEnabledOverrideForTest(int overrideMode) noexcept
{
    sRetainedStep2bOctTestOverride.store(overrideMode, std::memory_order_release);
}

bool isRetainedStep2bOctCameraPoseCompatible(
    const RetainedStep2bOctCameraPose& cached,
    const RetainedStep2bOctCameraPose& live,
    float maxCamOriginDeltaMeters,
    float maxPlaneDelta) noexcept
{
    if (cached.sunShadowActive != live.sunShadowActive ||
        cached.dxrOmniRoomActive != live.dxrOmniRoomActive ||
        cached.planarMirrorActive != live.planarMirrorActive)
    {
        return false;
    }
    if (!std::isfinite(live.camZoomFactorSq) ||
        !std::isfinite(live.zFar) ||
        std::fabs(cached.camZoomFactorSq - live.camZoomFactorSq) > 1.0e-4f ||
        std::fabs(cached.zFar - live.zFar) > 0.05f)
    {
        return false;
    }
    const float dx = live.camOrigin[0] - cached.camOrigin[0];
    const float dy = live.camOrigin[1] - cached.camOrigin[1];
    const float dz = live.camOrigin[2] - cached.camOrigin[2];
    const float moveSq = dx * dx + dy * dy + dz * dz;
    const float maxMoveSq = maxCamOriginDeltaMeters * maxCamOriginDeltaMeters;
    if (!std::isfinite(moveSq) || moveSq > maxMoveSq)
    {
        return false;
    }
    if (live.sunShadowActive)
    {
        for (std::size_t i = 0u; i < 3u; ++i)
        {
            if (!std::isfinite(live.sunToLight[i]) ||
                std::fabs(live.sunToLight[i] - cached.sunToLight[i]) > 1.0e-3f)
            {
                return false;
            }
        }
    }
    for (std::size_t i = 0u; i < 20u; ++i)
    {
        if (!std::isfinite(live.frustumPlanes[i]) ||
            std::fabs(live.frustumPlanes[i] - cached.frustumPlanes[i]) > maxPlaneDelta)
        {
            return false;
        }
    }
    return true;
}

bool canUseRetainedStep2bOctBatchFastPath(
    const RetainedStep2bOctBatchEpochSnapshot& cached,
    const RetainedStep2bOctBatchLiveState& live,
    std::uint32_t maxBatchAgeFrames) noexcept
{
    if (!cached.valid ||
        (!live.tailIntact && live.hasBatchRelevantObjListChurn) ||
        live.regionChangedOrUnloaded ||
        live.needFullStep2bRescan ||
        live.hasDirtyVisibleVolumes ||
        live.hasBatchTextureSlotChanged)
    {
        return false;
    }
    if (cached.arenaGeneration != live.arenaGeneration ||
        cached.gltfMatMutationEpoch != live.gltfMatMutationEpoch ||
        cached.worldGeneration != live.worldGeneration ||
        ((cached.volumeOctreeEpoch != live.volumeOctreeEpoch ||
          cached.retainedInvalidationsTotal != live.retainedInvalidationsTotal) &&
         live.hasBatchRelevantOctreeMutation) ||
        cached.lateVboInvEpoch != live.lateVboInvEpoch ||
        (cached.staticArenaRetiredSig != live.staticArenaRetiredSig && live.hasBatchStaticSliceRetired) ||
        ((cached.retainedStampedGroupCount != live.retainedStampedGroupCount ||
          cached.retainedStampedGroupsHash != live.retainedStampedGroupsHash) &&
         live.hasDroppedStampedGroup) ||
        ((cached.totalObjects != live.totalObjects ||
          cached.deadObjectCount != live.deadObjectCount) &&
         live.hasBatchRelevantObjListChurn) ||
        cached.regionCount != live.regionCount ||
        cached.cachedCandidateCount != live.cachedCandidateCount ||
        live.fastReplayCacheSize < cached.fastReplayCacheSize ||
        live.staticSliceCacheSize < cached.staticSliceCacheSize)
    {
        return false;
    }
    if (live.frameNum < cached.capturedFrame)
    {
        return false;
    }
    if (maxBatchAgeFrames > 0u && (live.frameNum - cached.capturedFrame) >= maxBatchAgeFrames)
    {
        return false;
    }
    constexpr float kStep2bOctBatchMicroOriginMeters = 0.08f;
    constexpr float kStep2bOctBatchMicroPlaneDelta = 0.003f;
    return isRetainedStep2bOctCameraPoseCompatible(
        cached.cameraPose,
        live.cameraPose,
        kStep2bOctBatchMicroOriginMeters,
        kStep2bOctBatchMicroPlaneDelta);
}

bool shouldCaptureRetainedStep2bOctBatch(
    const RetainedStep2bOctCaptureBackoffState& state,
    const RetainedStep2bOctBatchLiveState& live) noexcept
{
    if ((!live.tailIntact && live.hasBatchRelevantObjListChurn) ||
        live.regionChangedOrUnloaded ||
        live.needFullStep2bRescan ||
        live.hasDirtyVisibleVolumes ||
        live.hasBatchTextureSlotChanged)
    {
        return false;
    }
    constexpr float kStep2bOctBatchMicroOriginMeters = 0.08f;
    constexpr float kStep2bOctBatchMicroPlaneDelta = 0.003f;
    if (state.hasPrevCameraPose &&
        !isRetainedStep2bOctCameraPoseCompatible(
            state.prevCameraPose,
            live.cameraPose,
            kStep2bOctBatchMicroOriginMeters,
            kStep2bOctBatchMicroPlaneDelta))
    {
        return false;
    }
    if (state.nextEligibleCaptureFrame != 0u && live.frameNum < state.nextEligibleCaptureFrame)
    {
        return false;
    }
    return true;
}

void noteRetainedStep2bOctBatchOutcome(
    RetainedStep2bOctCaptureBackoffState& state,
    const RetainedStep2bOctCameraPose& liveCameraPose,
    std::uint32_t frameNum,
    bool batchHit,
    bool capturedThisFrame) noexcept
{
    if (batchHit)
    {
        state.consecutiveImmediateMisses = 0u;
        state.nextEligibleCaptureFrame = 0u;
        state.awaitingPostCaptureCheck = false;
    }
    else
    {
        if (state.awaitingPostCaptureCheck)
        {
            constexpr float kStep2bOctBatchMicroOriginMeters = 0.08f;
            constexpr float kStep2bOctBatchMicroPlaneDelta = 0.003f;
            const bool cameraMoved = state.hasPrevCameraPose &&
                !isRetainedStep2bOctCameraPoseCompatible(
                    state.prevCameraPose,
                    liveCameraPose,
                    kStep2bOctBatchMicroOriginMeters,
                    kStep2bOctBatchMicroPlaneDelta);
            if (!cameraMoved)
            {
                if (state.consecutiveImmediateMisses < 6u)
                {
                    ++state.consecutiveImmediateMisses;
                }
                const std::uint32_t shift = (state.consecutiveImmediateMisses > 0u)
                    ? std::min<std::uint32_t>(state.consecutiveImmediateMisses - 1u, 4u)
                    : 0u;
                const std::uint32_t backoffFrames = std::min<std::uint32_t>(64u, 4u << shift);
                state.nextEligibleCaptureFrame = frameNum + backoffFrames;
            }
            state.awaitingPostCaptureCheck = false;
        }
        if (capturedThisFrame)
        {
            state.lastCaptureFrame = frameNum;
            state.awaitingPostCaptureCheck = true;
        }
    }
    state.prevCameraPose = liveCameraPose;
    state.hasPrevCameraPose = true;
}

RetainedStep2bOctEntryDecision evaluateRetainedStep2bOctEntry(
    const RetainedStep2bOctEntrySnapshot& cached,
    const RetainedStep2bOctEntryLiveState& live) noexcept
{
    RetainedStep2bOctEntryDecision out{};
    if (!cached.objPtr ||
        !cached.drawablePtr ||
        !cached.sgPtr ||
        live.liveObjPtr != cached.objPtr ||
        live.objDeadOrAttachmentOrHud ||
        live.liveDrawablePtr != cached.drawablePtr ||
        live.drawableDeadOrDynamic ||
        live.liveSgPtr != cached.sgPtr ||
        live.sgDeadOrDirty ||
        !live.candidateMetaValid ||
        live.arenaGeneration != cached.arenaGeneration ||
        live.drawableState != cached.drawableState ||
        live.numFaces != cached.numFaces ||
        live.faceBindingStamp != cached.faceBindingStamp ||
        live.liveModelMatPtr != cached.modelMatPtr)
    {
        return out;
    }
    if (live.liveModelMatPtr != nullptr)
    {
        if (!live.liveModelMat12 ||
            std::memcmp(live.liveModelMat12, cached.modelMat12.data(), 12u * sizeof(float)) != 0)
        {
            return out;
        }
    }
    if (std::fabs(live.posAgent[0] - cached.posAgent[0]) > 1.0e-4f ||
        std::fabs(live.posAgent[1] - cached.posAgent[1]) > 1.0e-4f ||
        std::fabs(live.posAgent[2] - cached.posAgent[2]) > 1.0e-4f)
    {
        return out;
    }

    out.valid = true;
    out.needTexSlotVerify =
        (live.worldTexCommitEpoch != cached.worldTexCommitEpoch) ||
        (live.worldTexEvictionEpoch != cached.worldTexEvictionEpoch);
    // Always audit glTF material content on every frame for draws that actually carry a glTF
    // material (0-frame lag on in-place LLFetchedGLTFMaterial completion/scalar edits) while
    // keeping O(1) skip for non-glTF draws when gltfMatMutationEpoch is unchanged.
    out.needGltfAudit =
        cached.hasAnyGltfMat ||
        (live.gltfMatMutationEpoch != cached.gltfMatMutationEpoch);
    out.needVboAudit =
        live.hasLateVboInvalidations ||
        (((live.frameNum + cached.localId) & 63u) == 0u);
    return out;
}

OwnerAvatarAuditDecision evaluateOwnerAvatarFastPathAudit(
    const OwnerAvatarAuditInput& in) noexcept
{
    OwnerAvatarAuditDecision out{};
    if (in.alreadyDirty)
    {
        return out;
    }
    if (in.hasFaceBindingProbe ||
        in.hasFaceBindingMutation ||
        in.isSelf ||
        in.isBakingImpostor ||
        in.preBakeUnsuppress ||
        in.resume3D ||
        in.isJellyDoll)
    {
        out.walkAttachmentPointMap = true;
        out.verifyBranchNodes = true;
        return out;
    }
    if (!in.hasCachedActiveAttPts)
    {
        out.walkAttachmentPointMap = true;
        out.verifyBranchNodes = !in.suppress3DInMainView;
        return out;
    }
    if (!in.suppress3DInMainView)
    {
        // Settled 3D non-baking remote avatar: attachment hierarchy edits are caught immediately
        // by AttachmentOwnerInvalidationTracker; stagger full RB-tree / checkNode audits 1/16 frames.
        const bool auditSlot = (((in.frameNum + in.avatarIndex) & 15u) == 0u);
        out.walkAttachmentPointMap = auditSlot;
        out.verifyBranchNodes = auditSlot;
        return out;
    }
    // Suppressed impostor avatar: stagger full RB-tree + branch lastSeenFrame audit 1/32 frames
    // (< 64-frame branch retirement window) so 31/32 frames do 0 RB-tree / 0 checkNode chases.
    const bool auditSlot = (((in.frameNum + in.avatarIndex) & 31u) == 0u);
    out.walkAttachmentPointMap = auditSlot;
    out.verifyBranchNodes = auditSlot;
    return out;
}

bool shouldRunPostCandLightweightTexPoll(const PostCandTexPollInput& in) noexcept
{
    // Always honor immediate screen-goal escalation or newly promoted/changed texture slots!
    if (in.goalEscalated || in.promotedFromFallbackOrChangedSlot)
    {
        return true;
    }
    const bool stillWarmup = in.warmupPending || !in.allSlotsAtTarget;
    if (!stillWarmup)
    {
        return false;
    }
    if (in.hasFallbackOrMissingSlot)
    {
        // Promote fallback/missing slots immediately on the next frame whenever worldTexCommitEpoch
        // advanced, rather than deferring by baseWarmupPollInterval or resident poll budget.
        if (in.worldTexCommitEpochAdvanced)
        {
            return true;
        }
        return (in.frameNum < in.lastTexPollFrame) ||
            ((in.frameNum - in.lastTexPollFrame) >= in.baseWarmupPollInterval);
    }
    // If a warmup-pending draw just reached allSlotsAtTarget after a world-texture commit epoch
    // advance, finalize warmup immediately (0-frame lag) so FastDrawInfoSliceDesc clears
    // warmupPending and retained spatial-group capture is not delayed for 24 frames.
    if (in.warmupPending && in.allSlotsAtTarget && in.worldTexCommitEpochAdvanced)
    {
        return true;
    }
    // Already resident at a real world texture slot (not fallback 0/2): back off mip-upgrade
    // re-polling under VRAM pressure and cap per-frame resident polls to prevent main-thread storms.
    if (in.residentPollsIssuedThisFrame >= in.maxResidentPollsPerFrame)
    {
        return false;
    }
    const std::uint32_t residentPollInterval = std::max<std::uint32_t>(in.baseWarmupPollInterval * 3u, 24u);
    return (in.frameNum < in.lastTexPollFrame) ||
        ((in.frameNum - in.lastTexPollFrame) >= residentPollInterval);
}

// ---------------------------------------------------------------------------
// Lightweight Step-2a sub-phase batch logger
// ---------------------------------------------------------------------------
bool Step2aSubPhaseBatchLogger::pushAndFormatIfFull(
    const Step2aSubPhaseSample& sample,
    std::string& outFormattedLine)
{
    mSamples[mCount++] = sample;
    if (mCount < kBatchSize)
    {
        return false;
    }
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::fixed << std::setprecision(3);
    oss << "D3D12Step2aSubPhases v=1 fields=viewerFrame,step2aCandidateMs,probeMirrorMs,waterGlowMs,"
           "avatarRosterMs,ownerHierarchyMs,retainedValidateEmitMs,staticPassScanMs,"
           "mirrorCacheHits,mirrorCacheMisses,worldMutSkipped,retainedGoalKept,"
           "retainedTexMatRefreshes,retainedFastEpochHits rows=";
    for (std::size_t i = 0u; i < kBatchSize; ++i)
    {
        const auto& s = mSamples[i];
        oss << ' ' << s.viewerFrame << ',' << s.step2aCandidateMs << ',' << s.probeMirrorMs
            << ',' << s.waterGlowMs << ',' << s.avatarRosterMs << ',' << s.ownerHierarchyMs
            << ',' << s.retainedValidateEmitMs << ',' << s.staticPassScanMs
            << ',' << s.mirrorCacheHits << ',' << s.mirrorCacheMisses
            << ',' << s.worldMutSkipped << ',' << s.retainedGoalKept
            << ',' << s.retainedTexMatRefreshes << ',' << s.retainedFastEpochHits;
    }
    outFormattedLine = oss.str();
    mCount = 0u;
    return true;
}

Step2aSubPhaseBatchLogger& threadStep2aSubPhaseLogger() noexcept
{
    static thread_local Step2aSubPhaseBatchLogger sLogger;
    return sLogger;
}

void resetAllCachesForTest() noexcept
{
    sVolumeOctreeEpoch.store(1u, std::memory_order_release);
    sBridgePartitionRevision.store(1u, std::memory_order_release);
    sLateVboInvalidationEpoch.store(1u, std::memory_order_release);
    sGltfMaterialMutationEpoch.store(1u, std::memory_order_release);
    sOwnerFaceBindingEpoch.store(1u, std::memory_order_release);
    sRetainedStep2bOctTestOverride.store(-1, std::memory_order_release);
    threadMirrorProbeCache().clear();
    threadMirrorProbeCache().resetStats();
    threadAttachmentInvalidationTracker().clearAll();
    threadAvatarRiggedVertBudgetCache().clear();
    threadAvatarRiggedVertBudgetCache().resetStats();
    threadStep2aSubPhaseLogger().reset();
}
} // namespace firedodo_step2a_cache
