// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// Standalone Step-2a cache & sub-phase telemetry module.
// Filename intentionally ends with `_internal.h` (excluded from FIREDODO_VIEWER_HEADER_ABI_ID
// in scripts/firedodo_source_id.py). Include ONLY from `.cpp` translation units, NEVER from
// public/global viewer headers. Keeps zero dependencies on SL/D3D12 headers so standalone CPU
// unit tests can compile `firedodo_d3d12_step2a_cache.cpp` directly.

namespace firedodo_step2a_cache
{
// ---------------------------------------------------------------------------
// 1. Spatial octree & bridge partition mutation epochs
// ---------------------------------------------------------------------------
void noteVolumeOctreeMutation() noexcept;
std::uint64_t volumeOctreeEpoch() noexcept;

void noteBridgePartitionMutation() noexcept;
std::uint64_t bridgePartitionRevision() noexcept;

void noteLateVboInvalidation() noexcept;
std::uint64_t lateVboInvalidationEpoch() noexcept;

void noteGltfMaterialMutation() noexcept;
std::uint64_t gltfMaterialMutationEpoch() noexcept;

void noteOwnerFaceBindingMutation(
    const void* obj,
    std::uint32_t ownerAvatarLocalId = 0u) noexcept;
std::uint64_t ownerFaceBindingEpoch() noexcept;

// ---------------------------------------------------------------------------
// 2. Mirror-probe smooth surface distance cache
// ---------------------------------------------------------------------------
struct MirrorPlaneCacheKey
{
    std::uint64_t regionHandle = 0u;
    std::uint32_t probeLocalId = 0u;
    std::int32_t normAxisIdx = 0;
    std::int32_t centerMm[3]{0, 0, 0};
    std::int32_t normQ[3]{0, 0, 0};
    std::int32_t rotQ[4]{0, 0, 0, 10000};
    std::int32_t scaleMm[3]{0, 0, 0};

    bool operator==(const MirrorPlaneCacheKey& o) const noexcept;
};

MirrorPlaneCacheKey makeMirrorPlaneCacheKey(
    std::uint64_t regionHandle,
    std::uint32_t probeLocalId,
    const float planeCenter[3],
    const float planeNorm[3],
    const float boxRotXYZW[4],
    const float boxScales[3],
    int normAxisIdx) noexcept;

struct MirrorProbeCacheStats
{
    std::uint64_t hits = 0u;
    std::uint64_t misses = 0u;
    std::uint64_t stores = 0u;
    std::uint64_t staleEvictions = 0u;
};

class MirrorProbeDistanceCache
{
public:
    static constexpr std::size_t kCapacity = 128u;
    static constexpr std::uint32_t kMaxStaleFrames = 60u;
    static constexpr std::int32_t kSmallWorldLinearLimit = 4096;

    MirrorProbeDistanceCache() noexcept = default;

    bool lookup(
        const MirrorPlaneCacheKey& key,
        std::uint64_t curVolumeOctreeEpoch,
        std::uint32_t frameNum,
        std::int32_t numObjects,
        std::uint32_t deadObjectCount,
        float& outMinDist) noexcept;

    void store(
        const MirrorPlaneCacheKey& key,
        std::uint64_t curVolumeOctreeEpoch,
        std::uint32_t frameNum,
        std::int32_t numObjects,
        std::uint32_t deadObjectCount,
        float minDist) noexcept;

    void clear() noexcept;

    MirrorProbeCacheStats stats() const noexcept { return mStats; }
    void resetStats() noexcept { mStats = {}; }

private:
    struct Entry
    {
        MirrorPlaneCacheKey key{};
        std::uint64_t keyHash = 0u;
        std::uint64_t volumeOctreeEpoch = 0u;
        std::uint32_t cachedFrame = 0u;
        std::int32_t smallWorldObjCount = 0;
        std::uint32_t smallWorldDeadCount = 0u;
        float minDist = 1e30f;
        bool occupied = false;
    };

    static std::uint64_t hashKey(const MirrorPlaneCacheKey& key) noexcept;

    std::array<Entry, kCapacity> mEntries{};
    std::size_t mNextOverwriteCursor = 0u;
    MirrorProbeCacheStats mStats{};
};

MirrorProbeDistanceCache& threadMirrorProbeCache() noexcept;

// ---------------------------------------------------------------------------
// 3. Selective per-root attachment-owner invalidation tracker
// ---------------------------------------------------------------------------
struct AttachmentInvalidationDelta
{
    bool ownerTableDirty = false;
    bool fullBranchFlushRequired = false;
    bool anyFaceBindingVerifyRequired = false;
    std::vector<const void*> dirtyBranchRoots;
    std::vector<std::uint32_t> dirtyAvatarLocalIds;
    std::vector<std::uint32_t> faceBindingVerifyAvatarLocalIds;
    std::uint64_t skippedWorldMutationsSinceLastConsume = 0u;
    std::uint64_t attachmentMutationsSinceLastConsume = 0u;
    std::uint64_t faceBindingMutationsSinceLastConsume = 0u;
};

class AttachmentOwnerInvalidationTracker
{
public:
    static constexpr std::size_t kMaxDirtyRootsBeforeFullFlush = 64u;

    void registerAvatar(const void* avatarPtr, std::uint32_t avatarLocalId) noexcept;
    void registerSinglePrimRoot(const void* rootPtr, std::uint32_t avatarLocalId) noexcept;
    void unregisterSinglePrimRoot(const void* rootPtr) noexcept;
    void registerBranch(
        const void* rootPtr,
        const void* const* nodePtrs,
        std::size_t nodeCount,
        std::uint32_t avatarLocalId) noexcept;
    void unregisterBranch(const void* rootPtr) noexcept;
    void unregisterAvatarSinglePrims(std::uint32_t avatarLocalId) noexcept;
    void clearTrackedAvatarsAndSinglePrims() noexcept;
    void clearTrackedBranches() noexcept;
    void clearAll() noexcept;

    // Returns true if this mutation affected (or could affect) an avatar/attachment hierarchy.
    bool noteChildrenMutation(
        const void* parentObj,
        const void* childObj,
        bool involvesAvatarOrAttachment,
        std::uint32_t ownerAvatarLocalId) noexcept;

    // Returns true if object death invalidated any tracked avatar, attachment root, or branch node.
    bool noteObjectMarkedDead(
        const void* obj,
        bool involvesAvatarOrAttachment,
        std::uint32_t ownerAvatarLocalId) noexcept;

    // Records an in-place face/VBO binding mutation on an attachment object so the owner
    // fast-path runs verifyCheckNode() on the affected avatar on the very same frame (0-frame lag).
    void noteFaceBindingMutation(
        const void* obj,
        std::uint32_t ownerAvatarLocalId) noexcept;

