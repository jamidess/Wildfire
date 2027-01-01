// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_animated_avatar_proxy_manager.cpp
 * @brief Round 128 (Step 2B): Async worker-thread manager & disk cache for Animated Merged 3D Avatar Proxies.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_animated_avatar_proxy_manager.h"

#include "lldir.h"
#include "llfile.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

extern bool gHeadlessClient;

namespace firedodo_d3d12_avatar_proxy
{
    AnimatedAvatarProxyManager& AnimatedAvatarProxyManager::instance() noexcept
    {
        static AnimatedAvatarProxyManager sInst;
        return sInst;
    }

    AnimatedAvatarProxyManager::~AnimatedAvatarProxyManager()
    {
        shutdown();
    }

    namespace
    {
        inline std::filesystem::path utf8ToFsPath(const std::string& utf8)
        {
            return std::filesystem::path(
                std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
        }

        inline void clearProxyLodInterpState(ProxyLodGpuUploadState& lg) noexcept
        {
            lg.prevChunkPalettes.clear();
            lg.interpStartChunkPalettes.clear();
            lg.interpTargetChunkPalettes.clear();
            lg.interpSpanFrames = 1u;
            lg.interpStepFrames = 0u;
            lg.interpActive = false;
        }
    }

    void AnimatedAvatarProxyManager::setDiskCacheDirectory(const std::string& dirPath)
    {
        std::lock_guard<std::mutex> lock(mCacheDirMutex);
        mDiskCacheDir = dirPath;
        mDiskCacheDirInitialized = true;
        if (!mDiskCacheDir.empty())
        {
            std::error_code ec;
            std::filesystem::create_directories(utf8ToFsPath(mDiskCacheDir), ec);
        }
    }

    void AnimatedAvatarProxyManager::ensureDiskCacheDirectoryInitialized()
    {
        std::lock_guard<std::mutex> lock(mCacheDirMutex);
        if (mDiskCacheDirInitialized)
        {
            return;
        }
        mDiskCacheDirInitialized = true;
        if (gHeadlessClient || !animatedAvatarProxyDiskCacheEnabled() || !gDirUtilp)
        {
            mDiskCacheDir.clear();
            return;
        }
        const std::string cacheDir = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "firedodo_avatar_proxies");
        if (!cacheDir.empty())
        {
            std::error_code ec;
            std::filesystem::create_directories(utf8ToFsPath(cacheDir), ec);
            if (!ec)
            {
                mDiskCacheDir = cacheDir;
            }
        }
    }

    std::filesystem::path AnimatedAvatarProxyManager::makeDiskCachePath(std::uint64_t geomHash) const
    {
        std::lock_guard<std::mutex> lock(mCacheDirMutex);
        if (mDiskCacheDir.empty() || geomHash == 0u)
        {
            return {};
        }
        char hex[32]{};
        std::snprintf(hex, sizeof(hex), "%016llx.fpx1", static_cast<unsigned long long>(geomHash));
        return utf8ToFsPath(mDiskCacheDir) / hex;
    }

