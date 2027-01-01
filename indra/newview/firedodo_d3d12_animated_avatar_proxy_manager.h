// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
/**
 * @file firedodo_d3d12_animated_avatar_proxy_manager.h
 * @brief Round 128 (Step 2B): Async worker-thread manager, disk cache, and per-avatar
 *        runtime state for Animated Merged 3D Avatar Proxies.
 */

#include "firedodo_d3d12_animated_avatar_proxy_internal.h"
#include "firedodo_d3d12_cutover_internal.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace firedodo_d3d12_avatar_proxy
{
    struct ProxyLodGpuUploadState
    {
        std::uint64_t arenaGeneration = 0u;
        std::uint32_t arenaBaseVert = 0u;
        std::uint32_t arenaFirstIdx = 0u;
        std::uint32_t arenaVertCount = 0u;
        std::uint32_t arenaIdxCount = 0u;
        std::uint32_t persistentSkinnedBaseVert = 0xFFFFFFFFu;
        std::uint32_t persistentSkinnedVertCap = 0u;
        std::uint32_t lastGpuSkinnedFrame = 0u;
        std::uint32_t lastDrawnFrame = 0u;
        std::uint64_t lastPoseHash = 0u;
        bool          uploaded = false;
        std::vector<std::vector<float>> prevChunkPalettes;
        // Continuous bone-palette interpolation between skeleton cadence keyframes.
        std::vector<std::vector<float>> interpStartChunkPalettes;
        std::vector<std::vector<float>> interpTargetChunkPalettes;
        std::uint32_t interpSpanFrames = 1u;
        std::uint32_t interpStepFrames = 0u;
        bool          interpActive = false;
    };

    struct ProxyCachedMatSlot
    {
        firedodo_d3d12_cutover::D3D12NativeMeshDrawItem draw{};
        // Exact world-texture keys for [baseColor, normal, orm, emissive] so every frame
        // calls harvestedTextureKeys.note(slot, key) (required by resolveReadyWorldTexSlotLocal!)
        // and detects evicted/unloaded slots immediately.
        std::array<std::uint64_t, 4> texKeys{0u, 0u, 0u, 0u};
        bool wantsBaseColorTex = false;
    };

    struct ProxyUniqueTexRef
    {
        std::uint32_t slot = 0u;
        std::uint64_t key = 0u;
        bool          isNormal = false;
    };

    // Round 134: Lossless GPU-to-GPU compaction descriptors for uploaded proxy LOD spans
    // inside RiggedBindArena (eliminates compaction-induced proxy re-uploads and blinks).
    struct ProxyCompactionSpan
    {
        std::uint32_t avatarLocalId = 0u;
        std::uint8_t  tierIdx = 0u;
        std::uint32_t oldBaseVert = 0u;
        std::uint32_t vertCount = 0u;
        std::uint32_t oldFirstIdx = 0u;
        std::uint32_t idxCount = 0u;
    };

    struct ProxyCompactionRemap
    {
        std::uint32_t avatarLocalId = 0u;
        std::uint8_t  tierIdx = 0u;
        std::uint32_t newBaseVert = 0u;
        std::uint32_t newFirstIdx = 0u;
    };

    struct AvatarProxyRuntimeEntry
    {
        std::uint32_t avatarLocalId = 0u;
        std::shared_ptr<const BuiltAvatarProxy> readyProxy;
        std::shared_ptr<const BuiltAvatarProxy> pendingReadyProxy;
        std::uint64_t readyGeomHash = 0u;
        std::uint64_t pendingReadyGeomHash = 0u;
        std::uint64_t pendingGeomHash = 0u;
        bool          buildInFlight = false;
        std::uint32_t lastTouchedFrame = 0u;
        std::uint32_t pendingReadySinceFrame = 0u;
        std::uint32_t lastCaptureAttemptFrame = 0u;
        std::uint32_t lastOutfitChangeObservedFrame = 0u;
        std::uint32_t firstOutfitChangePendingFrame = 0u;
        std::uint64_t lastCapturedOutfitSig = 0u;
        std::uint64_t lastCheckedDirtyEpoch = 0u;
        std::uint32_t lastCheckedRootCount = 0u;
        bool          lastCheckedPendingMeshes = false;
        std::uint64_t cachedOutfitSig = 0u;
        ProxyLodTier  activeLodTier = ProxyLodTier::Medium;
        bool          releasedOld3DSlices = false;

        std::array<ProxyLodGpuUploadState, kProxyLodTierCount> lodGpu{};

        // Material-only fast cache (strictly aligned 1:1 with readyProxy->materialFaceIds!):
        std::uint64_t cachedMatHash = 0u;
        std::uint32_t lastMatRefreshFrame = 0u;
        std::uint64_t lastMatRefreshDirtyEpoch = 0u;
        bool          hasUnreadyOrStaleTex = false;
        bool          cachedAnyMissingPrimaryTex = false;
        bool          builtWithIncompleteVbos = false;
        bool          builtWithCoarseSourceLod = false;
        std::uint8_t  incompleteVboCaptureAttempts = 0u;
        std::uint8_t  initialCaptureFailStreak = 0u;
        std::uint8_t  zeroRootInitialWaitAttempts = 0u;
        std::uint32_t firstZeroRootDeferFrame = 0u;
        std::uint8_t  incompleteRebuildRetries = 0u;
        std::uint8_t  incompleteUpgradeCount = 0u;
        std::uint8_t  coarseLodUpgradeRetries = 0u;
        std::uint8_t  coarseLodUpgradeCount = 0u;
        std::uint8_t  consecutiveUnreadyMatRefreshes = 0u;
        std::uint32_t lastCapturedAttachmentFaceCount = 0u;
        std::uint32_t lastCapturedRootCount = 0u;
        std::uint32_t lastCapturedLod3ObjCount = 0u;
        std::uint32_t lastCoarseSourceUpgradeWakeFrame = 0u;
        std::uint32_t lastWakeAttemptFrame = 0u;
        std::unordered_map<std::uint64_t, ProxyCachedMatSlot> liveMatByFaceId;
        std::vector<ProxyCachedMatSlot> cachedMatDraws;
        std::vector<ProxyUniqueTexRef> uniqueTexRefs;
        std::vector<std::uint16_t> usedCanonicalJoints;
    };

    class AnimatedAvatarProxyManager
    {
    public:
        static AnimatedAvatarProxyManager& instance() noexcept;

        void setDiskCacheDirectory(const std::string& dirPath);
        void ensureDiskCacheDirectoryInitialized();

        // Non-blocking lookup/access on main harvest thread.
        // Returns pointer to runtime entry (created if createIfMissing is true).
        AvatarProxyRuntimeEntry* lookupOrCreateEntryMainThread(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum,
            bool createIfMissing = true);

        // Drains completed worker builds into the main-thread runtime table.
        void pollCompletedBuildsMainThread(
            std::uint32_t frameNum,
            const std::function<void(const ProxyLodGpuUploadState&)>& retireLodGpuFn = {});

        // Enqueues an async background build (with disk-cache lookup first) if geomHash
        // differs from both readyGeomHash and pendingGeomHash.
        bool enqueueBuildMainThread(
            std::uint32_t avatarLocalId,
            std::uint64_t geomHash,
            std::vector<ProxySourceFace>&& faces,
            std::uint32_t frameNum,
            std::vector<Mat3x4> canonicalJointWorlds = {},
            bool allowDiskCacheSave = true,
            float priorityScore = 0.0f);

        // Evicts entries not touched within maxIdleFrames and updates telemetry counts.
        void pruneStaleEntriesMainThread(
            std::uint32_t frameNum,
            std::uint32_t maxIdleFrames = 900u,
            const std::function<void(const ProxyLodGpuUploadState&)>& retireLodGpuFn = {});

        // Resets per-LOD GPU upload offsets when riggedBindArena compacts or resets.
        void invalidateGpuArenaUploadsMainThread(std::uint64_t newArenaGeneration);

        // Round 134: Collects live uploaded proxy LOD spans matching oldArenaGeneration so
        // RiggedArenaCompact copies them on GPU alongside sRiggedSliceCache without re-uploading.
        void collectUploadedLodSpansForCompactionMainThread(
            std::uint64_t oldArenaGeneration,
            std::vector<ProxyCompactionSpan>& outSpans) const;

        // Round 134: Applies compacted GPU VB/IB offsets to surviving proxy LODs (advancing their
        // arenaGeneration to newArenaGeneration and resetting SkinnedOutputArena slots), and marks
        // any non-remapped stale LODs unuploaded.
        void applyCompactedLodSpansMainThread(
            std::uint64_t newArenaGeneration,
            const std::vector<ProxyCompactionRemap>& remaps);

        // Resets ONLY persistentSkinnedBaseVert slots when SkinnedOutputArena resets
        // due to fragmentation without bumping riggedBindArenaGeneration.
        void invalidateSkinnedOutputSlotsMainThread();

        // Reports live uploaded proxy bind/skinned counts for arena watermark hints.
        void accumulateLiveArenaUsageMainThread(
            std::uint64_t activeArenaGeneration,
            std::uint32_t& ioLiveBindVerts,
            std::uint32_t& ioLiveBindIndices,
            std::uint32_t& ioLiveSkinnedVerts) const noexcept;

        // Main-thread lookup of target LLVOAvatar::mUpdatePeriod (1..4) for active visible animated proxies.
        // Returns 0 when not active or feature flag is off.
        int queryAnimatedProxyUpdatePeriodMainThread(std::uint64_t uuidHash) const noexcept;
        void beginActiveProxyPeriodFrameMainThread();
        void noteActiveProxyPeriodMainThread(std::uint64_t uuidHash, int period);

        // Cleanly stops background worker thread and releases RAM caches on teardown.
        void shutdown();

        ~AnimatedAvatarProxyManager();

    private:
        AnimatedAvatarProxyManager() = default;
        AnimatedAvatarProxyManager(const AnimatedAvatarProxyManager&) = delete;
        AnimatedAvatarProxyManager& operator=(const AnimatedAvatarProxyManager&) = delete;

        struct BuildJob
        {
            std::uint32_t avatarLocalId = 0u;
            std::uint64_t geomHash = 0u;
            std::vector<ProxySourceFace> faces;
            std::vector<Mat3x4> canonicalJointWorlds;
            bool allowDiskCacheSave = true;
            float priorityScore = 0.0f;
        };

        struct CompletedBuild
        {
            std::uint32_t avatarLocalId = 0u;
            std::uint64_t geomHash = 0u;
            std::shared_ptr<const BuiltAvatarProxy> proxy;
            bool fromDiskCache = false;
        };

        void ensureWorkerStartedLocked();
        void workerThreadMain();
        std::filesystem::path makeDiskCachePath(std::uint64_t geomHash) const;
        bool tryLoadFromDiskCache(std::uint64_t geomHash, BuiltAvatarProxy& outProxy) const;
        void trySaveToDiskCache(const BuiltAvatarProxy& proxy) const;
        void pruneDiskCacheIfNeeded(bool startupScan) const;

        std::mutex mQueueMutex;
        std::condition_variable mQueueCv;
        std::deque<BuildJob> mPendingJobs;
        std::vector<CompletedBuild> mCompletedBuilds;
        std::vector<std::thread> mWorkerThreads;
        bool mStopRequested = false;
        bool mWorkerStarted = false;

        mutable std::mutex mCacheDirMutex;
        mutable std::mutex mDiskPruneMutex;
        mutable std::atomic<std::uint32_t> mDiskSavesSincePrune{0u};
        mutable std::atomic<bool> mDiskStartupPruneDone{false};
        std::string mDiskCacheDir;
        bool mDiskCacheDirInitialized = false;

        // Owned strictly by main harvest thread:
        std::unordered_map<std::uint32_t, AvatarProxyRuntimeEntry> mEntries;
        std::unordered_map<std::uint64_t, int> mActiveProxyUpdatePeriods;
    };
} // namespace firedodo_d3d12_avatar_proxy