    bool isTrackedObject(const void* obj) const noexcept;
    std::uint32_t findAvatarLocalIdForRoot(const void* rootPtr) const noexcept;
    std::uint64_t attachmentRevision() const noexcept { return mAttachmentRevision; }
    std::uint64_t totalSkippedWorldMutations() const noexcept { return mTotalSkippedWorldMutations; }
    std::uint64_t totalAttachmentMutations() const noexcept { return mTotalAttachmentMutations; }

    void consumePending(AttachmentInvalidationDelta& outDelta) noexcept;

private:
    void markRootDirtyLocked(const void* rootPtr) noexcept;
    void markAvatarIdDirtyLocked(std::uint32_t avatarLocalId) noexcept;
    void markAvatarRootsDirtyLocked(std::uint32_t avatarLocalId) noexcept;
    void markAvatarFaceBindingVerifyLocked(std::uint32_t avatarLocalId) noexcept;

    std::unordered_map<const void*, const void*> mNodeToRoot;
    std::unordered_map<const void*, std::vector<const void*>> mRootToNodes;
    std::unordered_map<const void*, std::uint32_t> mRootToAvatarLocalId;
    std::unordered_map<const void*, std::uint32_t> mTrackedAvatars;

    std::vector<const void*> mPendingDirtyRoots;
    std::vector<std::uint32_t> mPendingDirtyAvatarLocalIds;
    std::vector<std::uint32_t> mPendingFaceBindingVerifyAvatarLocalIds;
    bool mPendingOwnerTableDirty = false;
    bool mPendingFullBranchFlush = false;
    bool mPendingAnyFaceBindingVerify = false;
    std::uint64_t mAttachmentRevision = 0u;
    std::uint64_t mSkippedWorldSinceConsume = 0u;
    std::uint64_t mAttachmentMutSinceConsume = 0u;
    std::uint64_t mFaceBindingMutSinceConsume = 0u;
    std::uint64_t mTotalSkippedWorldMutations = 0u;
    std::uint64_t mTotalAttachmentMutations = 0u;
};

// Knuth Algorithm R backward-shift deletion for open-addressed linear-probing owner tables.
// Preserves probe-chain continuity with zero tombstones and never erases a slot owned by
// a different decIdx when expectedDecIdx != 0.
template <
    std::size_t N,
    typename SlotT,
    typename KeyEqFn,
    typename IsEmptyFn,
    typename SlotHomeFn,
    typename ClearSlotFn>
bool eraseLinearProbeOwnerSlot(
    std::array<SlotT, N>& table,
    std::uint32_t curGen,
    std::size_t homeIdx,
    std::uint16_t expectedDecIdx,
    std::size_t maxProbe,
    KeyEqFn&& keyMatches,
    IsEmptyFn&& isEmpty,
    SlotHomeFn&& slotHomeIdx,
    ClearSlotFn&& clearSlot) noexcept
{
    static_assert((N & (N - 1u)) == 0u && N > 0u, "Linear-probe table size must be a power of 2");
    constexpr std::size_t kMask = N - 1u;
    std::size_t idx = homeIdx & kMask;
    std::size_t found = N;
    for (std::size_t pr = 0u; pr < maxProbe; ++pr)
    {
        const auto& s = table[idx];
        if (s.gen != curGen || isEmpty(s))
        {
            return false;
        }
        if (keyMatches(s))
        {
            if (expectedDecIdx != 0u && s.decIdx != expectedDecIdx)
            {
                return false;
            }
            found = idx;
            break;
        }
        idx = (idx + 1u) & kMask;
    }
    if (found == N)
    {
        return false;
    }
    std::size_t hole = found;
    std::size_t cur = (hole + 1u) & kMask;
    for (std::size_t step = 0u; step < N; ++step)
    {
        const auto& s = table[cur];
        if (s.gen != curGen || isEmpty(s))
        {
            break;
        }
        const std::size_t curHome = slotHomeIdx(s) & kMask;
        const std::size_t distHole = (hole - curHome) & kMask;
        const std::size_t distCur = (cur - curHome) & kMask;
        if (distHole < distCur)
        {
            table[hole] = s;
            hole = cur;
        }
        cur = (cur + 1u) & kMask;
    }
    clearSlot(table[hole]);
    return true;
}

AttachmentOwnerInvalidationTracker& threadAttachmentInvalidationTracker() noexcept;

// Free hooks called directly from llviewerobject.cpp (viewer thread) without touching llviewerobject.h.
void noteObjectChildrenMutation(
    const void* parentObj,
    const void* childObj,
    bool involvesAvatarOrAttachment,
    std::uint32_t ownerAvatarLocalId) noexcept;

void noteObjectMarkedDead(
    const void* obj,
    bool involvesAvatarOrAttachment,
    std::uint32_t ownerAvatarLocalId) noexcept;

std::uint64_t attachmentHierarchyRevision() noexcept;

// Immediate DXR sticky static-cache eviction notifications for deleted, hidden, or TE-changed objects.
struct DxrStaticEvictionEvent
{
    std::uint32_t localId = 0u;
    float wx = 0.0f;
    float wy = 0.0f;
    float wz = 0.0f;
    bool hasWorldPos = false;
};

void noteDxrStaticObjectEvicted(
    std::uint32_t localId,
    float wx = 0.0f,
    float wy = 0.0f,
    float wz = 0.0f,
    bool hasWorldPos = false) noexcept;

std::uint64_t dxrStaticEvictionSerial() noexcept;

// Returns true if the eviction ring overflowed since the last drain (caller should clear stale entries).
bool drainDxrStaticObjectEvictions(std::vector<DxrStaticEvictionEvent>& outEvents) noexcept;

// ---------------------------------------------------------------------------
// 4. Retained spatial-group helpers (screenGoal decoupling, texMatrix2x3, O(1) epoch)
// ---------------------------------------------------------------------------
struct RetainedScreenGoalDecision
{
    bool needsTextureUpgrade = false;
    std::uint32_t upgradedRoleMask = 0u; // bit 0=prim/sub, 1=norm, 2=orm, 3=emissive
    std::uint32_t nextScreenGoalDim = 0u;
    float nextMinVsize = 0.0f;
};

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
    std::uint32_t emissiveTargetExt) noexcept;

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
    std::uint32_t emissiveTargetExt) noexcept;

bool isIdentityTexMatrix2x3(const std::array<float, 6>& m) noexcept;

std::array<float, 6> extractRetainedGpuTexMatrix2x3(
    const float* texMat16,
    bool hasGltfBase = false,
    float gScaleU = 1.0f,
    float gScaleV = 1.0f,
    float gRot = 0.0f,
    float gOffU = 0.0f,
    float gOffV = 0.0f) noexcept;