    bool AnimatedAvatarProxyManager::tryLoadFromDiskCache(
        std::uint64_t geomHash,
        BuiltAvatarProxy& outProxy) const
    {
        const std::filesystem::path path = makeDiskCachePath(geomHash);
        if (path.empty())
        {
            return false;
        }
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f.good())
        {
            return false;
        }
        const std::streamsize sz = f.tellg();
        if (sz <= 0 || sz > 32 * 1024 * 1024)
        {
            return false;
        }
        std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
        f.seekg(0, std::ios::beg);
        f.read(reinterpret_cast<char*>(buf.data()), sz);
        if (!f.good())
        {
            return false;
        }
        const bool ok = deserializeProxyBlob(buf.data(), buf.size(), geomHash, outProxy);
        if (ok)
        {
            std::error_code ec;
            std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), ec);
        }
        return ok;
    }

    void AnimatedAvatarProxyManager::pruneDiskCacheIfNeeded(bool startupScan) const
    {
        std::string cacheDirCopy;
        {
            std::lock_guard<std::mutex> lock(mCacheDirMutex);
            cacheDirCopy = mDiskCacheDir;
        }
        if (cacheDirCopy.empty())
        {
            return;
        }
        std::unique_lock<std::mutex> pruneLock(mDiskPruneMutex, std::try_to_lock);
        if (!pruneLock.owns_lock())
        {
            return;
        }

        constexpr std::uint64_t kMaxDiskCacheBytes = 768ull * 1024ull * 1024ull;
        constexpr std::uint64_t kTargetDiskCacheBytes = 576ull * 1024ull * 1024ull;
        constexpr std::size_t   kMaxDiskCacheFiles = 2048u;
        constexpr std::size_t   kTargetDiskCacheFiles = 1536u;

        struct CacheFileEntry
        {
            std::filesystem::path path;
            std::uint64_t sizeBytes = 0u;
            std::filesystem::file_time_type mtime{};
        };

        std::vector<CacheFileEntry> entries;
        std::uint64_t totalBytes = 0u;
        std::error_code ec;
        const auto nowTp = std::filesystem::file_time_type::clock::now();
        std::filesystem::directory_iterator dirIt(utf8ToFsPath(cacheDirCopy), ec);
        const std::filesystem::directory_iterator dirEnd{};
        for (; !ec && dirIt != dirEnd; dirIt.increment(ec))
        {
            const auto& de = *dirIt;
            std::error_code stEc;
            if (!de.is_regular_file(stEc) || stEc) continue;
            const std::filesystem::path p = de.path();
            const std::string fname = p.filename().string();
            const auto mtime = de.last_write_time(stEc);
            if (fname.find(".tmp.") != std::string::npos)
            {
                if (!stEc && (nowTp - mtime) > std::chrono::minutes(5))
                {
                    std::error_code rmEc;
                    std::filesystem::remove(p, rmEc);
                }
                continue;
            }
            if (p.extension() != ".fpx1")
            {
                continue;
            }
            if (startupScan)
            {
                // Drop obsolete older-version cache blobs (e.g. pre-v9 ephemeral objLocalId keys).
                std::ifstream hdrFile(p, std::ios::binary);
                ProxyBlobHeader hdr{};
                if (!hdrFile.good() ||
                    !hdrFile.read(reinterpret_cast<char*>(&hdr), sizeof(hdr)) ||
                    hdr.magic != kProxyBlobMagic ||
                    hdr.version != kProxyBlobVersion)
                {
                    hdrFile.close();
                    std::error_code rmEc;
                    std::filesystem::remove(p, rmEc);
                    continue;
                }
            }
            const std::uint64_t sz = de.file_size(stEc);
            if (stEc) continue;
            totalBytes += sz;
            entries.push_back(CacheFileEntry{p, sz, mtime});
        }

        if (totalBytes <= kMaxDiskCacheBytes && entries.size() <= kMaxDiskCacheFiles)
        {
            return;
        }
        std::sort(
            entries.begin(),
            entries.end(),
            [](const CacheFileEntry& a, const CacheFileEntry& b) noexcept {
                return a.mtime < b.mtime;
            });
        std::size_t remainingFiles = entries.size();
        for (const auto& e : entries)
        {
            if (totalBytes <= kTargetDiskCacheBytes && remainingFiles <= kTargetDiskCacheFiles)
            {
                break;
            }
            std::error_code rmEc;
            if (std::filesystem::remove(e.path, rmEc) && !rmEc)
            {
                totalBytes = (totalBytes >= e.sizeBytes) ? (totalBytes - e.sizeBytes) : 0u;
                if (remainingFiles > 0u) --remainingFiles;
            }
        }
    }

    void AnimatedAvatarProxyManager::trySaveToDiskCache(const BuiltAvatarProxy& proxy) const
    {
        const std::filesystem::path finalPath = makeDiskCachePath(proxy.geomHash);
        if (finalPath.empty() || proxy.lods[0].vertices.empty())
        {
            return;
        }
        std::vector<std::uint8_t> blob;
        if (!serializeProxyBlob(proxy, blob) || blob.empty())
        {
            return;
        }
        std::filesystem::path tmpPath = finalPath;
        tmpPath += ".tmp.";
        tmpPath += std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id()));
        {
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            if (!out.good())
            {
                return;
            }
            out.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
            out.flush();
            if (!out.good())
            {
                std::error_code ec;
                std::filesystem::remove(tmpPath, ec);
                return;
            }
        }
        std::error_code ec;
        std::filesystem::rename(tmpPath, finalPath, ec);
        if (ec)
        {
            std::filesystem::remove(finalPath, ec);
            ec.clear();
            std::filesystem::rename(tmpPath, finalPath, ec);
            if (ec)
            {
                std::filesystem::remove(tmpPath, ec);
            }
        }
        if (!ec)
        {
            const std::uint32_t saves = mDiskSavesSincePrune.fetch_add(1u, std::memory_order_relaxed) + 1u;
            if ((saves % 16u) == 0u)
            {
                pruneDiskCacheIfNeeded(false);
            }
        }
    }

    void AnimatedAvatarProxyManager::ensureWorkerStartedLocked()
    {
        if (mWorkerStarted)
        {
            return;
        }
        mStopRequested = false;
        mWorkerStarted = true;
        const unsigned hw = std::thread::hardware_concurrency();
        const std::size_t workerCount = std::clamp<std::size_t>((hw >= 8u) ? (hw / 4u) : 2u, 2u, 4u);
        mWorkerThreads.reserve(workerCount);
        for (std::size_t wi = 0u; wi < workerCount; ++wi)
        {
            mWorkerThreads.emplace_back([this]() { workerThreadMain(); });
        }
    }

    void AnimatedAvatarProxyManager::workerThreadMain()
    {
        for (;;)
        {
            BuildJob job{};
            {
                std::unique_lock<std::mutex> lock(mQueueMutex);
                mQueueCv.wait(lock, [this]() { return mStopRequested || !mPendingJobs.empty(); });
                if (mStopRequested && mPendingJobs.empty())
                {
                    break;
                }
                if (mPendingJobs.empty())
                {
                    continue;
                }
                auto bestIt = mPendingJobs.begin();
                for (auto it = std::next(bestIt); it != mPendingJobs.end(); ++it)
                {
                    if (it->priorityScore > bestIt->priorityScore)
                    {
                        bestIt = it;
                    }
                }
                job = std::move(*bestIt);
                mPendingJobs.erase(bestIt);
            }

            auto built = std::make_shared<BuiltAvatarProxy>();
            bool fromDisk = false;
            try
            {
                if (animatedAvatarProxyDiskCacheEnabled())
                {
                    if (!mDiskStartupPruneDone.exchange(true, std::memory_order_relaxed))
                    {
                        pruneDiskCacheIfNeeded(true);
                    }
                    if (tryLoadFromDiskCache(job.geomHash, *built))
                    {
                        fromDisk = true;
                    }
                }
            }
            catch (...)
            {
                fromDisk = false;
                *built = BuiltAvatarProxy{};
            }
            if (!fromDisk)
            {
                *built = buildMergedAnimatedAvatarProxy(job.faces, job.canonicalJointWorlds);
                built->geomHash = job.geomHash;
                if (job.allowDiskCacheSave && animatedAvatarProxyDiskCacheEnabled() && !built->lods[0].vertices.empty())
                {
                    try
                    {
                        trySaveToDiskCache(*built);
                    }
                    catch (...)
                    {
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lock(mQueueMutex);
                mCompletedBuilds.push_back(CompletedBuild{
                    job.avatarLocalId,
                    job.geomHash,
                    std::move(built),
                    fromDisk});
            }
        }
    }

    AvatarProxyRuntimeEntry* AnimatedAvatarProxyManager::lookupOrCreateEntryMainThread(
        std::uint32_t avatarLocalId,
        std::uint32_t frameNum,
        bool createIfMissing)
    {
        if (avatarLocalId == 0u)
        {
            return nullptr;
        }
        auto it = mEntries.find(avatarLocalId);
        if (it == mEntries.end())
        {
            if (!createIfMissing)
            {
                return nullptr;
            }
            auto [insIt, ok] = mEntries.emplace(avatarLocalId, AvatarProxyRuntimeEntry{});
            insIt->second.avatarLocalId = avatarLocalId;
            insIt->second.lastTouchedFrame = frameNum;
            return &insIt->second;
        }
        // Round 141: frameNum == 0u is a read-only readiness probe (never pins lastTouchedFrame
        // for offscreen or live-3D avatars, so High/Medium GPU proxy spans still retire at 180f).
        if (frameNum != 0u)
        {
            it->second.lastTouchedFrame = frameNum;
        }
        return &it->second;
    }

    void AnimatedAvatarProxyManager::pollCompletedBuildsMainThread(
        std::uint32_t frameNum,
        const std::function<void(const ProxyLodGpuUploadState&)>& retireLodGpuFn)
    {
        std::vector<CompletedBuild> done;
        {
            std::lock_guard<std::mutex> lock(mQueueMutex);
            if (mCompletedBuilds.empty())
            {
                return;
            }
            done.swap(mCompletedBuilds);
        }

        auto& tel = avatarProxyTelemetry();
        for (auto& cb : done)
        {
            auto it = mEntries.find(cb.avatarLocalId);
            if (it == mEntries.end())
            {
                continue;
            }
            auto& entry = it->second;
            if (!entry.buildInFlight || entry.pendingGeomHash != cb.geomHash)
            {
                // Discard stale or canceled worker completions (e.g. A -> B -> A switch).
                continue;
            }
            entry.buildInFlight = false;
            entry.pendingGeomHash = 0u;
            if (!cb.proxy || cb.proxy->lods[0].vertices.empty())
            {
                continue;
            }
            const bool wasReady = (entry.readyProxy != nullptr);
            bool anyGpuTierUploaded = false;
            if (wasReady)
            {
                for (const auto& lg : entry.lodGpu)
                {
                    if (lg.uploaded)
                    {
                        anyGpuTierUploaded = true;
                        break;
                    }
                }
            }
            if (wasReady && anyGpuTierUploaded)
            {
                // Stage completed rebuilds without prematurely retiring live GPU LOD tiers;
                // tryHarvestOrScheduleAnimatedAvatarProxy uploads the desired tier first and
                // swaps atomically (zero blink and no multi-tier RiggedBindArena churn).
                entry.pendingReadyProxy = std::move(cb.proxy);
                entry.pendingReadyGeomHash = cb.geomHash;
                entry.pendingReadySinceFrame = frameNum;
                entry.lastTouchedFrame = frameNum;
            }
            else
            {
                entry.readyProxy = std::move(cb.proxy);
                entry.readyGeomHash = cb.geomHash;
                entry.pendingReadyProxy.reset();
                entry.pendingReadyGeomHash = 0u;
                entry.pendingReadySinceFrame = 0u;
                entry.lastTouchedFrame = frameNum;
                entry.releasedOld3DSlices = false;
                // R131/R133: Force 1:1 rebuild of cachedMatDraws, uniqueTexRefs & usedCanonicalJoints
                // against the new readyProxy->materialFaceIds and bonePalette.
                entry.cachedMatDraws.clear();
                entry.uniqueTexRefs.clear();
                entry.usedCanonicalJoints.clear();
                entry.cachedAnyMissingPrimaryTex = false;
                entry.consecutiveUnreadyMatRefreshes = 0u;
                for (auto& lg : entry.lodGpu)
                {
                    if (lg.uploaded && retireLodGpuFn)
                    {
                        retireLodGpuFn(lg);
                    }
                    lg.uploaded = false;
                    lg.arenaGeneration = 0u;
                    lg.arenaBaseVert = 0u;
                    lg.arenaFirstIdx = 0u;
                    lg.arenaVertCount = 0u;
                    lg.arenaIdxCount = 0u;
                    lg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
                    lg.persistentSkinnedVertCap = 0u;
                    lg.lastGpuSkinnedFrame = 0u;
                    lg.lastPoseHash = 0u;
                    clearProxyLodInterpState(lg);
                }
            }
            tel.proxyBuildsCompletedTotal.fetch_add(1u, std::memory_order_relaxed);
            if (cb.fromDiskCache)
            {
                tel.proxyDiskCacheHitsTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            if (wasReady)
            {
                tel.proxyGeomRebuildsTotal.fetch_add(1u, std::memory_order_relaxed);
            }
        }
    }

    bool AnimatedAvatarProxyManager::enqueueBuildMainThread(
        std::uint32_t avatarLocalId,
        std::uint64_t geomHash,
        std::vector<ProxySourceFace>&& faces,
        std::uint32_t frameNum,
        std::vector<Mat3x4> canonicalJointWorlds,
        bool allowDiskCacheSave,
        float priorityScore)
    {
        if (avatarLocalId == 0u || geomHash == 0u || faces.empty())
        {
            return false;
        }
        ensureDiskCacheDirectoryInitialized();
        auto* entry = lookupOrCreateEntryMainThread(avatarLocalId, frameNum, true);
        if (!entry)
        {
            return false;
        }
        if (entry->readyGeomHash == geomHash)
        {
            // Outfit returned to currently active geometry (e.g. A -> B -> A):
            // cancel any staged or in-flight build for B so stale B cannot overwrite A.
            entry->pendingReadyProxy.reset();
            entry->pendingReadyGeomHash = 0u;
            entry->pendingReadySinceFrame = 0u;
            if (entry->buildInFlight && entry->pendingGeomHash != geomHash)
            {
                entry->buildInFlight = false;
                entry->pendingGeomHash = 0u;
                std::lock_guard<std::mutex> lock(mQueueMutex);
                std::erase_if(mPendingJobs, [avatarLocalId](const BuildJob& j) noexcept {
                    return j.avatarLocalId == avatarLocalId;
                });
            }
            return false;
        }
        if (entry->pendingReadyGeomHash == geomHash ||
            (entry->buildInFlight && entry->pendingGeomHash == geomHash))
        {
            return false;
        }
        // Bound queue depth so sudden 80-avatar club arrivals stay responsive without memory blowup.
        // Priority-ordered queue: supersede any older queued job for the same avatar, and when full,
        // evict the lowest-priority queued job if this request has higher priority.
        {
            std::lock_guard<std::mutex> lock(mQueueMutex);
            std::erase_if(mPendingJobs, [avatarLocalId](const BuildJob& j) noexcept {
                return j.avatarLocalId == avatarLocalId;
            });
            if (mPendingJobs.size() >= 32u)
            {
                auto worstIt = mPendingJobs.begin();
                for (auto it = std::next(worstIt); it != mPendingJobs.end(); ++it)
                {
                    if (it->priorityScore < worstIt->priorityScore)
                    {
                        worstIt = it;
                    }
                }
                if (priorityScore <= worstIt->priorityScore)
                {
                    return false;
                }
                const std::uint32_t evictedAvId = worstIt->avatarLocalId;
                const std::uint64_t evictedHash = worstIt->geomHash;
                mPendingJobs.erase(worstIt);
                if (auto evIt = mEntries.find(evictedAvId);
                    evIt != mEntries.end() &&
                    evIt->second.buildInFlight &&
                    evIt->second.pendingGeomHash == evictedHash)
                {
                    evIt->second.buildInFlight = false;
                    evIt->second.pendingGeomHash = 0u;
                }
            }
            ensureWorkerStartedLocked();
            entry->pendingReadyProxy.reset();
            entry->pendingReadyGeomHash = 0u;
            entry->pendingReadySinceFrame = 0u;
            entry->buildInFlight = true;
            entry->pendingGeomHash = geomHash;
            entry->lastCaptureAttemptFrame = frameNum;
            mPendingJobs.push_back(BuildJob{
                avatarLocalId, geomHash, std::move(faces), std::move(canonicalJointWorlds),
                allowDiskCacheSave, priorityScore});
        }
        mQueueCv.notify_one();
        return true;
    }

    void AnimatedAvatarProxyManager::pruneStaleEntriesMainThread(
        std::uint32_t frameNum,
        std::uint32_t maxIdleFrames,
        const std::function<void(const ProxyLodGpuUploadState&)>& retireLodGpuFn)
    {
        std::uint32_t readyCnt = 0u;
        std::uint32_t buildCnt = 0u;
        std::uint64_t arenaBytes = 0u;
        auto clearLodGpuState = [&](ProxyLodGpuUploadState& lg) {
            if (lg.uploaded && retireLodGpuFn)
            {
                retireLodGpuFn(lg);
            }
            lg.uploaded = false;
            lg.arenaGeneration = 0u;
            lg.arenaBaseVert = 0u;
            lg.arenaFirstIdx = 0u;
            lg.arenaVertCount = 0u;
            lg.arenaIdxCount = 0u;
            lg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
            lg.persistentSkinnedVertCap = 0u;
            lg.lastGpuSkinnedFrame = 0u;
            lg.lastPoseHash = 0u;
            clearProxyLodInterpState(lg);
        };
        for (auto it = mEntries.begin(); it != mEntries.end();)
        {
            auto& e = it->second;
            if (!e.buildInFlight && frameNum > e.lastTouchedFrame &&
                (frameNum - e.lastTouchedFrame) > maxIdleFrames)
            {
                if (retireLodGpuFn)
                {
                    for (const auto& lg : e.lodGpu)
                    {
                        if (lg.uploaded)
                        {
                            retireLodGpuFn(lg);
                        }
                    }
                }
                it = mEntries.erase(it);
                continue;
            }
            // Round 136/140: Retire heavy High/Medium GPU spans of offscreen/inactive proxies after
            // 180 frames (~6s) and unused non-active High/Medium tiers after 60 frames (~2s) while
            // preserving the tiny ProxyLodTier::Low fallback tier until maxIdleFrames (900f) so
            // returning or 3D->Proxy demoting avatars NEVER vanish if RiggedBindArena is tight!
            const bool gpuEntryIdleOffscreen =
                !e.buildInFlight && frameNum > e.lastTouchedFrame &&
                (frameNum - e.lastTouchedFrame) > 180u;
            const std::size_t activeTierIdx = static_cast<std::size_t>(e.activeLodTier);
            constexpr std::size_t kLowFallbackTierIdx = kProxyLodTierCount - 1u;
            for (std::size_t ti = 0u; ti < kProxyLodTierCount; ++ti)
            {
                auto& lg = e.lodGpu[ti];
                if (!lg.uploaded) continue;
                if (ti == kLowFallbackTierIdx) continue;
                const bool staleInactiveTier =
                    (ti != activeTierIdx) &&
                    (lg.lastGpuSkinnedFrame == 0u ||
                     (frameNum > lg.lastGpuSkinnedFrame && (frameNum - lg.lastGpuSkinnedFrame) > 60u));
                if (gpuEntryIdleOffscreen || staleInactiveTier)
                {
                    clearLodGpuState(lg);
                }
            }
            if (e.pendingReadyProxy != nullptr)
            {
                bool anyStillUploaded = false;
                for (const auto& lg : e.lodGpu)
                {
                    if (lg.uploaded)
                    {
                        anyStillUploaded = true;
                        break;
                    }
                }
                if (gpuEntryIdleOffscreen || !anyStillUploaded)
                {
                    for (auto& lg : e.lodGpu)
                    {
                        clearLodGpuState(lg);
                    }
                    e.readyProxy = std::move(e.pendingReadyProxy);
                    e.readyGeomHash = e.pendingReadyGeomHash;
                    e.pendingReadyGeomHash = 0u;
                    e.pendingReadySinceFrame = 0u;
                    e.cachedMatDraws.clear();
                    e.uniqueTexRefs.clear();
                    e.usedCanonicalJoints.clear();
                    e.cachedAnyMissingPrimaryTex = false;
                    e.consecutiveUnreadyMatRefreshes = 0u;
                }
            }
            if (e.readyProxy) ++readyCnt;
            if (e.buildInFlight) ++buildCnt;
            for (const auto& lg : e.lodGpu)
            {
                if (lg.uploaded)
                {
                    arenaBytes += static_cast<std::uint64_t>(lg.arenaVertCount) *
                                  firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes() +
                                  static_cast<std::uint64_t>(lg.arenaIdxCount) * sizeof(std::uint32_t);
                }
            }
            ++it;
        }
        auto& tel = avatarProxyTelemetry();
        tel.proxiesReadyCount.store(readyCnt, std::memory_order_relaxed);
        tel.proxiesBuildingCount.store(buildCnt, std::memory_order_relaxed);
        tel.proxyArenaBytesResident.store(arenaBytes, std::memory_order_relaxed);
    }

    void AnimatedAvatarProxyManager::invalidateGpuArenaUploadsMainThread(std::uint64_t newArenaGeneration)
    {
        for (auto& kv : mEntries)
        {
            bool anyRemainingUploaded = false;
            for (auto& lg : kv.second.lodGpu)
            {
                if (lg.arenaGeneration != newArenaGeneration)
                {
                    lg.uploaded = false;
                    lg.arenaGeneration = 0u;
                    lg.arenaBaseVert = 0u;
                    lg.arenaFirstIdx = 0u;
                    lg.arenaVertCount = 0u;
                    lg.arenaIdxCount = 0u;
                    lg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
                    lg.persistentSkinnedVertCap = 0u;
                    lg.lastGpuSkinnedFrame = 0u;
                    lg.lastPoseHash = 0u;
                    clearProxyLodInterpState(lg);
                }
                else if (lg.uploaded)
                {
                    anyRemainingUploaded = true;
                }
            }
            if (!anyRemainingUploaded && kv.second.pendingReadyProxy != nullptr)
            {
                kv.second.readyProxy = std::move(kv.second.pendingReadyProxy);
                kv.second.readyGeomHash = kv.second.pendingReadyGeomHash;
                kv.second.pendingReadyGeomHash = 0u;
                kv.second.pendingReadySinceFrame = 0u;
                kv.second.cachedMatDraws.clear();
                kv.second.uniqueTexRefs.clear();
                kv.second.usedCanonicalJoints.clear();
                kv.second.cachedAnyMissingPrimaryTex = false;
                kv.second.consecutiveUnreadyMatRefreshes = 0u;
            }
        }
    }

    void AnimatedAvatarProxyManager::collectUploadedLodSpansForCompactionMainThread(
        std::uint64_t oldArenaGeneration,
        std::vector<ProxyCompactionSpan>& outSpans) const
    {
        outSpans.clear();
        if (oldArenaGeneration == 0u || mEntries.empty())
        {
            return;
        }
        std::uint32_t maxTouchedFrame = 0u;
        for (const auto& kv : mEntries)
        {
            if (kv.second.lastTouchedFrame > maxTouchedFrame)
            {
                maxTouchedFrame = kv.second.lastTouchedFrame;
            }
        }
        outSpans.reserve(mEntries.size());
        constexpr std::size_t kLowFallbackTierIdx = kProxyLodTierCount - 1u;
        for (const auto& kv : mEntries)
        {
            const auto& entry = kv.second;
            auto emitSpanIfUploaded = [&](std::size_t ti) {
                if (ti >= kProxyLodTierCount) return false;
                const auto& lg = entry.lodGpu[ti];
                if (lg.uploaded &&
                    lg.arenaGeneration == oldArenaGeneration &&
                    lg.arenaVertCount >= 3u &&
                    lg.arenaIdxCount >= 3u)
                {
                    outSpans.push_back(ProxyCompactionSpan{
                        kv.first,
                        static_cast<std::uint8_t>(ti),
                        lg.arenaBaseVert,
                        lg.arenaVertCount,
                        lg.arenaFirstIdx,
                        lg.arenaIdxCount});
                    return true;
                }
                return false;
            };
            // Round 136/140: For offscreen/in-3D proxies (>180f since last proxy touch), drop
            // heavy High/Med tiers during RiggedArenaCompact but STILL preserve their tiny Low
            // fallback tier so demoting/returning avatars never black out on compaction!
            if (maxTouchedFrame > 180u && (entry.lastTouchedFrame + 180u) < maxTouchedFrame)
            {
                (void)emitSpanIfUploaded(kLowFallbackTierIdx);
                continue;
            }
            const std::size_t ti = static_cast<std::size_t>(entry.activeLodTier);
            const bool activeEmitted = emitSpanIfUploaded(ti);
            if (ti != kLowFallbackTierIdx)
            {
                (void)emitSpanIfUploaded(kLowFallbackTierIdx);
            }
            else if (!activeEmitted)
            {
                for (std::size_t alt = 0u; alt < kProxyLodTierCount; ++alt)
                {
                    if (alt != ti && emitSpanIfUploaded(alt)) break;
                }
            }
        }
    }

    void AnimatedAvatarProxyManager::applyCompactedLodSpansMainThread(
        std::uint64_t newArenaGeneration,
        const std::vector<ProxyCompactionRemap>& remaps)
    {
        for (const auto& rm : remaps)
        {
            if (rm.tierIdx >= kProxyLodTierCount)
            {
                continue;
            }
            auto it = mEntries.find(rm.avatarLocalId);
            if (it == mEntries.end())
            {
                continue;
            }
            auto& lg = it->second.lodGpu[rm.tierIdx];
            if (!lg.uploaded)
            {
                continue;
            }
            lg.arenaBaseVert = rm.newBaseVert;
            lg.arenaFirstIdx = rm.newFirstIdx;
            lg.arenaGeneration = newArenaGeneration;
            lg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
            lg.persistentSkinnedVertCap = 0u;
            lg.lastGpuSkinnedFrame = 0u;
            lg.lastPoseHash = 0u;
            clearProxyLodInterpState(lg);
        }
        invalidateGpuArenaUploadsMainThread(newArenaGeneration);
    }

    void AnimatedAvatarProxyManager::invalidateSkinnedOutputSlotsMainThread()
    {
        for (auto& kv : mEntries)
        {
            for (auto& lg : kv.second.lodGpu)
            {
                lg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
                lg.persistentSkinnedVertCap = 0u;
                lg.lastGpuSkinnedFrame = 0u;
                lg.lastPoseHash = 0u;
                clearProxyLodInterpState(lg);
            }
        }
    }

    void AnimatedAvatarProxyManager::accumulateLiveArenaUsageMainThread(
        std::uint64_t activeArenaGeneration,
        std::uint32_t& ioLiveBindVerts,
        std::uint32_t& ioLiveBindIndices,
        std::uint32_t& ioLiveSkinnedVerts) const noexcept
    {
        for (const auto& kv : mEntries)
        {
            for (const auto& lg : kv.second.lodGpu)
            {
                if (lg.uploaded && lg.arenaGeneration == activeArenaGeneration)
                {
                    ioLiveBindVerts += lg.arenaVertCount;
                    ioLiveBindIndices += lg.arenaIdxCount;
                    if (lg.persistentSkinnedBaseVert != 0xFFFFFFFFu && lg.persistentSkinnedVertCap > 0u)
                    {
                        ioLiveSkinnedVerts += lg.persistentSkinnedVertCap;
                    }
                }
            }
        }
    }

    void AnimatedAvatarProxyManager::beginActiveProxyPeriodFrameMainThread()
    {
        mActiveProxyUpdatePeriods.clear();
    }

    void AnimatedAvatarProxyManager::noteActiveProxyPeriodMainThread(std::uint64_t uuidHash, int period)
    {
        if (uuidHash != 0u && period > 0)
        {
            mActiveProxyUpdatePeriods[uuidHash] = period;
        }
    }

    int AnimatedAvatarProxyManager::queryAnimatedProxyUpdatePeriodMainThread(std::uint64_t uuidHash) const noexcept
    {
        if (uuidHash == 0u || mActiveProxyUpdatePeriods.empty())
        {
            return 0;
        }
        const auto it = mActiveProxyUpdatePeriods.find(uuidHash);
        return (it != mActiveProxyUpdatePeriods.end()) ? it->second : 0;
    }

    void AnimatedAvatarProxyManager::shutdown()
    {
        {
            std::lock_guard<std::mutex> lock(mQueueMutex);
            mStopRequested = true;
            mPendingJobs.clear();
        }
        mQueueCv.notify_all();
        for (auto& worker : mWorkerThreads)
        {
            if (worker.joinable())
            {
                worker.join();
            }
        }
        mWorkerThreads.clear();
        {
            std::lock_guard<std::mutex> lock(mQueueMutex);
            mCompletedBuilds.clear();
            mWorkerStarted = false;
            mStopRequested = false;
        }
        mEntries.clear();
        mActiveProxyUpdatePeriods.clear();
        auto& tel = avatarProxyTelemetry();
        tel.proxiesReadyCount.store(0u, std::memory_order_relaxed);
        tel.proxiesBuildingCount.store(0u, std::memory_order_relaxed);
        tel.proxyArenaBytesResident.store(0u, std::memory_order_relaxed);
    }
} // namespace firedodo_d3d12_avatar_proxy

S32 firedodoGetAvatarD3D12AnimatedProxyUpdatePeriod(const LLUUID& avatarId) noexcept
{
    if (!firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled() || avatarId.isNull())
    {
        return 0;
    }
    std::uint64_t lo = 0u;
    std::uint64_t hi = 0u;
    std::memcpy(&lo, avatarId.mData, 8u);
    std::memcpy(&hi, avatarId.mData + 8u, 8u);
    const std::uint64_t h = (lo ^ (hi * 0x9E3779B97F4A7C15ULL));
    return static_cast<S32>(
        firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
            .queryAnimatedProxyUpdatePeriodMainThread((h != 0u) ? h : 1u));
}