// Refreshes a retained draw's 24-byte texMatrix2x3 payload and material flags in-place.
// Returns true if the resulting matrix is non-identity.
bool refreshRetainedDrawTexMatrix(
    const float* texMat16,
    bool hasGltfBase,
    const float gltfBaseUvParams[5],
    std::array<float, 6>& ioTexMatrix2x3,
    bool& ioHasTexMatrix2x3,
    std::uint32_t& ioMaterialFlags,
    std::uint32_t flagAuthoredTexAnim,
    std::uint32_t flagHasTexMatrix2x3) noexcept;

struct RetainedDrawTexMatCacheState
{
    std::array<float, 6> lastRawTexMat6{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    std::uint32_t hintDrawableIdx = 0xFFFFFFFFu;
    std::int32_t hintFaceIdx = -1;
    bool lastHadTexMat = false;
    bool initialized = false;
};

// Refreshes a retained draw's texMatrix2x3 payload ONLY when texMat16 transitioned
// (start/stop) or its active 6 affine components actually changed since last refresh.
// Returns true iff a refresh was actually performed (caller increments retainedTexMatRefreshes).
bool refreshRetainedDrawTexMatrixIfChanged(
    const float* texMat16,
    bool hasGltfBase,
    const float gltfBaseUvParams[5],
    RetainedDrawTexMatCacheState& ioCache,
    std::array<float, 6>& ioTexMatrix2x3,
    bool& ioHasTexMatrix2x3,
    std::uint32_t& ioMaterialFlags,
    std::uint32_t flagAuthoredTexAnim,
    std::uint32_t flagHasTexMatrix2x3) noexcept;

struct RetainedGroupEpochSnapshot
{
    std::uint64_t arenaGeneration = 0u;
    std::uint64_t worldTexCommitEpoch = 0u;
    std::uint64_t ownerTableGeneration = 0u;
    std::uint64_t gltfMatMutationEpoch = 0u;
    std::uint64_t worldMediaKey = 0u;
    std::uint32_t failedGltfCount = 0u;
    std::uint32_t expectedDrawMapBuckets = 0u;
    std::uint32_t expectedOctreeElements = 0u;
    std::uint32_t lastFullValidationFrame = 0u;
    bool valid = false;
    std::uint64_t worldTexEvictionEpoch = 0u;
    float lastValidatedGroupDistSq = 0.0f;
    std::uint32_t maxTemplateScreenGoalDim = 0u;
    bool hasAttachmentOwnedFaces = false;
    bool hasPendingTextureSlot = false;
    bool hasPendingGoalUpgrade = false;
};

struct RetainedGroupEpochLiveState
{
    std::uint64_t arenaGeneration = 0u;
    std::uint64_t worldTexCommitEpoch = 0u;
    std::uint64_t ownerTableGeneration = 0u;
    std::uint64_t gltfMatMutationEpoch = 0u;
    std::uint64_t worldMediaKey = 0u;
    std::uint32_t failedGltfCount = 0u;
    std::uint32_t liveDrawMapBuckets = 0u;
    std::uint32_t liveOctreeElements = 0u;
    std::uint32_t frameNum = 0u;
    bool hasHiddenIntervals = false; // Per-group hidden overlap (NOT global!)
    bool hasGlowIntervals = false;   // Per-group glow overlap (NOT global!)
    bool hasAnyGltfOrLegacyMat = false;
    std::uint64_t worldTexEvictionEpoch = 0u;
    float liveGroupDistSq = 0.0f;
    std::uint32_t maxWorldTexDim = 0u;
    bool hasGroupTextureSlotChanged = false;
};

bool canUseRetainedGroupEpochFastPath(
    const RetainedGroupEpochSnapshot& cached,
    const RetainedGroupEpochLiveState& live,
    std::uint32_t maxFastFrames = 24u) noexcept;

// ---------------------------------------------------------------------------
// 5. Per-avatar rigged vert budget cache & settled-impostor cadence policy
// ---------------------------------------------------------------------------
struct AvatarUuidKey
{
    std::uint64_t lo = 0u;
    std::uint64_t hi = 0u;
    bool operator==(const AvatarUuidKey& o) const noexcept { return lo == o.lo && hi == o.hi; }
};

class AvatarRiggedVertBudgetCache
{
public:
    static constexpr std::uint32_t kMaxEntryAgeFrames = 256u;

    bool lookup(
        std::uint64_t uuidLo,
        std::uint64_t uuidHi,
        std::uint64_t attachmentSig,
        std::uint32_t frameNum,
        std::uint32_t& outRiggedVerts) noexcept;

    void store(
        std::uint64_t uuidLo,
        std::uint64_t uuidHi,
        std::uint64_t attachmentSig,
        std::uint32_t frameNum,
        std::uint32_t riggedVerts) noexcept;

    void invalidateAvatar(std::uint64_t uuidLo, std::uint64_t uuidHi) noexcept;
    void pruneStale(std::uint32_t frameNum, std::uint32_t maxUnusedFrames = 600u) noexcept;
    void clear() noexcept;

    std::size_t size() const noexcept { return mEntries.size(); }
    std::uint64_t hits() const noexcept { return mHits; }
    std::uint64_t misses() const noexcept { return mMisses; }
    void resetStats() noexcept { mHits = 0u; mMisses = 0u; }

private:
    struct Entry
    {
        std::uint64_t attachmentSig = 0u;
        std::uint32_t riggedVerts = 0u;
        std::uint32_t cachedFrame = 0u;
        std::uint32_t lastSeenFrame = 0u;
    };
    struct KeyHash
    {
        std::size_t operator()(const AvatarUuidKey& k) const noexcept
        {
            std::uint64_t h = k.lo ^ (k.hi * 0x9e3779b97f4a7c15ULL);
            h ^= h >> 33u;
            h *= 0xff51afd7ed558ccdULL;
            h ^= h >> 33u;
            return static_cast<std::size_t>(h);
        }
    };

    std::unordered_map<AvatarUuidKey, Entry, KeyHash> mEntries;
    std::uint64_t mHits = 0u;
    std::uint64_t mMisses = 0u;
};

AvatarRiggedVertBudgetCache& threadAvatarRiggedVertBudgetCache() noexcept;

struct AvatarPolicyCadenceInput
{
    std::uint32_t frameNum = 0u;
    std::uint32_t avatarSlotIndex = 0u;
    std::uint32_t lastRefreshFrame = 0u;
    std::uint32_t incompleteMeshRebakeStreak = 0u;
    std::uint32_t incompleteTexRebakeStreak = 0u;
    std::uint32_t framesSinceLastBake = 0u;
    std::uint32_t posePeriodFrames = 100u;
    bool hasCachedAppearanceHash = false;
    bool hasCachedPoseHash = false;
    bool wasJellyDoll = false;
    bool lastObservedIncompleteMesh = false;
    bool isNearOrActive3D = false;
    bool hasValidGpuImpostor = false;
    bool hasCompleteSettledImpostor = false;
    bool attachmentOrBakedSigChanged = false;
    bool movedOrTurned = false;
};

bool shouldRunAvatarAppearanceRefresh(const AvatarPolicyCadenceInput& in) noexcept;
bool shouldSampleAvatarPoseHash(const AvatarPolicyCadenceInput& in) noexcept;
bool shouldRunAvatarReadyTexScanNow(
    const AvatarPolicyCadenceInput& in,
    bool basePolicyScanDue,
    std::uint32_t backoffScansIssuedThisFrame,
    std::uint32_t maxBackoffScansPerFrame = 4u) noexcept;

// ---------------------------------------------------------------------------
// 6. Safe LLPipeline::stateSort / rebuildPriorityGroups distant-static throttle
// ---------------------------------------------------------------------------
struct StateSortGroupThrottleInput
{
    std::uint32_t frameNum = 0u;
    std::uint64_t groupHash = 0u;
    float groupDistance = 0.0f;
    float lastUpdateDistance = 0.0f;
    bool isVolumePartition = false;
    bool isBridge = false;
    bool isHud = false;
    bool isSelfAvatar = false;
    bool hasDrawMap = false;
    bool hasNewDrawInfo = false;
    bool hasGeomOrMeshDirty = false;
    bool hasUrgentDrawable = false;
};

bool isDistantStaticGroupThrottleableForLod(
    const StateSortGroupThrottleInput& in,
    float minDistantMeters = 32.0f) noexcept;

bool shouldRunDistantStaticGroupLodThisFrame(
    const StateSortGroupThrottleInput& in,
    bool budgetRemaining,
    std::uint32_t cadenceShift = 2u,
    float minDistantMeters = 32.0f) noexcept;

bool isPriorityRebuildGroupUrgent(
    const StateSortGroupThrottleInput& in,
    float nearDistMeters = 28.0f) noexcept;

// O(1) pre-filter check before scanning elements of a candidate distant static group.
// Returns true if the group can skip element-walking for LOD throttling (either because
// it is already non-throttleable in O(1), OR because LOD will run this frame anyway).
bool canSkipStateSortElementWalkForLod(
    const StateSortGroupThrottleInput& quickIn,
    bool budgetRemaining,
    std::uint32_t cadenceShift = 2u,
    float minDistantMeters = 32.0f) noexcept;

// Rotating circular scan window across visible groups so tail groups (#65..N) are never
// permanently starved when distant-static LOD budget is exhausted on fixed-order iteration.
bool shouldScanStateSortLodGroupWindow(
    std::size_t groupIndex,
    std::size_t totalGroups,
    std::uint32_t frameNum,
    std::size_t scanWindowSize = 64u) noexcept;

struct PriorityRebuildQueuePolicy
{
    float nearDistMeters = 32.0f;
    std::size_t maxNewTailElementScansPerFrame = 32u;
    std::size_t maxDeferredInspectBatchPerFrame = 64u;
    std::size_t maxDistantStaticRebuildsPerFrame = 48u;
    std::size_t minUrgentGroupsPerFrame = 2u;
    std::size_t maxVisibleForwardProgressPerFrame = 2u;
};

struct PriorityRebuildStepResult
{
    std::size_t groupsRebuilt = 0u;
    std::size_t urgentRebuilt = 0u;
    std::size_t distantStaticRebuilt = 0u;
    std::size_t visibleRebuilt = 0u;
    std::size_t deadRemoved = 0u;
    std::size_t newTailProcessed = 0u;
    std::size_t deferredInspected = 0u;
    std::size_t elementWalksPerformed = 0u;
    std::size_t deferredPrefixCountAfter = 0u;
};

// Bounded O(1)-amortized priority rebuild queue scheduler for LLPipeline::mGroupQ1.
// Maintains [0 .. mDeferredPrefixCount) as already-classified deferred distant-static groups
// drained via round-robin cursor strictly within frame time budget, and [mDeferredPrefixCount .. N)
// as newly-enqueued / urgent-tail groups processed first every frame.
class PriorityRebuildQueueScheduler
{
public:
    void reset() noexcept
    {
        mDeferredPrefixCount = 0u;
        mDeferredCursor = 0u;
    }

    void syncQueueSize(std::size_t queueSize) noexcept
    {
        if (mDeferredPrefixCount > queueSize)
        {
            mDeferredPrefixCount = 0u;
            mDeferredCursor = 0u;
        }
        else if (mDeferredPrefixCount == 0u)
        {
            mDeferredCursor = 0u;
        }
        else if (mDeferredCursor >= mDeferredPrefixCount)
        {
            mDeferredCursor %= mDeferredPrefixCount;
        }
    }

    std::size_t deferredPrefixCount() const noexcept { return mDeferredPrefixCount; }
    std::size_t deferredCursor() const noexcept { return mDeferredCursor; }

    // Callbacks:
    //   isDeadFn(GroupPtr g) -> bool
    //   onDeadFn(GroupPtr g) -> void
    //   isHudFn(GroupPtr g) -> bool
    //   isExemptParticleFn(GroupPtr g) -> bool
    //   isFrustumVisibleFn(GroupPtr g) -> bool
    //   isSelfAvatarQuickFn(GroupPtr g) -> bool
    //   quickNeedsElementScanFn(GroupPtr g) -> bool  (true ONLY if O(1) checks say >nearDist static volume w/ drawMap)
    //   scanUrgentElementsFn(GroupPtr g, bool& outIsSelfAvatar) -> bool (true if urgent)
    //   elapsedSecFn() -> float
    //   rebuildFn(GroupPtr g) -> void
    template <
        typename GroupPtr,
        typename IsDeadFn,
        typename OnDeadFn,
        typename IsHudFn,
        typename IsExemptParticleFn,
        typename IsFrustumVisibleFn,
        typename IsSelfAvatarQuickFn,
        typename QuickNeedsElementScanFn,
        typename ScanUrgentElementsFn,
        typename ElapsedSecFn,
        typename RebuildFn>
    PriorityRebuildStepResult processQueue(
        std::vector<GroupPtr>& queue,
        const PriorityRebuildQueuePolicy& policy,
        bool useFrameBudget,
        float budgetSec,
        float priorSpentSec,
        std::size_t priorUrgentRebuiltThisFrame,
        bool renderingHuds,
        IsDeadFn&& isDeadFn,
        OnDeadFn&& onDeadFn,
        IsHudFn&& isHudFn,
        IsExemptParticleFn&& isExemptParticleFn,
        IsFrustumVisibleFn&& isFrustumVisibleFn,
        IsSelfAvatarQuickFn&& isSelfAvatarQuickFn,
        QuickNeedsElementScanFn&& quickNeedsElementScanFn,
        ScanUrgentElementsFn&& scanUrgentElementsFn,
        ElapsedSecFn&& elapsedSecFn,
        RebuildFn&& rebuildFn)
    {
        PriorityRebuildStepResult res{};
        if (queue.empty())
        {
            reset();
            return res;
        }
        if (renderingHuds || !useFrameBudget)
        {
            reset();
        }
        syncQueueSize(queue.size());

        std::size_t deferredCount = mDeferredPrefixCount;
        const std::size_t totalCount = queue.size();
        std::vector<GroupPtr> newlyDeferredDistant;
        std::vector<GroupPtr> remainingUrgentTail;
        const std::size_t tailCount = totalCount - deferredCount;
        if (tailCount > 0u)
        {
            newlyDeferredDistant.reserve(std::min<std::size_t>(tailCount, 64u));
            remainingUrgentTail.reserve(std::min<std::size_t>(tailCount, 32u));
        }

        // Phase A: Process newly-enqueued / urgent-tail groups [deferredCount .. totalCount).
        for (std::size_t idx = deferredCount; idx < totalCount; ++idx)
        {
            GroupPtr group = queue[idx];
            if (!group)
            {
                continue;
            }
            ++res.newTailProcessed;
            if (isDeadFn(group))
            {
                onDeadFn(group);
                ++res.deadRemoved;
                continue;
            }
            const bool isHud = isHudFn(group);
            if (renderingHuds && !isHud)
            {
                remainingUrgentTail.push_back(group);
                continue;
            }
            const bool exemptParticle = isExemptParticleFn(group);
            const bool isVisible = isFrustumVisibleFn(group);
            const bool isSelfQuick = isSelfAvatarQuickFn(group);
            const float elapsedNow = useFrameBudget ? elapsedSecFn() : 0.0f;
            const bool budgetExhausted = useFrameBudget && (elapsedNow >= budgetSec);
            const std::size_t totalUrgentSoFar = priorUrgentRebuiltThisFrame + res.groupsRebuilt;

            // O(1) quick check FIRST — zero element walks for HUD, self, near (<=32m), bridge,
            // non-volume, empty drawMap, NEW_DRAWINFO, glow, hover, or large (>256) groups.
            const bool candidateDistantStatic =
                !isHud && !exemptParticle && !isSelfQuick && quickNeedsElementScanFn(group);

            if (!candidateDistantStatic)
            {
                // O(1)-confirmed urgent group.
                const bool allowVisibleFwd =
                    isVisible && (res.visibleRebuilt < policy.maxVisibleForwardProgressPerFrame);
                const bool deferUrgent =
                    budgetExhausted &&
                    !isHud &&
                    !exemptParticle &&
                    !isSelfQuick &&
                    !allowVisibleFwd &&
                    totalUrgentSoFar >= policy.minUrgentGroupsPerFrame &&
                    (res.groupsRebuilt > 0u || priorSpentSec > 0.0f);
                if (deferUrgent)
                {
                    remainingUrgentTail.push_back(group);
                    continue;
                }
                rebuildFn(group);
                ++res.groupsRebuilt;
                ++res.urgentRebuilt;
                if (isVisible)
                {
                    ++res.visibleRebuilt;
                }
                continue;
            }

            // Candidate distant static group (>nearDist, valid drawMap, PARTITION_VOLUME).
            // Check budget/quota O(1) FIRST BEFORE walking any elements!
            if (!budgetExhausted && res.distantStaticRebuilt < policy.maxDistantStaticRebuildsPerFrame)
            {
                // Budget remains: rebuild directly without paying an O(256) element scan first!
                rebuildFn(group);
                ++res.groupsRebuilt;
                ++res.distantStaticRebuilt;
                if (isVisible)
                {
                    ++res.visibleRebuilt;
                }
                continue;
            }

            // Budget or distant-rebuild cap reached: only walk elements on a bounded slice of
            // newly-enqueued distant groups (never walking 2,000+ deferred groups!).
            const bool urgentCouldStillRebuild =
                !budgetExhausted ||
                (isVisible && res.visibleRebuilt < policy.maxVisibleForwardProgressPerFrame) ||
                (totalUrgentSoFar < policy.minUrgentGroupsPerFrame) ||
                (res.groupsRebuilt == 0u && priorSpentSec <= 0.0f);
            const std::size_t scanLimitNow = urgentCouldStillRebuild
                ? policy.maxNewTailElementScansPerFrame
                : std::min<std::size_t>(policy.maxNewTailElementScansPerFrame, 8u);
            bool groupIsUrgent = false;
            bool isSelfFromScan = false;
            if (res.elementWalksPerformed < scanLimitNow)
            {
                ++res.elementWalksPerformed;
                groupIsUrgent = scanUrgentElementsFn(group, isSelfFromScan);
            }

            if (groupIsUrgent || isSelfFromScan)
            {
                const bool allowVisibleFwd =
                    isVisible && (res.visibleRebuilt < policy.maxVisibleForwardProgressPerFrame);
                const bool deferUrgent =
                    budgetExhausted &&
                    !isSelfFromScan &&
                    !allowVisibleFwd &&
                    totalUrgentSoFar >= policy.minUrgentGroupsPerFrame &&
                    (res.groupsRebuilt > 0u || priorSpentSec > 0.0f);
                if (deferUrgent)
                {
                    remainingUrgentTail.push_back(group);
                    continue;
                }
                rebuildFn(group);
                ++res.groupsRebuilt;
                ++res.urgentRebuilt;
                if (isVisible)
                {
                    ++res.visibleRebuilt;
                }
                continue;
            }

            newlyDeferredDistant.push_back(group);
        }

        // Phase B: Drain deferred distant-static prefix [0 .. deferredCount) in-place with
        // O(1) budget check FIRST and bounded round-robin cursor (zero full-queue walks!).
        if (!renderingHuds && deferredCount > 0u)
        {
            while (deferredCount > 0u &&
                   res.deferredInspected < policy.maxDeferredInspectBatchPerFrame &&
                   res.distantStaticRebuilt < policy.maxDistantStaticRebuildsPerFrame)
            {
                const float elapsedNow = useFrameBudget ? elapsedSecFn() : 0.0f;
                const bool guaranteedForwardProgress =
                    (res.groupsRebuilt == 0u && priorSpentSec <= 0.0f && res.distantStaticRebuilt == 0u);
                if (useFrameBudget && elapsedNow >= budgetSec && !guaranteedForwardProgress)
                {
                    break;
                }
                if (mDeferredCursor >= deferredCount)
                {
                    mDeferredCursor = 0u;
                }
                GroupPtr group = queue[mDeferredCursor];
                ++res.deferredInspected;
                if (!group)
                {
                    queue[mDeferredCursor] = queue[--deferredCount];
                    continue;
                }
                if (isDeadFn(group))
                {
                    onDeadFn(group);
                    ++res.deadRemoved;
                    queue[mDeferredCursor] = queue[--deferredCount];
                    continue;
                }
                const bool isVisible = isFrustumVisibleFn(group);
                const bool becameQuickUrgent =
                    isHudFn(group) || isExemptParticleFn(group) ||
                    isSelfAvatarQuickFn(group) || !quickNeedsElementScanFn(group);
                rebuildFn(group);
                queue[mDeferredCursor] = queue[--deferredCount];
                if (deferredCount > 0u)
                {
                    mDeferredCursor = (mDeferredCursor + 1u) % deferredCount;
                }
                ++res.groupsRebuilt;
                if (becameQuickUrgent)
                {
                    ++res.urgentRebuilt;
                }
                else
                {
                    ++res.distantStaticRebuilt;
                }
                if (isVisible)
                {
                    ++res.visibleRebuilt;
                }
            }
        }

        // Reassemble queue in-place without copying untouched deferred prefix elements:
        // [0 .. deferredCount)              : remaining deferred distant-static prefix
        // [deferredCount .. newPrefixEnd)   : newly deferred distant-static groups
        // [newPrefixEnd .. finalSize)       : remaining urgent tail (processed first next frame)
        queue.resize(deferredCount);
        for (GroupPtr g : newlyDeferredDistant)
        {
            queue.push_back(g);
        }
        mDeferredPrefixCount = queue.size();
        if (mDeferredPrefixCount == 0u)
        {
            mDeferredCursor = 0u;
        }
        else if (mDeferredCursor >= mDeferredPrefixCount)
        {
            mDeferredCursor %= mDeferredPrefixCount;
        }
        for (GroupPtr g : remainingUrgentTail)
        {
            queue.push_back(g);
        }
        res.deferredPrefixCountAfter = mDeferredPrefixCount;
        return res;
    }

private:
    std::size_t mDeferredPrefixCount = 0u;
    std::size_t mDeferredCursor = 0u;
};

// ---------------------------------------------------------------------------
// 7. Steg 2A Retained Dirty-Tracked Step-2bOct Cache & Owner/Post-Cand Policies
// ---------------------------------------------------------------------------
bool isRetainedStep2bOctEnabled() noexcept;
// Test-only override: <0 clears override (use env/default), 0 forces OFF, >0 forces ON.
void setRetainedStep2bOctEnabledOverrideForTest(int overrideMode) noexcept;

struct RetainedStep2bOctCameraPose
{
    std::array<float, 3> camOrigin{0.0f, 0.0f, 0.0f};
    std::array<float, 20> frustumPlanes{}; // 5 planes * (nx, ny, nz, nw)
    std::array<float, 3> sunToLight{0.0f, 0.0f, 1.0f};
    float camZoomFactorSq = 1.0f;
    float zFar = 128.0f;
    bool sunShadowActive = false;
    bool dxrOmniRoomActive = false;
    bool planarMirrorActive = false;
};

bool isRetainedStep2bOctCameraPoseCompatible(
    const RetainedStep2bOctCameraPose& cached,
    const RetainedStep2bOctCameraPose& live,
    float maxCamOriginDeltaMeters = 0.02f,
    float maxPlaneDelta = 0.0005f) noexcept;

inline std::uint64_t mixRetainedStampedGroupPtrHash(std::uint64_t ptrVal) noexcept
{
    std::uint64_t h = ptrVal;
    h ^= h >> 33u;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33u;
    h *= 0xc4ceb9fe1a85ec53ULL;
    h ^= h >> 33u;
    return h;
}

inline std::uint64_t makeStaticArenaRetiredSig(
    std::uint32_t deadVerts,
    std::uint32_t deadIndices,
    std::size_t retiredVertSpans,
    std::size_t retiredIdxSpans) noexcept
{
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t v) noexcept {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(static_cast<std::uint64_t>(deadVerts));
    mix(static_cast<std::uint64_t>(deadIndices));
    mix(static_cast<std::uint64_t>(retiredVertSpans));
    mix(static_cast<std::uint64_t>(retiredIdxSpans));
    return h;
}

struct RetainedStep2bOctBatchEpochSnapshot
{
    std::uint64_t arenaGeneration = 0u;
    std::uint64_t worldTexEvictionEpoch = 0u;
    std::uint64_t gltfMatMutationEpoch = 0u;
    std::uint64_t worldGeneration = 0u;
    std::uint64_t volumeOctreeEpoch = 0u;
    std::uint64_t retainedInvalidationsTotal = 0u;
    std::uint64_t lateVboInvEpoch = 0u;
    std::uint64_t staticArenaRetiredSig = 0u;
    std::uint64_t retainedStampedGroupsHash = 0u;
    std::size_t totalObjects = 0u;
    std::uint32_t deadObjectCount = 0u;
    std::size_t regionCount = 0u;
    std::size_t cachedCandidateCount = 0u;
    std::size_t fastReplayCacheSize = 0u;
    std::size_t staticSliceCacheSize = 0u;
    std::size_t retainedStampedGroupCount = 0u;
    std::uint32_t capturedFrame = 0u;
    RetainedStep2bOctCameraPose cameraPose{};
    bool valid = false;
};

struct RetainedStep2bOctBatchLiveState
{
    std::uint64_t arenaGeneration = 0u;
    std::uint64_t worldTexEvictionEpoch = 0u;
    std::uint64_t gltfMatMutationEpoch = 0u;
    std::uint64_t worldGeneration = 0u;
    std::uint64_t volumeOctreeEpoch = 0u;
    std::uint64_t retainedInvalidationsTotal = 0u;
    std::uint64_t lateVboInvEpoch = 0u;
    std::uint64_t staticArenaRetiredSig = 0u;
    std::uint64_t retainedStampedGroupsHash = 0u;
    std::size_t totalObjects = 0u;
    std::uint32_t deadObjectCount = 0u;
    std::size_t regionCount = 0u;
    std::size_t cachedCandidateCount = 0u;
    std::size_t fastReplayCacheSize = 0u;
    std::size_t staticSliceCacheSize = 0u;
    std::size_t retainedStampedGroupCount = 0u;
    std::uint32_t frameNum = 0u;
    RetainedStep2bOctCameraPose cameraPose{};
    bool tailIntact = true;
    bool regionChangedOrUnloaded = false;
    bool needFullStep2bRescan = false;
    bool hasDirtyVisibleVolumes = false;
    bool hasBatchTextureSlotChanged = false;
    bool hasBatchStaticSliceRetired = true;
    bool hasBatchRelevantObjListChurn = true;
    bool hasBatchRelevantOctreeMutation = true;
    bool hasDroppedStampedGroup = true;
};

bool canUseRetainedStep2bOctBatchFastPath(
    const RetainedStep2bOctBatchEpochSnapshot& cached,
    const RetainedStep2bOctBatchLiveState& live,
    std::uint32_t maxBatchAgeFrames = 120u) noexcept;

struct RetainedStep2bOctCaptureBackoffState
{
    bool hasPrevCameraPose = false;
    RetainedStep2bOctCameraPose prevCameraPose{};
    std::uint32_t lastCaptureFrame = 0u;
    std::uint32_t nextEligibleCaptureFrame = 0u;
    std::uint32_t consecutiveImmediateMisses = 0u;
    bool awaitingPostCaptureCheck = false;
};

bool shouldCaptureRetainedStep2bOctBatch(
    const RetainedStep2bOctCaptureBackoffState& state,
    const RetainedStep2bOctBatchLiveState& live) noexcept;

void noteRetainedStep2bOctBatchOutcome(
    RetainedStep2bOctCaptureBackoffState& state,
    const RetainedStep2bOctCameraPose& liveCameraPose,
    std::uint32_t frameNum,
    bool batchHit,
    bool capturedThisFrame) noexcept;

struct RetainedStep2bOctEntrySnapshot
{
    const void* objPtr = nullptr;
    const void* drawablePtr = nullptr;
    const void* sgPtr = nullptr;
    const void* modelMatPtr = nullptr;
    std::uint64_t arenaGeneration = 0u;
    std::uint64_t worldTexCommitEpoch = 0u;
    std::uint64_t worldTexEvictionEpoch = 0u;
    std::uint64_t gltfMatMutationEpoch = 0u;
    std::uint64_t faceBindingStamp = 0u;
    std::uint32_t drawableState = 0u;
    std::int32_t numFaces = 0;
    std::uint32_t localId = 0u;
    std::array<float, 3> posAgent{0.0f, 0.0f, 0.0f};
    std::array<float, 12> modelMat12{};
    bool hasAnyGltfMat = false;
};

struct RetainedStep2bOctEntryLiveState
{
    const void* liveObjPtr = nullptr;
    const void* liveDrawablePtr = nullptr;
    const void* liveSgPtr = nullptr;
    const void* liveModelMatPtr = nullptr;
    const float* liveModelMat12 = nullptr;
    std::uint64_t arenaGeneration = 0u;
    std::uint64_t worldTexCommitEpoch = 0u;
    std::uint64_t worldTexEvictionEpoch = 0u;
    std::uint64_t gltfMatMutationEpoch = 0u;
    std::uint64_t faceBindingStamp = 0u;
    std::uint32_t drawableState = 0u;
    std::int32_t numFaces = 0;
    std::uint32_t frameNum = 0u;
    std::array<float, 3> posAgent{0.0f, 0.0f, 0.0f};
    bool objDeadOrAttachmentOrHud = false;
    bool drawableDeadOrDynamic = false;
    bool sgDeadOrDirty = false;
    bool candidateMetaValid = true;
    bool hasLateVboInvalidations = false;
};

struct RetainedStep2bOctEntryDecision
{
    bool valid = false;
    bool needTexSlotVerify = false;
    bool needGltfAudit = false;
    bool needVboAudit = false;
};

RetainedStep2bOctEntryDecision evaluateRetainedStep2bOctEntry(
    const RetainedStep2bOctEntrySnapshot& cached,
    const RetainedStep2bOctEntryLiveState& live) noexcept;

struct OwnerAvatarAuditInput
{
    std::uint32_t frameNum = 0u;
    std::uint32_t avatarIndex = 0u;
    bool alreadyDirty = false;
    bool hasFaceBindingProbe = false;
    bool hasFaceBindingMutation = false;
    bool isSelf = false;
    bool suppress3DInMainView = false;
    bool isBakingImpostor = false;
    bool preBakeUnsuppress = false;
    bool resume3D = false;
    bool isJellyDoll = false;
    bool hasCachedActiveAttPts = false;
};

struct OwnerAvatarAuditDecision
{
    bool walkAttachmentPointMap = false;
    bool verifyBranchNodes = false;
};

OwnerAvatarAuditDecision evaluateOwnerAvatarFastPathAudit(
    const OwnerAvatarAuditInput& in) noexcept;

struct PostCandTexPollInput
{
    std::uint32_t frameNum = 0u;
    std::uint32_t lastTexPollFrame = 0u;
    std::uint32_t baseWarmupPollInterval = 8u;
    std::uint32_t residentPollsIssuedThisFrame = 0u;
    std::uint32_t maxResidentPollsPerFrame = 64u;
    bool goalEscalated = false;
    bool hasFallbackOrMissingSlot = false;
    bool warmupPending = false;
    bool allSlotsAtTarget = true;
    bool worldTexCommitEpochAdvanced = false;
    bool promotedFromFallbackOrChangedSlot = false;
};

bool shouldRunPostCandLightweightTexPoll(const PostCandTexPollInput& in) noexcept;

// ---------------------------------------------------------------------------
// 7. Lightweight Step-2a sub-phase telemetry (6 buckets + cache counters)
// ---------------------------------------------------------------------------
struct Step2aSubPhaseSample
{
    std::uint32_t viewerFrame = 0u;
    double step2aCandidateMs = 0.0;
    double probeMirrorMs = 0.0;
    double waterGlowMs = 0.0;
    double avatarRosterMs = 0.0;
    double ownerHierarchyMs = 0.0;
    double retainedValidateEmitMs = 0.0;
    double staticPassScanMs = 0.0;
    std::uint32_t mirrorCacheHits = 0u;
    std::uint32_t mirrorCacheMisses = 0u;
    std::uint32_t worldMutSkipped = 0u;
    std::uint32_t retainedGoalKept = 0u;
    std::uint32_t retainedTexMatRefreshes = 0u;
    std::uint32_t retainedFastEpochHits = 0u;
};

class Step2aSubPhaseBatchLogger
{
public:
    static constexpr std::size_t kBatchSize = 16u;

    // Appends sample; when the batch reaches kBatchSize, formats a single compact log line
    // into outFormattedLine, resets the batch, and returns true.
    bool pushAndFormatIfFull(const Step2aSubPhaseSample& sample, std::string& outFormattedLine);
    void reset() noexcept { mCount = 0u; }
    std::size_t count() const noexcept { return mCount; }

private:
    std::array<Step2aSubPhaseSample, kBatchSize> mSamples{};
    std::size_t mCount = 0u;
};

Step2aSubPhaseBatchLogger& threadStep2aSubPhaseLogger() noexcept;

// ---------------------------------------------------------------------------
// 8. Round 49: Coalesced rendered-VBO interval coverage + mature eviction gates
// ---------------------------------------------------------------------------
struct CoalescedVbCoverNode
{
    std::uint32_t vStart = 0u;
    std::uint32_t vEnd = 0u;
    std::int32_t nextIdx = -1;
};

// Merges [vStart, vEnd] into the per-VBO singly-linked list of disjoint coalesced intervals,
// absorbing overlapping or adjacent ranges (without U32 overflow) so contiguous rigged VBOs
// collapse to 1 node instead of 30-60 LLDrawInfo nodes.
inline void insertCoalescedVbCoverRange(
    std::int32_t& headIdx,
    std::vector<CoalescedVbCoverNode>& nodes,
    std::uint32_t vStart,
    std::uint32_t vEnd)
{
    const std::uint32_t effEnd = (vEnd >= vStart) ? vEnd : vStart;
    if (headIdx >= 0)
    {
        // Fast path: check head node first (adjacent/overlapping sequential LLDrawInfos).
        CoalescedVbCoverNode& head = nodes[static_cast<std::size_t>(headIdx)];
        if (vStart >= head.vStart && effEnd <= head.vEnd)
        {
            return;
        }
    }
    std::uint32_t mergedStart = vStart;
    std::uint32_t mergedEnd = effEnd;
    std::int32_t targetIdx = -1;
    bool mergedAnyAdditional = false;
    do
    {
        mergedAnyAdditional = false;
        std::int32_t prevIdx = -1;
        std::int32_t curIdx = headIdx;
        while (curIdx >= 0)
        {
            CoalescedVbCoverNode& cur = nodes[static_cast<std::size_t>(curIdx)];
            const std::int32_t nextIdx = cur.nextIdx;
            if (curIdx == targetIdx)
            {
                prevIdx = curIdx;
                curIdx = nextIdx;
                continue;
            }
            const bool touchesOrOverlaps =
                (static_cast<std::uint64_t>(mergedEnd) + 1ull >= static_cast<std::uint64_t>(cur.vStart)) &&
                (static_cast<std::uint64_t>(cur.vEnd) + 1ull >= static_cast<std::uint64_t>(mergedStart));
            if (touchesOrOverlaps)
            {
                const std::uint32_t prevStart = mergedStart;
                const std::uint32_t prevEnd = mergedEnd;
                if (cur.vStart < mergedStart) mergedStart = cur.vStart;
                if (cur.vEnd > mergedEnd) mergedEnd = cur.vEnd;
                if (targetIdx < 0)
                {
                    targetIdx = curIdx;
                    prevIdx = curIdx;
                }
                else
                {
                    // Unlink absorbed duplicate node; prevIdx remains unchanged.
                    if (prevIdx >= 0)
                    {
                        nodes[static_cast<std::size_t>(prevIdx)].nextIdx = nextIdx;
                    }
                    else
                    {
                        headIdx = nextIdx;
                    }
                }
                if (mergedStart != prevStart || mergedEnd != prevEnd)
                {
                    mergedAnyAdditional = true;
                }
            }
            else
            {
                prevIdx = curIdx;
            }
            curIdx = nextIdx;
        }
    } while (mergedAnyAdditional && headIdx >= 0 && nodes[static_cast<std::size_t>(headIdx)].nextIdx >= 0);
    if (targetIdx >= 0)
    {
        nodes[static_cast<std::size_t>(targetIdx)].vStart = mergedStart;
        nodes[static_cast<std::size_t>(targetIdx)].vEnd = mergedEnd;
        return;
    }
    const std::int32_t newIdx = static_cast<std::int32_t>(nodes.size());
    nodes.push_back(CoalescedVbCoverNode{mergedStart, mergedEnd, headIdx});
    headIdx = newIdx;
}

inline bool isVbRangeCoveredByCoalescedNodes(
    std::int32_t headIdx,
    const std::vector<CoalescedVbCoverNode>& nodes,
    std::uint32_t vStart,
    std::uint32_t vEnd) noexcept
{
    const std::uint32_t effEnd = (vEnd >= vStart) ? vEnd : vStart;
    for (std::int32_t idx = headIdx; idx >= 0; idx = nodes[static_cast<std::size_t>(idx)].nextIdx)
    {
        const CoalescedVbCoverNode& iv = nodes[static_cast<std::size_t>(idx)];
        if (vStart >= iv.vStart && effEnd <= iv.vEnd)
        {
            return true;
        }
    }
    return false;
}

inline bool isRetiredRiggedSpanMatureNow(
    std::uint32_t frameNum,
    std::uint64_t retiredAtFrame,
    std::uint32_t safeDelayFrames) noexcept
{
    return static_cast<std::uint64_t>(frameNum) >=
        (retiredAtFrame + static_cast<std::uint64_t>(safeDelayFrames));
}

inline std::uint32_t pass2RiggedEvictIdleThreshold(std::uint32_t safeDelayFrames) noexcept
{
    return (safeDelayFrames > 6u) ? safeDelayFrames : 6u;
}

// Round 50: short staggered backoff for rigged map draws dropped strictly due to arena saturation.
// Any arena compaction (arenaGen change) or slice eviction (eraseEpoch change) invalidates immediately.
struct RiggedMapDropBackoffEntry
{
    const void* vb = nullptr;
    std::uint32_t vStart = 0u;
    std::uint32_t vEnd = 0u;
    std::uint32_t retryFrame = 0u;
    std::uint64_t arenaGen = 0u;
    std::uint64_t eraseEpoch = 0u;
};

inline bool isRiggedMapDropBackoffActive(
    const RiggedMapDropBackoffEntry& entry,
    std::uint32_t frameNum,
    std::uint64_t curArenaGen,
    std::uint64_t curEraseEpoch,
    const void* vb,
    std::uint32_t vStart,
    std::uint32_t vEnd) noexcept
{
    return frameNum < entry.retryFrame &&
           entry.arenaGen == curArenaGen &&
           entry.eraseEpoch == curEraseEpoch &&
           entry.vb == vb &&
           entry.vStart == vStart &&
           entry.vEnd == vEnd;
}

inline std::uint32_t computeRiggedMapDropBackoffRetryFrame(
    std::uint32_t frameNum,
    std::uintptr_t drawInfoPtrBits) noexcept
{
    return frameNum + 6u + static_cast<std::uint32_t>((drawInfoPtrBits >> 4u) & 3u);
}

void resetAllCachesForTest() noexcept;
} // namespace firedodo_step2a_cache
