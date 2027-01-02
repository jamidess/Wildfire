// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_bcn_disk_cache.cpp
 * @brief Native D3D12 Asynchronous BCn Disk Cache Implementation (M2b)
 *
 * The same folder also has pictures as they were downloaded, see wildfire_picture_cache.h.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_seen_textures_internal.h"
#include "firedodo_d3d12_world_tex_encoder_internal.h"
#include "wildfire_cache_size.h"
#include "wildfire_picture_cache.h"
#include "hbxxh.h"
#include "llviewertexture.h"
#include "llviewercontrol.h"
#include "lldir.h"
#include "lldiskcache.h"
#include "llerror.h"
#include "llmemory.h"

#ifdef LL_USESYSTEMLIBS
#include <zlib.h>
#else
#include "zlib-ng/zlib.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace firedodo_d3d12_cutover
{
    class FiredodoD3D12DiskBcnCacheImpl
    {
    public:
        static constexpr U16 kCacheVersionV1 = 1u;
        static constexpr U16 kCacheVersion = 2u;
        static constexpr U16 kEncoderRevision = kFiredodoEffectiveBcnEncoderRevision;
        static constexpr std::size_t kReaderThreadCount = 8u;
        static constexpr std::size_t kCompressThreadCount = 3u;

        using TelemetrySnapshot = FiredodoD3D12DiskBcnCache::TelemetrySnapshot;

        static FiredodoD3D12DiskBcnCacheImpl& instance() noexcept
        {
            static FiredodoD3D12DiskBcnCacheImpl* sInst = new FiredodoD3D12DiskBcnCacheImpl();
            return *sInst;
        }

        static bool isSwitchedOffByEnvironment() noexcept
        {
            const auto off = [](const char* name) noexcept {
                const char* const value = std::getenv(name);
                return value && (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0);
            };
            return off("FIREDODO_D3D12_BCN_CACHE") || off("FIREDODO_D3D12_BCN_CACHE_DIR");
        }

        // Main-thread-only: publishes LLControlGroup values for lock-free worker reads and primes mRootDir.
        void syncMainThreadConfig() noexcept
        {
            // The folder first: the size depends on its drive while nobody has chosen one.
            if (!mRootReadyAtomic.load(std::memory_order_acquire) &&
                !mCacheDisabledAtomic.load(std::memory_order_acquire))
            {
                std::lock_guard<std::mutex> lock(mMutex);
                (void)refreshRootDirLocked(true);
            }
            const U32 chosenGb = chosenMaxCacheGb();
            const auto now = std::chrono::steady_clock::now();
            if (chosenGb != mLastChosenGb)
            {
                mLastChosenGb = chosenGb;
                mLastChosenAt = now;
            }
            if (chosenGb == mCountingGb) return;
            // A smaller size only counts when the slider has been left alone for a while, because then files go.
            const bool isSmaller = chosenGb < mCountingGb;
            if (isSmaller && now - mLastChosenAt < std::chrono::seconds(5)) return;
            mCountingGb = chosenGb;
            U32 forPicturesGb = chosenGb;
            if (wildfire_picture_cache::isTheOnlyOne())
            {
                forPicturesGb = wildfire_cache_size::forPictures(chosenGb);
                // At the start it is not there yet, and gets the same from LLAppViewer::initCache().
                if (LLDiskCache::instanceExists())
                {
                    LLDiskCache::getInstance()->setMaxSizeBytes(wildfire_cache_size::forTheRest(chosenGb) * kOneGb);
                }
            }
            mMaxCacheGb.store(forPicturesGb, std::memory_order_release);
            if (isSmaller) askForRoom();
        }

        // Main-thread-only: ensures both the size and mRootDir are initialized before worker threads read them.
        void primeMainThreadConfigIfUnset() noexcept
        {
            if (mMaxCacheGb.load(std::memory_order_acquire) == 0u)
            {
                syncMainThreadConfig();
                return;
            }
            if (!mRootReadyAtomic.load(std::memory_order_acquire) &&
                !mCacheDisabledAtomic.load(std::memory_order_acquire))
            {
                std::lock_guard<std::mutex> lock(mMutex);
                (void)refreshRootDirLocked(true);
            }
        }

        using AsyncTightWriteJob = FiredodoD3D12DiskBcnCache::AsyncTightWriteJob;

        void notifyWarmStagedCommitted() noexcept
        {
            mWarmCommitsTotal.fetch_add(1u, std::memory_order_relaxed);
        }

        void invalidateWarmHold(U64 textureKey) noexcept
        {
            if (textureKey == 0u) return;
            const std::lock_guard<std::mutex> lock(mHoldsMutex);
            mActiveWarmHolds.erase(textureKey);
        }

        void satisfyWarmHoldOnCommit(
            U64 textureKey,
            U32 fullW,
            U32 fullH,
            U32 targetW,
            U32 targetH) noexcept
        {
            mWarmCommitsTotal.fetch_add(1u, std::memory_order_relaxed);
            if (textureKey == 0u) return;
            const U32 payloadMaxDim = std::max(targetW, targetH);
            const U32 fullCapDim = (fullW > 0u && fullH > 0u)
                ? worldTextureTargetDimension(std::max(fullW, fullH))
                : 0u;
            const U32 satisfiedDim = (fullCapDim > 0u && payloadMaxDim >= fullCapDim)
                ? kDirectNativeWorldTexDim
                : payloadMaxDim;
            const std::lock_guard<std::mutex> lock(mHoldsMutex);
            const auto itHold = mActiveWarmHolds.find(textureKey);
            if (itHold != mActiveWarmHolds.end())
            {
                itHold->second.inFlight = false;
                itHold->second.failed = false;
                itHold->second.satisfiedDim = std::max(itHold->second.satisfiedDim, satisfiedDim);
                itHold->second.expiresAt = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            }
        }

        void shutdown() noexcept
        {
            std::array<std::thread, kReaderThreadCount> threadsToJoin;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mStopReaders = true;
                forgetWaitingLocked();
                if (mReadersStarted)
                {
                    for (std::size_t i = 0u; i < kReaderThreadCount; ++i)
                    {
                        threadsToJoin[i] = std::move(mReaderThreads[i]);
                    }
                    mReadersStarted = false;
                }
            }
            mReadCv.notify_all();
            mShardScanCv.notify_all();
            for (auto& t : threadsToJoin)
            {
                if (t.joinable())
                {
                    t.join();
                }
            }

            std::array<std::thread, kCompressThreadCount> compressToJoin;
            {
                std::lock_guard<std::mutex> clock(mCompressMutex);
                mStopCompressors = true;
                while (mCompressQueue.size() > 16u)
                {
                    mCompressQueuedBytes -= std::min<U64>(mCompressQueuedBytes, mCompressQueue.back().tightBytes.size());
                    mCompressQueue.pop_back();
                }
                if (mCompressorsStarted)
                {
                    for (std::size_t i = 0u; i < kCompressThreadCount; ++i)
                    {
                        compressToJoin[i] = std::move(mCompressThreads[i]);
                    }
                    mCompressorsStarted = false;
                }
            }
            mCompressCv.notify_all();
            for (auto& t : compressToJoin)
            {
                if (t.joinable())
                {
                    t.join();
                }
            }

            std::thread writerToJoin;
            {
                std::lock_guard<std::mutex> wlock(mWriteMutex);
                mStopWriter = true;
                while (mWriteQueue.size() > 16u)
                {
                    mWriteQueuedBytes -= std::min<U64>(mWriteQueuedBytes, mWriteQueue.back().bodyBlob.size());
                    mWriteQueue.pop_back();
                }
                mWriteQueueDepth.store(static_cast<U32>(mWriteQueue.size()), std::memory_order_relaxed);
                if (mWriterStarted)
                {
                    writerToJoin = std::move(mWriterThread);
                    mWriterStarted = false;
                }
            }
            mWriteCv.notify_all();
            if (writerToJoin.joinable())
            {
                writerToJoin.join();
            }
            saveSeen(true);
            flushVisitTrace(true);
            {
                std::lock_guard<std::mutex> lock(mVisitTraceMutex);
                mVisitTraceDedup.clear();
            }
            mPreviews.close();
            clearDownloadReadCache();
            {
                std::lock_guard<std::mutex> clock(mCompressMutex);
                mStopCompressors = false;
                mV1MigrationQueued.clear();
            }
            {
                std::lock_guard<std::mutex> wlock(mWriteMutex);
                mStopWriter = false;
                mWriteQueueDepth.store(0u, std::memory_order_relaxed);
            }
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mRootDir.clear();
                mCacheDisabledCached = false;
                mCacheDisabledAtomic.store(false, std::memory_order_release);
                forgetFolderLocked();
            }
        }

        void clearRuntimeHolds() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            forgetWaitingLocked();
        }

        void setPressureMaxDim(U32 maxDim) noexcept
        {
            const U32 clamped = (maxDim == 0u)
                ? kDirectNativeWorldTexDim
                : std::clamp<U32>(maxDim, 256u, kDirectNativeWorldTexDim);
            mPressureMaxDim.store(clamped, std::memory_order_relaxed);
        }

        U32 pressureMaxDim() const noexcept
        {
            return mPressureMaxDim.load(std::memory_order_relaxed);
        }

        TelemetrySnapshot snapshotTelemetry() const noexcept
        {
            TelemetrySnapshot out{};
            out.hits = mHitsTotal.load(std::memory_order_relaxed);
            out.misses = mMissesTotal.load(std::memory_order_relaxed);
            out.warmCommits = mWarmCommitsTotal.load(std::memory_order_relaxed);
            out.writes = mWritesTotal.load(std::memory_order_relaxed);
            out.corruptRejected = mCorruptRejectedTotal.load(std::memory_order_relaxed);
            out.thrownOut = mThrownOutTotal.load(std::memory_order_relaxed);
            out.comesBackBytes = mComesBackBytes.load(std::memory_order_relaxed);
            out.warmSliced = mWarmSlicedTotal.load(std::memory_order_relaxed);
            out.warmSliceSavedBytes = mWarmSliceSavedBytesTotal.load(std::memory_order_relaxed);
            out.diskReads = mDiskReadsTotal.load(std::memory_order_relaxed);
            out.diskReadTotalUs = mDiskReadTotalUs.load(std::memory_order_relaxed);
            out.diskReadMaxUs = mDiskReadMaxUs.load(std::memory_order_relaxed);
            out.downloadsRead = mDownloadsRead.load(std::memory_order_relaxed);
            out.downloadsNotThere = mDownloadsNotThere.load(std::memory_order_relaxed);
            out.downloadsWritten = mDownloadsWritten.load(std::memory_order_relaxed);
            out.writesDropped = mWritesDroppedTotal.load(std::memory_order_relaxed);
            out.writeQueuePeakJobs = mWriteQueuePeakJobs.load(std::memory_order_relaxed);
            out.writeQueuePeakBytes = mWriteQueuePeakBytes.load(std::memory_order_relaxed);
            out.compressQueuePeakJobs = mCompressQueuePeakJobs.load(std::memory_order_relaxed);
            out.compressQueuePeakBytes = mCompressQueuePeakBytes.load(std::memory_order_relaxed);
            out.downloadsSuperseded = mDownloadsSuperseded.load(std::memory_order_relaxed);
            out.downloadsThrownOutSpare = mDownloadsThrownOutSpare.load(std::memory_order_relaxed);
            out.downloadsReadWithBcn = mDownloadsReadWithBcn.load(std::memory_order_relaxed);
            out.downloadCacheHits = mDownloadCacheHits.load(std::memory_order_relaxed);
            out.bcnSuperseded = mBcnSupersededTotal.load(std::memory_order_relaxed);
            out.warm2048Reads = mWarm2048Reads.load(std::memory_order_relaxed);
            out.warm2048UsedTopMip = mWarm2048UsedTopMip.load(std::memory_order_relaxed);
            out.v2Reads = mV2ReadsTotal.load(std::memory_order_relaxed);
            out.v2Writes = mV2WritesTotal.load(std::memory_order_relaxed);
            out.v2PrefixBytesSkipped = mV2PrefixBytesSkippedTotal.load(std::memory_order_relaxed);
            out.v2Trimmed2048 = mV2Trimmed2048Total.load(std::memory_order_relaxed);
            out.v2TrimSavedBytes = mV2TrimSavedBytesTotal.load(std::memory_order_relaxed);
            out.v1Migrated = mV1MigratedTotal.load(std::memory_order_relaxed);
            out.v1MigratedSavedBytes = mV1MigratedSavedBytesTotal.load(std::memory_order_relaxed);
            out.entryCount = mEntryCount;
            out.totalBytes = mTotalCachedBytes;
            out.downloadBytes = mDownloadBytes;
            return out;
        }

        // O(1) lock-light in-memory check (0 disk syscalls): returns true if a matching cached candidate
        // is already indexed OR if the shard is still being background-scanned by worker threads.
        bool hasCachedCandidateOrShardPendingFast(
            const U8 assetUuidBytes[16],
            U32 exactW,
            U32 exactH,
            bool wantBc5Normal) noexcept
        {
            if (isZeroAssetUuid16(assetUuidBytes) || exactW < 64u || exactH < 64u)
            {
                return false;
            }
            const U8 shardByte = assetUuidBytes[0];
            const U8 missBit = wantBc5Normal ? 2u : 1u;
            if (probeNegativeMissLockFree(assetUuidBytes, shardByte, missBit))
            {
                return false;
            }
            primeMainThreadConfigIfUnset();
            // Round 9: Never block the main render thread behind background disk-cache
            // budget eviction walking ~28k entries under mMutex; safely defer to worker queue.
            std::unique_lock<std::mutex> lock(mMutex, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return true;
            }
            if (!refreshRootDirLocked(true)) return false;
            ensureReadersStartedLocked();
            if (mShardScanState[shardByte].load(std::memory_order_acquire) != 2u)
            {
                return true;
            }
            if (probeNegativeMissWordsOnly(assetUuidBytes, missBit))
            {
                return false;
            }
            DiskBcnUuidKey16 ukey{};
            std::memcpy(ukey.bytes.data(), assetUuidBytes, 16u);
            const auto it = mEntriesByUuid.find(ukey);
            if (it == mEntriesByUuid.end())
            {
                return false;
            }
            for (const auto& e : it->second)
            {
                if (e.isReadyMade(wantBc5Normal) && e.targetW == exactW && e.targetH == exactH)
                {
                    return true;
                }
            }
            return false;
        }

        // Never waits for the list of files. False as well when nobody has looked for it.
        bool knownToBeMissing(const U8 assetUuidBytes[16], U64 textureKey, bool wantBc5Normal) const noexcept
        {
            const bool wantBc5 = wantBc5Normal || firedodoBcnCacheWorldBc5TrialWantsNormal(textureKey);
            return isZeroAssetUuid16(assetUuidBytes) ||
                   mCacheDisabledAtomic.load(std::memory_order_acquire) ||
                   probeNegativeMissLockFree(assetUuidBytes, assetUuidBytes[0], wantBc5 ? 2u : 1u);
        }

        // Background-worker-only read path (NEVER called on the main thread).
        bool tryReadPayloadOnWorker(
            const U8 assetUuidBytes[16],
            U32 targetW,
            U32 targetH,
            bool wantBc5Normal,
            U64 textureKey,
            EncodedWorldTexturePayload& outPayload,
            U16* outFullW = nullptr,
            U16* outFullH = nullptr) noexcept
        {
            if (isZeroAssetUuid16(assetUuidBytes) || textureKey == 0u || targetW < 64u || targetH < 64u)
            {
                return false;
            }
            const std::shared_lock<std::shared_mutex> files(mFilesMutex);
            std::wstring rootDir;
            U64 rootGen = 0u;
            const U8 shardByte = assetUuidBytes[0];
            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (!refreshRootDirLocked(false)) return false;
                ensureReadersStartedLocked();
                rootDir = mRootDir;
                rootGen = mRootDirGeneration;
            }

            scanSingleShardOnWorker(rootDir, rootGen, shardByte);

            std::vector<std::wstring> candidates;
            DiskBcnUuidKey16 ukey{};
            std::memcpy(ukey.bytes.data(), assetUuidBytes, 16u);
            const U8 missBit = wantBc5Normal ? 2u : 1u;
            if (probeNegativeMissWordsOnly(assetUuidBytes, missBit))
            {
                mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                return false;
            }
            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (probeNegativeMissWordsOnly(assetUuidBytes, missBit))
                {
                    mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                    return false;
                }
                const bool wantBc7Material = firedodoBcnCacheWantsBc7MaterialQuality(textureKey);
                collectCandidatePathsLocked(
                    ukey, std::max(targetW, targetH), wantBc5Normal, true, targetW, targetH, 0u, candidates, wantBc7Material);
                if (candidates.empty())
                {
                    if (!hasAnySameChannelClassLocked(ukey, wantBc5Normal))
                    {
                        recordNegativeMissAtomic(assetUuidBytes, missBit);
                    }
                    mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                    return false;
                }
            }

            bool anyFileExisted = false;
            for (const auto& path : candidates)
            {
                U16 fullW = 0u, fullH = 0u;
                const ReadResult res = readAndValidateFile(path, assetUuidBytes, textureKey, outPayload, fullW, fullH);
                if (res == ReadResult::Hit)
                {
                    if (outPayload.targetW == targetW && outPayload.targetH == targetH &&
                        ((outPayload.chosenFormat == DXGI_FORMAT_BC5_UNORM) == wantBc5Normal))
                    {
                        const U16 maxDim = static_cast<U16>(std::max(outPayload.targetW, outPayload.targetH));
                        touchEntryByUuidAndPath(ukey, path, maxDim >= 2048u);
                        recordVisitTraceEvent(
                            rootDir, assetUuidBytes, outPayload.totalGpuBytes, maxDim, maxDim,
                            outPayload.chosenFormat, VisitEventKind::WorkerRead);
                        if (outFullW) *outFullW = fullW;
                        if (outFullH) *outFullH = fullH;
                        mHitsTotal.fetch_add(1u, std::memory_order_relaxed);
                        return true;
                    }
                }
                else if (res == ReadResult::Corrupt)
                {
                    anyFileExisted = true;
                }
            }
            if (!anyFileExisted)
            {
                mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            return false;
        }

        static bool packPayloadTightBuffer(
            const EncodedWorldTexturePayload& payload,
            std::vector<U8>& outTight,
            D3D12WorldTexUploadLayout& outLayout) noexcept
        {
            outLayout = computeD3D12WorldTexUploadLayout(
                payload.targetW, payload.targetH, payload.chosenFormat, payload.mipCount);
            if (outLayout.totalUploadBytes == 0u || payload.encodedBytes.size() < outLayout.totalUploadBytes)
            {
                return false;
            }
            std::size_t tightBytes = 0u;
            for (U32 mip = 0u; mip < outLayout.mipCount; ++mip)
            {
                tightBytes += static_cast<std::size_t>(outLayout.mips[mip].rowCount) * outLayout.mips[mip].rawRowBytes;
            }
            if (tightBytes == 0u || tightBytes > 32u * 1024u * 1024u)
            {
                return false;
            }
            try
            {
                outTight.resize(tightBytes);
            }
            catch (...)
            {
                return false;
            }

            std::size_t dstOff = 0u;
            for (U32 mip = 0u; mip < outLayout.mipCount; ++mip)
            {
                const auto& mipInfo = outLayout.mips[mip];
                const U8* srcSlice = payload.encodedBytes.data() + mipInfo.uploadOffset;
                for (U32 r = 0u; r < mipInfo.rowCount; ++r)
                {
                    std::memcpy(
                        outTight.data() + dstOff,
                        srcSlice + static_cast<std::size_t>(r) * mipInfo.rowPitch,
                        mipInfo.rawRowBytes);
                    dstOff += mipInfo.rawRowBytes;
                }
            }
            return dstOff == tightBytes;
        }

        bool writePayloadAtomic(
            const U8 assetUuidBytes[16],
            U16 fullWidth,
            U16 fullHeight,
            const EncodedWorldTexturePayload& payload) noexcept
        {
            if (isZeroAssetUuid16(assetUuidBytes) || fullWidth == 0u || fullHeight == 0u ||
                !isCacheableFormat(payload.chosenFormat) ||
                payload.targetW < 64u || payload.targetH < 64u ||
                payload.mipCount == 0u || payload.encodedBytes.empty())
            {
                return false;
            }
            std::wstring rootDir;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (!refreshRootDirLocked(false)) return false;
                rootDir = mRootDir;
            }

            static thread_local std::vector<U8> sTightWriteScratch;
            D3D12WorldTexUploadLayout layout{};
            if (!packPayloadTightBuffer(payload, sTightWriteScratch, layout))
            {
                return false;
            }

            return writeTightBytesAtomic(
                assetUuidBytes,
                payload.chosenFormat,
                static_cast<U16>(payload.targetW),
                static_cast<U16>(payload.targetH),
                static_cast<U16>(std::min<U32>(payload.cappedSrcExtent, 65535u)),
                fullWidth,
                fullHeight,
                static_cast<U8>(layout.mipCount),
                static_cast<U8>(
                    kFiredodoBcnMetaFlagAlphaClassKnown |
                    kFiredodoBcnMetaFlagZeroAlphaRgbPreserved |
                    kFiredodoBcnMetaFlagStrictAlphaMaskV2 |
                    (payload.hasAlphaMaskPixels ? kFiredodoBcnMetaFlagHasAlphaMaskPixels : 0u) |
                    (payload.isFullyTransparentTex ? kFiredodoBcnMetaFlagIsFullyTransparentTex : 0u) |
                    (payload.hasSemiTransparentPixels ? kFiredodoBcnMetaFlagHasSemiTransparentPixels : 0u)),
                payload.totalGpuBytes,
                sTightWriteScratch.data(),
                sTightWriteScratch.size());
        }

        bool writeTightBytesAtomic(
            const U8 assetUuidBytes[16],
            DXGI_FORMAT chosenFormat,
            U16 targetW,
            U16 targetH,
            U16 cappedSrcExtent,
            U16 fullWidth,
            U16 fullHeight,
            U8 mipCount,
            U8 metaFlags,
            U32 unpaddedGpuBytes,
            const U8* tightData,
            std::size_t tightBytes) noexcept
        {
            if (isZeroAssetUuid16(assetUuidBytes) || fullWidth == 0u || fullHeight == 0u ||
                !isCacheableFormat(chosenFormat) ||
                targetW < 64u || targetH < 64u || mipCount == 0u ||
                !tightData || tightBytes == 0u || tightBytes > 32u * 1024u * 1024u)
            {
                return false;
            }
            CompressedWriteJob cjob{};
            if (!compressToV2Blob(
                    assetUuidBytes, chosenFormat, targetW, targetH, cappedSrcExtent,
                    fullWidth, fullHeight, mipCount, metaFlags, unpaddedGpuBytes,
                    tightData, tightBytes, cjob))
            {
                return false;
            }
            return writeCompressedV2Atomic(cjob);
        }

        bool enqueueTightWriteAsync(AsyncTightWriteJob&& job) noexcept
        {
            if (isZeroAssetUuid16(job.assetUuid.data()) || job.fullWidth == 0u || job.fullHeight == 0u ||
                !isCacheableFormat(job.chosenFormat) ||
                job.targetW < 64u || job.targetH < 64u || job.mipCount == 0u ||
                job.tightBytes.empty() || job.tightBytes.size() > 32u * 1024u * 1024u)
            {
                return false;
            }
            constexpr std::size_t kMaxQueuedCompressJobs = 1024u;
            constexpr U64 kMaxQueuedCompressBytes = 256ull * 1024ull * 1024ull;
            try
            {
                std::lock_guard<std::mutex> clock(mCompressMutex);
                if (mStopCompressors || !ensureCompressorsStartedLocked())
                {
                    return false;
                }
                if (mCompressQueue.size() >= kMaxQueuedCompressJobs ||
                    (mCompressQueuedBytes + job.tightBytes.size()) > kMaxQueuedCompressBytes)
                {
                    mWritesDroppedTotal.fetch_add(1u, std::memory_order_relaxed);
                    return false;
                }
                mCompressQueuedBytes += job.tightBytes.size();
                mCompressQueue.push_back(std::move(job));
                recordPeakAtomic(mCompressQueuePeakJobs, static_cast<U64>(mCompressQueue.size()));
                recordPeakAtomic(mCompressQueuePeakBytes, mCompressQueuedBytes);
            }
            catch (...)
            {
                return false;
            }
            mCompressCv.notify_one();
            return true;
        }

        bool enqueuePayloadWriteAsync(
            const U8 assetUuidBytes[16],
            U16 fullWidth,
            U16 fullHeight,
            const EncodedWorldTexturePayload& payload) noexcept
        {
            if (isZeroAssetUuid16(assetUuidBytes) || fullWidth == 0u || fullHeight == 0u ||
                !isCacheableFormat(payload.chosenFormat) ||
                payload.targetW < 64u || payload.targetH < 64u ||
                payload.mipCount == 0u || payload.encodedBytes.empty())
            {
                return false;
            }
            AsyncTightWriteJob job{};
            std::memcpy(job.assetUuid.data(), assetUuidBytes, 16u);
            job.chosenFormat = payload.chosenFormat;
            job.targetW = static_cast<U16>(payload.targetW);
            job.targetH = static_cast<U16>(payload.targetH);
            job.cappedSrcExtent = static_cast<U16>(std::min<U32>(payload.cappedSrcExtent, 65535u));
            job.fullWidth = fullWidth;
            job.fullHeight = fullHeight;
            D3D12WorldTexUploadLayout layout{};
            if (!packPayloadTightBuffer(payload, job.tightBytes, layout))
            {
                return false;
            }
            job.mipCount = static_cast<U8>(layout.mipCount);
            job.metaFlags = static_cast<U8>(
                kFiredodoBcnMetaFlagAlphaClassKnown |
                kFiredodoBcnMetaFlagZeroAlphaRgbPreserved |
                kFiredodoBcnMetaFlagStrictAlphaMaskV2 |
                (payload.hasAlphaMaskPixels ? kFiredodoBcnMetaFlagHasAlphaMaskPixels : 0u) |
                (payload.isFullyTransparentTex ? kFiredodoBcnMetaFlagIsFullyTransparentTex : 0u) |
                (payload.hasSemiTransparentPixels ? kFiredodoBcnMetaFlagHasSemiTransparentPixels : 0u));
            job.unpaddedGpuBytes = payload.totalGpuBytes;
            return enqueueTightWriteAsync(std::move(job));
        }

        bool requestWarmLoad(
            const U8 assetUuidBytes[16],
            U64 textureKey,
            LLViewerFetchedTexture* ownerTex,
            S32 requestedGoalDim,
            bool wantBc5Normal,
            bool* outEnqueuedNewRead = nullptr) noexcept
        {
            if (outEnqueuedNewRead) *outEnqueuedNewRead = false;
            if (isZeroAssetUuid16(assetUuidBytes) || textureKey == 0u) return false;
            if (!firedodoIsNativeD3D12FullCutoverActive()) return false;

            U16 knownFullW = 0u;
            U16 knownFullH = 0u;
            if (ownerTex != nullptr)
            {
                const S32 fw = ownerTex->getFullWidth();
                const S32 fh = ownerTex->getFullHeight();
                if (fw > 0 && fh > 0)
                {
                    knownFullW = static_cast<U16>(std::min<S32>(fw, 65535));
                    knownFullH = static_cast<U16>(std::min<S32>(fh, 65535));
                    storeWorldTexAssetMeta(textureKey, assetUuidBytes, knownFullW, knownFullH, true);
                }
            }
            if (wantBc5Normal)
            {
                (void)firedodoBcnCacheEnrollWorldTexRole(textureKey, true, firedodoBcnCacheWorldBc5TrialSceneLimit());
            }
            const bool effectiveWantBc5 = wantBc5Normal || firedodoBcnCacheWorldBc5TrialWantsNormal(textureKey);
            const U32 pressureCap = mPressureMaxDim.load(std::memory_order_relaxed);
            U32 clampedGoal = (requestedGoalDim > 0)
                ? worldTextureTargetDimension(static_cast<U32>(std::clamp<S32>(
                      requestedGoalDim, 64, static_cast<S32>(kDirectNativeWorldTexDim))))
                : 64u;
            if (pressureCap < kDirectNativeWorldTexDim && clampedGoal > pressureCap)
            {
                clampedGoal = std::max<U32>(256u, pressureCap);
            }

            // Fast lock-light check via sWorldTexStagingMutex mirror (NEVER blocks on st.mutex!)
            U32 currentResidentExtent = 0u;
            {
                WorldTexStagedMirrorInfo mirrorInfo{};
                if (queryWorldTexStagedMirror(textureKey, mirrorInfo) && mirrorInfo.stagedOrResident)
                {
                    const bool curIsBc5 = (mirrorInfo.format == static_cast<U16>(DXGI_FORMAT_BC5_UNORM));
                    if (curIsBc5 == effectiveWantBc5 && mirrorInfo.srcExtent > 0u)
                    {
                        currentResidentExtent = std::max(mirrorInfo.maxDim, mirrorInfo.srcExtent);
                        U32 fullCapDim = kDirectNativeWorldTexDim;
                        if (knownFullW > 0u && knownFullH > 0u)
                        {
                            fullCapDim = worldTextureTargetDimension(std::max<U32>(knownFullW, knownFullH));
                        }
                        else if (mirrorInfo.warmFullW > 0u && mirrorInfo.warmFullH > 0u)
                        {
                            fullCapDim = worldTextureTargetDimension(
                                std::max<U32>(mirrorInfo.warmFullW, mirrorInfo.warmFullH));
                        }
                        else
                        {
                            U32 cfw = 0u, cfh = 0u;
                            if (queryDiskBcnWarmCommitInfoInternal(assetUuidBytes, &cfw, &cfh, nullptr, nullptr) &&
                                cfw > 0u && cfh > 0u)
                            {
                                fullCapDim = worldTextureTargetDimension(std::max(cfw, cfh));
                            }
                        }
                        if (currentResidentExtent >= clampedGoal || currentResidentExtent >= fullCapDim)
                        {
                            return true;
                        }
                    }
                }
            }

            const U8 shardByte = assetUuidBytes[0];
            const U8 missBit = effectiveWantBc5 ? 2u : 1u;
            if (probeNegativeMissLockFree(assetUuidBytes, shardByte, missBit))
            {
                mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                return false;
            }

            primeMainThreadConfigIfUnset();
            // Round 9.1: Never block the main render thread inside geometry harvest behind
            // background disk-cache budget sweeps holding mMutex; safely retry on next frame.
            // The caller waits a frame: told that there is no file, it would download and decode the picture.
            std::unique_lock<std::mutex> lock(mMutex, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return true;
            }
            if (!refreshRootDirLocked(true)) return false;
            ensureReadersStartedLocked();

            {
                const std::lock_guard<std::mutex> holds(mHoldsMutex);
                auto itHold = mActiveWarmHolds.find(textureKey);
                if (itHold != mActiveWarmHolds.end())
                {
                    const auto now = std::chrono::steady_clock::now();
                    auto& hold = itHold->second;
                    if (hold.failed)
                    {
                        if (now < hold.expiresAt && hold.wantBc5 == effectiveWantBc5)
                        {
                            return false;
                        }
                        mActiveWarmHolds.erase(itHold);
                    }
                    else if (hold.wantBc5 == effectiveWantBc5 &&
                             now < hold.expiresAt &&
                             (hold.inFlight
                                  ? (hold.targetGoalDim >= clampedGoal)
                                  : (currentResidentExtent > 0u && hold.satisfiedDim >= clampedGoal)))
                    {
                        return true;
                    }
                    else if (!hold.inFlight && currentResidentExtent == 0u)
                    {
                        // GPU slot was evicted while the 30s satisfied hold was still alive;
                        // drop the stale hold immediately so disk warm-load re-enqueues now.
                        mActiveWarmHolds.erase(itHold);
                    }
                }
            }

            const U8 scanState = mShardScanState[shardByte].load(std::memory_order_acquire);
            DiskBcnUuidKey16 ukey{};
            std::memcpy(ukey.bytes.data(), assetUuidBytes, 16u);

            std::vector<std::wstring> candidates;
            bool needsWorkerLookup = false;
            if (scanState == 2u)
            {
                if (probeNegativeMissWordsOnly(assetUuidBytes, missBit))
                {
                    mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                    return false;
                }
                const bool wantBc7Material = firedodoBcnCacheWantsBc7MaterialQuality(textureKey);
                collectCandidatePathsLocked(
                    ukey, clampedGoal, effectiveWantBc5, false, 0u, 0u, currentResidentExtent, candidates, wantBc7Material);
                if (candidates.empty())
                {
                    if (!hasAnySameChannelClassLocked(ukey, effectiveWantBc5))
                    {
                        recordNegativeMissAtomic(assetUuidBytes, missBit);
                        mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                    }
                    return false;
                }
            }
            else
            {
                // Shard is still being scanned asynchronously on background worker threads;
                // never touch std::filesystem::directory_iterator on the main thread!
                needsWorkerLookup = true;
            }

            WarmHoldState hold{};
            std::memcpy(hold.assetUuid.data(), assetUuidBytes, 16u);
            hold.targetGoalDim = clampedGoal;
            hold.satisfiedDim = 0u;
            hold.wantBc5 = effectiveWantBc5;
            hold.inFlight = true;
            hold.failed = false;
            hold.expiresAt = std::chrono::steady_clock::now() + std::chrono::seconds(30);

            try
            {
                {
                    const std::lock_guard<std::mutex> holds(mHoldsMutex);
                    mActiveWarmHolds[textureKey] = hold;
                }
                const auto itQueued = mQueuedReadSeqByKey.find(textureKey);
                if (itQueued != mQueuedReadSeqByKey.end() && itQueued->second >= mReadQueueHeadSeq)
                {
                    const std::size_t qIdx = static_cast<std::size_t>(itQueued->second - mReadQueueHeadSeq);
                    if (qIdx < mReadQueue.size() && mReadQueue[qIdx].textureKey == textureKey)
                    {
                        auto& existingJob = mReadQueue[qIdx];
                        existingJob.goalDim = std::max(existingJob.goalDim, clampedGoal);
                        existingJob.wantBc5 = effectiveWantBc5;
                        existingJob.needsWorkerLookup = needsWorkerLookup;
                        if (!candidates.empty())
                        {
                            existingJob.candidatePaths = std::move(candidates);
                        }
                        return true;
                    }
                }
                if (mReadQueue.size() >= 4096u)
                {
                    invalidateWarmHold(textureKey);
                    return true; // it is there, but its turn has not come
                }
                WarmReadJob job{};
                std::memcpy(job.assetUuid.data(), assetUuidBytes, 16u);
                job.textureKey = textureKey;
                job.goalDim = clampedGoal;
                job.wantBc5 = effectiveWantBc5;
                job.needsWorkerLookup = needsWorkerLookup;
                job.candidatePaths = std::move(candidates);
                const U64 qSeq = mReadQueueHeadSeq + static_cast<U64>(mReadQueue.size());
                mReadQueue.push_back(std::move(job));
                mQueuedReadSeqByKey[textureKey] = qSeq;
                if (outEnqueuedNewRead) *outEnqueuedNewRead = true;
            }
            catch (...)
            {
                invalidateWarmHold(textureKey);
                return false;
            }
            mReadCv.notify_one();
            return true;
        }

        bool shouldHoldFetch(U64 textureKey, S32 desiredDiscard, S32 fullWidth, S32 fullHeight) noexcept
        {
            if (textureKey == 0u || desiredDiscard < 0) return false;
            if (!firedodoIsNativeD3D12FullCutoverActive()) return false;

            U32 desiredDim = kDirectNativeWorldTexDim;
            if (fullWidth > 0 && fullHeight > 0)
            {
                const U32 shift = static_cast<U32>(std::min<S32>(desiredDiscard, 15));
                const U32 dw = std::max<U32>(1u, static_cast<U32>(fullWidth) >> shift);
                const U32 dh = std::max<U32>(1u, static_cast<U32>(fullHeight) >> shift);
                desiredDim = worldTextureTargetDimension(std::max(dw, dh));
            }

            const auto now = std::chrono::steady_clock::now();
            U32 satisfiedByWarmCache = 0u;
            {
                const std::lock_guard<std::mutex> lock(mHoldsMutex);
                const auto it = mActiveWarmHolds.find(textureKey);
                if (it == mActiveWarmHolds.end())
                {
                    return false;
                }
                const auto& hold = it->second;
                if (hold.failed)
                {
                    return false;
                }
                if (hold.inFlight && now < hold.expiresAt)
                {
                    return hold.targetGoalDim >= desiredDim || (fullWidth <= 0 || fullHeight <= 0);
                }
                satisfiedByWarmCache = hold.satisfiedDim;
            }

            if (satisfiedByWarmCache < desiredDim)
            {
                return false;
            }
            WorldTexStagedMirrorInfo mirrorInfo{};
            return queryWorldTexStagedMirror(textureKey, mirrorInfo) && mirrorInfo.stagedOrResident;
        }

        // From here to "private": what wildfire_picture_cache.h promises.

        // Threads look through the folder at once, so that they are done when the first picture is wanted.
        void openFolder(bool nextToAnotherViewer) noexcept
        {
            syncMainThreadConfig();
            mVisitTraceReadOnly.store(nextToAnotherViewer, std::memory_order_release);
            try
            {
                std::wstring previews;
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    if (mRootDir.empty()) return;
                    ensureReadersStartedLocked();
                    previews = mRootDir + L"\\previews.bin";
                }
                if (mPreviews.isOpen()) return;
                (void)firedodoEnsureParentDirectoryTreeW(previews);
                mPreviews.open(previews, nextToAnotherViewer);
            }
            catch (...)
            {
            }
        }

        void throwOutEverything() noexcept
        {
            try
            {
                // Whoever is reading or writing a file gets to the end of it first.
                const std::unique_lock<std::shared_mutex> files(mFilesMutex);
                mPreviews.close();
                clearDownloadReadCache();
                {
                    std::lock_guard<std::mutex> clock(mCompressMutex);
                    mCompressQueue.clear();
                    mCompressQueuedBytes = 0u;
                    mV1MigrationQueued.clear();
                }
                {
                    std::lock_guard<std::mutex> wlock(mWriteMutex);
                    mWriteQueue.clear();
                    mWriteQueuedBytes = 0u;
                    mWriteQueueDepth.store(0u, std::memory_order_relaxed);
                }
                {
                    std::lock_guard<std::mutex> lock(mSeenMutex);
                    mSeen.clear();
                    mSeenRoot.clear();
                    mSeenChanged = false;
                }
                {
                    std::lock_guard<std::mutex> lock(mVisitTraceMutex);
                    mVisitTracePending.clear();
                    mVisitTraceDedup.clear();
                    mVisitTraceRoot.clear();
                }
                std::wstring rootDir;
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    (void)refreshRootDirLocked(true);
                    rootDir = std::exchange(mRootDir, {});
                    forgetFolderLocked();
                }
                if (rootDir.empty()) return;

                // A hundred thousand files take minutes to delete. Out of the way here, and startCachePurge() deletes them.
                namespace fs = std::filesystem;
                std::error_code ignored;
                const fs::path away(firedodoToExtendedWin32PathW(utf8ToWide(
                    gDirUtilp->getExpandedFilename(LL_PATH_CACHE, LLUUID::generateNewID().asString() + ".old_texturecache"))));
                fs::create_directory(away, ignored);
                std::vector<fs::path> all;
                for (fs::directory_iterator it(rootDir, ignored), end; it != end; it.increment(ignored)) all.push_back(it->path());
                for (const fs::path& one : all)
                {
                    std::error_code failed;
                    fs::rename(one, away / one.filename(), failed);
                    if (failed) fs::remove_all(one, ignored); // another program has something in it open
                }
                LL_INFOS("Firedodo") << "[D3D12BcnDiskCache] everything thrown out" << LL_ENDL;
            }
            catch (...)
            {
            }
        }

        wildfire_picture_cache::Download readDownload(const U8 assetUuidBytes[16], S32 offset, S32 bytes) noexcept
        {
            wildfire_picture_cache::Download out;
            try
            {
                if (isZeroAssetUuid16(assetUuidBytes) || offset < 0 || bytes <= 0) return out;
                const DiskBcnUuidKey16 ukey = keyOf(assetUuidBytes);
                if (tryServeDownloadFromReadCache(ukey, offset, bytes, out))
                {
                    mDownloadsRead.fetch_add(1u, std::memory_order_relaxed);
                    mDownloadCacheHits.fetch_add(1u, std::memory_order_relaxed);
                    return out;
                }
                const std::shared_lock<std::shared_mutex> files(mFilesMutex);
                std::wstring rootDir;
                if (!lookThroughShardOf(ukey, rootDir)) return out;
                std::wstring path;
                bool hasReadyMadeBcn = false;
                U16 downloadDim = 0u;
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    if (const CacheIndexEntry* const there = downloadLocked(ukey))
                    {
                        path = there->filePath;
                        downloadDim = std::max(there->targetW, there->targetH);
                    }
                    const auto itAny = mEntriesByUuid.find(ukey);
                    if (itAny != mEntriesByUuid.end())
                    {
                        hasReadyMadeBcn = std::any_of(
                            itAny->second.begin(), itAny->second.end(),
                            [](const CacheIndexEntry& e) noexcept { return !e.isDownload(); });
                    }
                }
                const std::vector<U8> file = path.empty() ? std::vector<U8>{} : readWholeFile(path);
                DownloadHeader header;
                header.magic = 0u;
                if (file.size() > sizeof(header)) std::memcpy(&header, file.data(), sizeof(header));
                const U8* const data = file.size() > sizeof(header) ? file.data() + sizeof(header) : nullptr;
                if (header.magic != DownloadHeader::kMagic || header.assetUuid != ukey.bytes ||
                    header.bytes != file.size() - sizeof(header) || header.hash64 != header.hashWith(data))
                {
                    mDownloadsNotThere.fetch_add(1u, std::memory_order_relaxed);
                    if (path.empty()) return out;
                    // Out of the list as well when it could not be opened, or it would never be written again.
                    removeEntryByUuidAndPath(assetUuidBytes, path);
                    if (!file.empty())
                    {
                        (void)firedodoDeleteFileExtendedW(path);
                        mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                        LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=badDownload" << LL_ENDL;
                    }
                    return out;
                }
                touchEntryByUuidAndPath(ukey, path);
                mDownloadsRead.fetch_add(1u, std::memory_order_relaxed);
                if (hasReadyMadeBcn)
                {
                    mDownloadsReadWithBcn.fetch_add(1u, std::memory_order_relaxed);
                }
                recordVisitTraceEvent(
                    rootDir, assetUuidBytes, static_cast<U32>(std::min<std::size_t>(file.size(), 0xFFFFFFFFu)),
                    downloadDim, 0u, DXGI_FORMAT_UNKNOWN, VisitEventKind::J2cRead);
                out.pictureBytes = static_cast<S32>(header.pictureBytes);
                const S32 thisMany = std::min(bytes, static_cast<S32>(header.bytes) - offset);
                if (thisMany > 0) out.data = static_cast<U8*>(ll_aligned_malloc_16(static_cast<size_t>(thisMany)));
                if (out.data)
                {
                    std::memcpy(out.data, data + offset, static_cast<std::size_t>(thisMany));
                    out.bytes = thisMany;
                }
                // Case A: Firestorm's LLTextureFetch reads offset=0,600B for the J2C header and immediately
                // reads offset=600,rest; hold that verified payload briefly in RAM to avoid reading & hashing twice.
                // Case B: For partial downloads (header.bytes < header.pictureBytes), LLTextureFetchWorker's
                // CACHE_POST issues a second cache read at offset=header.bytes (which always returns 0 bytes);
                // hold a 0-byte EOF sentinel so that follow-up probe completes in RAM with zero disk I/O.
                if (offset == 0 && bytes < static_cast<S32>(header.bytes) && header.bytes <= 2u * 1024u * 1024u)
                {
                    rememberDownloadInReadCache(ukey, header.pictureBytes, header.bytes, data, header.bytes);
                }
                else if (header.bytes < header.pictureBytes)
                {
                    rememberDownloadInReadCache(ukey, header.pictureBytes, header.bytes, nullptr, 0u);
                }
            }
            catch (...)
            {
            }
            return out;
        }

        bool writeDownload(
            const U8 assetUuidBytes[16], S32 width, S32 height, const U8* data, S32 bytes, S32 pictureBytes) noexcept
        {
            if (isZeroAssetUuid16(assetUuidBytes) || !data || bytes <= 0 || bytes > kLargestDownload ||
                width < 1 || height < 1 || width > 0xFFFF || height > 0xFFFF)
            {
                return false;
            }
            try
            {
                const DiskBcnUuidKey16 ukey = keyOf(assetUuidBytes);
                eraseDownloadFromReadCache(ukey);
                const std::shared_lock<std::shared_mutex> files(mFilesMutex);
                std::wstring rootDir;
                if (!lookThroughShardOf(ukey, rootDir)) return false;
                const U64 diskBytes = sizeof(DownloadHeader) + static_cast<U64>(bytes);
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    const CacheIndexEntry* const there = downloadLocked(ukey);
                    if (there && there->diskBytes > diskBytes) return true; // that one has all of this and more
                }
                DownloadHeader header;
                header.assetUuid = ukey.bytes;
                header.bytes = static_cast<U32>(bytes);
                header.pictureBytes = static_cast<U32>(std::max(pictureBytes, bytes));
                header.hash64 = header.hashWith(data);
                const std::wstring path = firedodoToExtendedWin32PathW(buildShardFilePath(
                    rootDir, assetUuidBytes, DXGI_FORMAT_UNKNOWN, static_cast<U32>(width), static_cast<U32>(height)));
                if (!firedodoAtomicWriteBytesExtendedW(
                        path, &header, sizeof(header), data, static_cast<std::size_t>(bytes), mTempFileSeq))
                {
                    return false;
                }
                const auto shorter = takeFromList(ukey, [&path](const CacheIndexEntry& e) noexcept {
                    return e.isDownload() && e.filePath != path;
                });
                if (!shorter.empty())
                {
                    mDownloadsSuperseded.fetch_add(shorter.size(), std::memory_order_relaxed);
                }
                for (const auto& old : shorter) (void)firedodoDeleteFileExtendedW(old);
                recordWritten(
                    rootDir, assetUuidBytes, DXGI_FORMAT_UNKNOWN, static_cast<U16>(width), static_cast<U16>(height), path, diskBytes);
                recordVisitTraceEvent(
                    rootDir, assetUuidBytes, static_cast<U32>(std::min<U64>(diskBytes, 0xFFFFFFFFull)),
                    static_cast<U16>(std::max(width, height)), 0u, DXGI_FORMAT_UNKNOWN, VisitEventKind::J2cWrite);
                mDownloadsWritten.fetch_add(1u, std::memory_order_relaxed);
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        // Also what is still to be read or written of it. On the main thread too: a picture has a few files at most.
        void forget(const U8 assetUuidBytes[16]) noexcept
        {
            if (isZeroAssetUuid16(assetUuidBytes)) return;
            try
            {
                const DiskBcnUuidKey16 ukey = keyOf(assetUuidBytes);
                eraseDownloadFromReadCache(ukey);
                const std::shared_lock<std::shared_mutex> files(mFilesMutex);
                {
                    std::lock_guard<std::mutex> clock(mCompressMutex);
                    std::erase_if(mCompressQueue, [&](const AsyncTightWriteJob& job) noexcept {
                        if (job.assetUuid != ukey.bytes) return false;
                        mCompressQueuedBytes -= std::min<U64>(mCompressQueuedBytes, job.tightBytes.size());
                        return true;
                    });
                }
                {
                    std::lock_guard<std::mutex> wlock(mWriteMutex);
                    std::erase_if(mWriteQueue, [&](const CompressedWriteJob& job) noexcept {
                        if (std::memcmp(job.hdr.assetUuid, ukey.bytes.data(), 16u) != 0) return false;
                        mWriteQueuedBytes -= std::min<U64>(mWriteQueuedBytes, job.bodyBlob.size());
                        return true;
                    });
                }
                std::wstring rootDir;
                if (lookThroughShardOf(ukey, rootDir))
                {
                    const auto paths = takeFromList(ukey, [](const CacheIndexEntry&) noexcept { return true; });
                    for (const auto& path : paths) (void)firedodoDeleteFileExtendedW(path);
                }
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    for (auto& job : mReadQueue)
                    {
                        if (job.assetUuid == ukey.bytes) job.candidatePaths.clear(); // it is looked up again, and not found
                    }
                    const std::lock_guard<std::mutex> holds(mHoldsMutex);
                    std::erase_if(mActiveWarmHolds, [&](const auto& hold) noexcept { return hold.second.assetUuid == ukey.bytes; });
                }
                mPreviews.forget(ukey.bytes);
                forgetDiskBcnWarmCommitInfo(assetUuidBytes);
            }
            catch (...)
            {
            }
        }

        WildfireTexturePreviews& previews() noexcept { return mPreviews; }

        wildfire_picture_cache::Usage usage() const noexcept
        {
            wildfire_picture_cache::Usage out;
            out.mostBytes = mMaxCacheGb.load(std::memory_order_relaxed) * wildfire_cache_size::kOneGb;
            out.bytes = mTotalCachedBytes;
            out.files = static_cast<U32>(mEntryCount);
            return out;
        }

    private:
        enum class ReadResult : U8
        {
            Missing = 0u,
            Hit = 1u,
            Corrupt = 2u
        };

        struct CacheIndexEntry
        {
            std::array<U8, 16> assetUuid{};
            U16 dxgiFormat = 0u; // 0 is a picture as it was downloaded
            U16 targetW = 0u;
            U16 targetH = 0u;
            std::wstring filePath;
            U64 diskBytes = 0u;
            U64 sessionLruTick = 0u;
            U64 diskWriteTime = 0u;
            U8 formatVersion = 0u; // 0 = unknown, 1 = legacy v1, 2 = v2
            bool topMipUsedThisSession = false;

            bool isDownload() const noexcept { return dxgiFormat == static_cast<U16>(DXGI_FORMAT_UNKNOWN); }
            // For the graphics card, as a normal map or as any other picture.
            bool isReadyMade(bool normalMap) const noexcept
            {
                return !isDownload() && (dxgiFormat == static_cast<U16>(DXGI_FORMAT_BC5_UNORM)) == normalMap;
            }
        };

        // Stands in front of a picture as it was downloaded. It is as long as the header of the other files, and with it
        // no other program opens the file as a picture.
        struct DownloadHeader
        {
            static constexpr U64 kMagic = 0x3130544349504657ULL; // "WFPICT01"
            U64 magic = kMagic;
            std::array<U8, 16> assetUuid{};
            U32 bytes = 0u;
            U32 pictureBytes = 0u;
            std::array<U8, 24> reserved{};
            U64 hash64 = 0u; // of the header before it and the data

            U64 hashWith(const U8* data) const
            {
                HBXXH64 hash(this, offsetof(DownloadHeader, hash64), false);
                hash.update(data, bytes);
                return hash.digest();
            }
        };
        static_assert(sizeof(DownloadHeader) == sizeof(D3D12BcnCacheHeader));
        static constexpr U32 kDownloadRevision = 1u;

        struct CompressedWriteJob
        {
            D3D12BcnCacheHeader hdr{};
            std::vector<U8> bodyBlob; // [mipTable | compressed mips (smallest first)]
            bool isV1Migration = false;
            U64 v1OriginalDiskBytes = 0u;
        };

        struct ThreadLocalDeflater
        {
            z_stream zs{};
            int level = -1;
            bool ready = false;
            ~ThreadLocalDeflater() noexcept
            {
                if (ready) (void)::deflateEnd(&zs);
            }
            bool ensure(int wantedLevel) noexcept
            {
                if (ready && level == wantedLevel)
                {
                    return ::deflateReset(&zs) == Z_OK;
                }
                if (ready)
                {
                    (void)::deflateEnd(&zs);
                    ready = false;
                }
                std::memset(&zs, 0, sizeof(zs));
                if (::deflateInit2(&zs, wantedLevel, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
                {
                    return false;
                }
                level = wantedLevel;
                ready = true;
                return true;
            }
        };

        struct ThreadLocalInflater
        {
            z_stream zs{};
            bool ready = false;
            ~ThreadLocalInflater() noexcept
            {
                if (ready) (void)::inflateEnd(&zs);
            }
            bool ensure() noexcept
            {
                if (ready)
                {
                    return ::inflateReset(&zs) == Z_OK;
                }
                std::memset(&zs, 0, sizeof(zs));
                if (::inflateInit2(&zs, -15) != Z_OK)
                {
                    return false;
                }
                ready = true;
                return true;
            }
        };

        static int v2ZlibLevel() noexcept
        {
            static const int sLevel = []() noexcept -> int {
                const char* raw = std::getenv("FIREDODO_D3D12_BCN_ZLIB_LEVEL");
                if (raw && *raw)
                {
                    const long v = std::strtol(raw, nullptr, 10);
                    if (v >= 0 && v <= 9) return static_cast<int>(v);
                }
                // Level 2 is the measured Pareto knee on real BCn cache files (~49.3% size at ~99 MiB/s/core).
                return 2;
            }();
            return sLevel;
        }

        static U64 computeV2HeaderHash64(
            const D3D12BcnCacheHeader& hdr,
            const D3D12BcnV2MipDesc* mipTable,
            std::size_t mipTableBytes) noexcept
        {
            HBXXH64 hash(&hdr, offsetof(D3D12BcnCacheHeader, hash64), false);
            if (mipTable && mipTableBytes > 0u)
            {
                hash.update(mipTable, mipTableBytes);
            }
            const U64 h = hash.digest();
            return h != 0u ? h : 1u;
        }

        static bool compressToV2Blob(
            const U8 assetUuidBytes[16],
            DXGI_FORMAT chosenFormat,
            U16 targetW,
            U16 targetH,
            U16 cappedSrcExtent,
            U16 fullWidth,
            U16 fullHeight,
            U8 mipCount,
            U8 metaFlags,
            U32 unpaddedGpuBytes,
            const U8* tightData,
            std::size_t tightBytes,
            CompressedWriteJob& outJob) noexcept
        {
            try
            {
                const D3D12WorldTexUploadLayout layout = computeD3D12WorldTexUploadLayout(
                    targetW, targetH, chosenFormat, mipCount);
                if (layout.mipCount != mipCount || layout.mipCount == 0u ||
                    layout.mipCount > kDirectNativeWorldTexMipCapacity)
                {
                    return false;
                }

                std::array<std::size_t, kDirectNativeWorldTexMipCapacity> mipOff{};
                std::array<U32, kDirectNativeWorldTexMipCapacity> mipRawBytes{};
                std::size_t totalExpected = 0u;
                for (U32 m = 0u; m < layout.mipCount; ++m)
                {
                    mipOff[m] = totalExpected;
                    const std::size_t mb =
                        static_cast<std::size_t>(layout.mips[m].rowCount) * layout.mips[m].rawRowBytes;
                    if (mb == 0u || mb > kFiredodoBcnV2MipRawBytesMask) return false;
                    mipRawBytes[m] = static_cast<U32>(mb);
                    totalExpected += mb;
                }
                if (totalExpected != tightBytes)
                {
                    return false;
                }

                const std::size_t mipTableBytes = static_cast<std::size_t>(mipCount) * sizeof(D3D12BcnV2MipDesc);
                outJob.bodyBlob.clear();
                outJob.bodyBlob.reserve(mipTableBytes + tightBytes / 2u + 4096u);
                outJob.bodyBlob.resize(mipTableBytes, 0u);

                std::array<D3D12BcnV2MipDesc, kDirectNativeWorldTexMipCapacity> descs{};
                static thread_local ThreadLocalDeflater sDeflater;
                static thread_local std::vector<U8> sCompScratch;
                const int level = v2ZlibLevel();

                U64 totalStoredMipBytes = 0u;
                // Store smallest mip first (diskIdx = 0 -> logicalMip = mipCount - 1) so partial mip reads are prefix reads.
                for (U32 diskIdx = 0u; diskIdx < layout.mipCount; ++diskIdx)
                {
                    const U32 logicalMip = (layout.mipCount - 1u) - diskIdx;
                    const U8* srcPtr = tightData + mipOff[logicalMip];
                    const U32 rawLen = mipRawBytes[logicalMip];

                    D3D12BcnV2MipDesc desc{};
                    desc.rawHash64 = HBXXH64::digest(srcPtr, rawLen);

                    bool storedCompressed = false;
                    if (level > 0 && rawLen >= 128u && sDeflater.ensure(level))
                    {
                        const uLong bound = ::deflateBound(&sDeflater.zs, static_cast<uLong>(rawLen));
                        if (sCompScratch.size() < bound)
                        {
                            sCompScratch.resize(bound);
                        }
                        sDeflater.zs.next_in = const_cast<Bytef*>(srcPtr);
                        sDeflater.zs.avail_in = static_cast<uInt>(rawLen);
                        sDeflater.zs.next_out = sCompScratch.data();
                        sDeflater.zs.avail_out = static_cast<uInt>(sCompScratch.size());
                        const int rc = ::deflate(&sDeflater.zs, Z_FINISH);
                        const std::size_t compLen = static_cast<std::size_t>(sDeflater.zs.total_out);
                        if (rc == Z_STREAM_END && compLen > 0u && compLen < rawLen)
                        {
                            desc.storedBytes = static_cast<U32>(compLen);
                            desc.flagsAndRaw = rawLen | kFiredodoBcnV2MipCompressedBit;
                            outJob.bodyBlob.insert(
                                outJob.bodyBlob.end(), sCompScratch.data(), sCompScratch.data() + compLen);
                            storedCompressed = true;
                        }
                    }
                    if (!storedCompressed)
                    {
                        desc.storedBytes = rawLen;
                        desc.flagsAndRaw = rawLen;
                        outJob.bodyBlob.insert(outJob.bodyBlob.end(), srcPtr, srcPtr + rawLen);
                    }
                    descs[diskIdx] = desc;
                    totalStoredMipBytes += desc.storedBytes;
                }

                if (totalStoredMipBytes == 0u || totalStoredMipBytes > 32u * 1024u * 1024u)
                {
                    return false;
                }
                std::memcpy(outJob.bodyBlob.data(), descs.data(), mipTableBytes);

                D3D12BcnCacheHeader hdr{};
                hdr.version = kCacheVersion;
                std::memcpy(hdr.assetUuid, assetUuidBytes, 16u);
                hdr.dxgiFormat = static_cast<U16>(chosenFormat);
                hdr.targetW = targetW;
                hdr.targetH = targetH;
                hdr.cappedSrcExtent = cappedSrcExtent;
                hdr.fullWidth = fullWidth;
                hdr.fullHeight = fullHeight;
                hdr.mipCount = mipCount;
                hdr.metaFlags = metaFlags;
                hdr.reserved0 = kFiredodoBcnV2FlagSmallestFirst | kFiredodoBcnV2FlagRawDeflate;
                hdr.unpaddedGpuBytes = unpaddedGpuBytes;
                hdr.tightPayloadBytes = static_cast<U32>(totalStoredMipBytes);
                hdr.reserved1 = static_cast<U32>(mipTableBytes);
                hdr.hash64 = computeV2HeaderHash64(hdr, descs.data(), mipTableBytes);
                outJob.hdr = hdr;
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        static bool v1MigrationEnabledByEnv() noexcept
        {
            static const bool sEnabled = []() noexcept -> bool {
                const char* raw = std::getenv("FIREDODO_D3D12_BCN_MIGRATE_V1");
                if (!raw || !*raw) return true;
                return !(raw[0] == '0' && raw[1] == '\0');
            }();
            return sEnabled;
        }

        // Low-priority opportunistic v1 -> v2 repack on read: only queues when the 3 BELOW_NORMAL
        // compressor threads and the writer thread are nearly idle so live club workloads are unaffected.
        void tryEnqueueV1MigrationAsync(
            const std::wstring& extPath,
            const D3D12BcnCacheHeader& hdr,
            DXGI_FORMAT fmt,
            U32 totalGpuBytes,
            const U8* tightPtr,
            std::size_t tightLen,
            U64 fileSize) noexcept
        {
            if (!v1MigrationEnabledByEnv() ||
                mVisitTraceReadOnly.load(std::memory_order_relaxed) ||
                v2ZlibLevel() <= 0 ||
                !tightPtr || tightLen < 4096u || tightLen > 32u * 1024u * 1024u)
            {
                return;
            }
            if (mWriteQueueDepth.load(std::memory_order_relaxed) >= 8u)
            {
                return;
            }
            constexpr std::size_t kMaxIdleCompressJobs = 4u;
            constexpr U64 kMaxIdleCompressBytes = 16ull * 1024ull * 1024ull;
            constexpr std::size_t kMaxMigrationDedupEntries = 65536u;
            try
            {
                const U64 pathHash = HBXXH64::digest(extPath.data(), extPath.size() * sizeof(wchar_t));
                {
                    std::lock_guard<std::mutex> clock(mCompressMutex);
                    if (mStopCompressors || !ensureCompressorsStartedLocked()) return;
                    if (mCompressQueue.size() >= kMaxIdleCompressJobs ||
                        mCompressQueuedBytes >= kMaxIdleCompressBytes)
                    {
                        return;
                    }
                    if (mV1MigrationQueued.size() >= kMaxMigrationDedupEntries ||
                        !mV1MigrationQueued.insert(pathHash).second)
                    {
                        return;
                    }
                    AsyncTightWriteJob job{};
                    std::memcpy(job.assetUuid.data(), hdr.assetUuid, 16u);
                    job.chosenFormat = fmt;
                    job.targetW = hdr.targetW;
                    job.targetH = hdr.targetH;
                    job.cappedSrcExtent = hdr.cappedSrcExtent;
                    job.fullWidth = hdr.fullWidth;
                    job.fullHeight = hdr.fullHeight;
                    job.mipCount = hdr.mipCount;
                    job.metaFlags = hdr.metaFlags;
                    job.isV1Migration = true;
                    job.unpaddedGpuBytes = totalGpuBytes;
                    job.v1OriginalDiskBytes = fileSize;
                    job.tightBytes.assign(tightPtr, tightPtr + tightLen);
                    mCompressQueuedBytes += job.tightBytes.size();
                    mCompressQueue.push_back(std::move(job));
                    recordPeakAtomic(mCompressQueuePeakJobs, static_cast<U64>(mCompressQueue.size()));
                    recordPeakAtomic(mCompressQueuePeakBytes, mCompressQueuedBytes);
                }
                mCompressCv.notify_one();
            }
            catch (...)
            {
            }
        }

        bool writeCompressedV2Atomic(const CompressedWriteJob& cjob) noexcept
        {
            const auto& hdr = cjob.hdr;
            const DXGI_FORMAT chosenFormat = static_cast<DXGI_FORMAT>(hdr.dxgiFormat);
            if (isZeroAssetUuid16(hdr.assetUuid) || hdr.fullWidth == 0u || hdr.fullHeight == 0u ||
                !isCacheableFormat(chosenFormat) || cjob.bodyBlob.empty())
            {
                return false;
            }
            const std::shared_lock<std::shared_mutex> files(mFilesMutex);
            std::wstring rootDir;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (!refreshRootDirLocked(false)) return false;
                rootDir = mRootDir;
            }

            std::wstring finalPath;
            try
            {
                finalPath = buildShardFilePath(rootDir, hdr.assetUuid, chosenFormat, hdr.targetW, hdr.targetH);
            }
            catch (...)
            {
                return false;
            }
            const std::wstring extFinal = firedodoToExtendedWin32PathW(finalPath);
            if (extFinal.empty()) return false;

            if (cjob.isV1Migration)
            {
                const DiskBcnUuidKey16 ukey = keyOf(hdr.assetUuid);
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    const auto it = mEntriesByUuid.find(ukey);
                    if (it == mEntriesByUuid.end()) return false;
                    const bool stillIndexed = std::any_of(
                        it->second.begin(), it->second.end(),
                        [&](const CacheIndexEntry& e) noexcept {
                            return (e.filePath == extFinal || e.filePath == finalPath) &&
                                   e.formatVersion != static_cast<U8>(kCacheVersion);
                        });
                    if (!stillIndexed) return false;
                }
                if (!firedodoAtomicWriteBytesExtendedW(
                        finalPath, &hdr, sizeof(hdr), cjob.bodyBlob.data(), cjob.bodyBlob.size(), mTempFileSeq))
                {
                    return false;
                }
                FILETIME nowFt{};
                ::GetSystemTimeAsFileTime(&nowFt);
                const U64 nowDiskWriteTime =
                    (static_cast<U64>(nowFt.dwHighDateTime) << 32u) |
                    static_cast<U64>(nowFt.dwLowDateTime);
                const U64 diskBytes = static_cast<U64>(sizeof(hdr)) + static_cast<U64>(cjob.bodyBlob.size());
                bool committed = false;
                U64 savedBytes = 0u;
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    const auto it = mEntriesByUuid.find(ukey);
                    if (it != mEntriesByUuid.end())
                    {
                        for (auto& e : it->second)
                        {
                            if (e.filePath == extFinal || e.filePath == finalPath)
                            {
                                const U64 prevBytes = e.diskBytes;
                                discountLocked(e);
                                e.diskBytes = diskBytes;
                                e.diskWriteTime = nowDiskWriteTime;
                                e.formatVersion = static_cast<U8>(kCacheVersion);
                                countLocked(e);
                                savedBytes = (prevBytes > diskBytes) ? (prevBytes - diskBytes) : 0u;
                                committed = true;
                                break;
                            }
                        }
                    }
                }
                if (!committed)
                {
                    (void)firedodoDeleteFileExtendedW(extFinal);
                    return false;
                }
                mV1MigratedTotal.fetch_add(1u, std::memory_order_relaxed);
                mV1MigratedSavedBytesTotal.fetch_add(savedBytes, std::memory_order_relaxed);
                return true;
            }

            if (!firedodoAtomicWriteBytesExtendedW(
                    finalPath, &hdr, sizeof(hdr), cjob.bodyBlob.data(), cjob.bodyBlob.size(), mTempFileSeq))
            {
                return false;
            }

            const U64 diskBytes = static_cast<U64>(sizeof(hdr)) + static_cast<U64>(cjob.bodyBlob.size());
            recordWritten(
                rootDir, hdr.assetUuid, chosenFormat, hdr.targetW, hdr.targetH, extFinal, diskBytes,
                static_cast<U8>(kCacheVersion));

            // In v2, smallest mips are a prefix of the larger file; immediately retire strictly smaller >=256
            // BCn files of the same (uuid, format) so progressive upgrades do not leave redundant files behind.
            const U16 writtenMaxDim = std::max(hdr.targetW, hdr.targetH);
            if (writtenMaxDim >= 512u)
            {
                const DiskBcnUuidKey16 ukey = keyOf(hdr.assetUuid);
                const U16 fmtU16 = hdr.dxgiFormat;
                const auto smallerBcn = takeFromList(ukey, [&](const CacheIndexEntry& e) noexcept {
                    if (e.isDownload() || e.dxgiFormat != fmtU16 || e.filePath == extFinal) return false;
                    const U16 d = std::max(e.targetW, e.targetH);
                    return d >= 256u && d < writtenMaxDim;
                });
                if (!smallerBcn.empty())
                {
                    mBcnSupersededTotal.fetch_add(smallerBcn.size(), std::memory_order_relaxed);
                    for (const auto& oldPath : smallerBcn) (void)firedodoDeleteFileExtendedW(oldPath);
                }
            }

            recordVisitTraceEvent(
                rootDir, hdr.assetUuid, static_cast<U32>(std::min<U64>(diskBytes, 0xFFFFFFFFull)),
                writtenMaxDim, 0u, chosenFormat, VisitEventKind::BcnWrite);
            recordDiskBcnWarmCommitInfo(
                hdr.assetUuid,
                hdr.fullWidth,
                hdr.fullHeight,
                hdr.targetW,
                hdr.targetH,
                chosenFormat,
                (hdr.metaFlags & kFiredodoBcnMetaFlagHasAlphaMaskPixels) != 0u,
                (hdr.metaFlags & (kFiredodoBcnMetaFlagHasSemiTransparentPixels |
                                  kFiredodoBcnMetaFlagHasAlphaMaskPixels |
                                  kFiredodoBcnMetaFlagIsFullyTransparentTex)) != 0u);
            mWritesTotal.fetch_add(1u, std::memory_order_relaxed);
            mV2WritesTotal.fetch_add(1u, std::memory_order_relaxed);
            return true;
        }

        // Bounded RAM cache for rapid repeat _j2c_ accesses in LLTextureFetch:
        // - Case A: holds payload between header read (offset=0, bytes<size) and follow-up body read.
        // - Case B: holds a 0-byte EOF sentinel for partial files (header.bytes < pictureBytes) so
        //   CACHE_POST's redundant second read at offset>=header.bytes avoids re-reading & re-hashing disk.
        struct CachedDownloadPayload
        {
            U32 pictureBytes = 0u;
            U32 knownDiskDataBytes = 0u;
            U64 seq = 0u;
            std::vector<U8> data;
        };

        bool tryServeDownloadFromReadCache(
            const DiskBcnUuidKey16& ukey, S32 offset, S32 bytes, wildfire_picture_cache::Download& out) noexcept
        {
            try
            {
                std::lock_guard<std::mutex> lock(mDownloadCacheMutex);
                const auto it = mDownloadReadCache.find(ukey);
                if (it == mDownloadReadCache.end()) return false;
                auto& entry = it->second;
                if (offset >= static_cast<S32>(entry.knownDiskDataBytes))
                {
                    out.pictureBytes = static_cast<S32>(entry.pictureBytes);
                    out.bytes = 0;
                    out.data = nullptr;
                    return true;
                }
                if (entry.data.empty())
                {
                    return false;
                }
                out.pictureBytes = static_cast<S32>(entry.pictureBytes);
                const S32 dataSize = static_cast<S32>(entry.data.size());
                const S32 thisMany = std::min(bytes, dataSize - offset);
                if (thisMany > 0)
                {
                    out.data = static_cast<U8*>(ll_aligned_malloc_16(static_cast<std::size_t>(thisMany)));
                    if (out.data)
                    {
                        std::memcpy(out.data, entry.data.data() + offset, static_cast<std::size_t>(thisMany));
                        out.bytes = thisMany;
                    }
                }
                if (offset + thisMany >= dataSize)
                {
                    mDownloadReadCacheBytes -= std::min<U64>(mDownloadReadCacheBytes, entry.data.size());
                    if (entry.knownDiskDataBytes < entry.pictureBytes)
                    {
                        // Downgrade to a 0-byte EOF sentinel for CACHE_POST's follow-up probe.
                        entry.data.clear();
                        entry.data.shrink_to_fit();
                    }
                    else
                    {
                        mDownloadReadCache.erase(it);
                    }
                }
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        void rememberDownloadInReadCache(
            const DiskBcnUuidKey16& ukey, U32 pictureBytes, U32 knownDiskDataBytes, const U8* data, U32 bytes) noexcept
        {
            if (knownDiskDataBytes == 0u) return;
            if (bytes > 0u && !data) return;
            constexpr std::size_t kMaxEntries = 512u;
            constexpr U64 kMaxBytes = 16ull * 1024ull * 1024ull;
            try
            {
                std::lock_guard<std::mutex> lock(mDownloadCacheMutex);
                if (const auto old = mDownloadReadCache.find(ukey); old != mDownloadReadCache.end())
                {
                    mDownloadReadCacheBytes -= std::min<U64>(mDownloadReadCacheBytes, old->second.data.size());
                    mDownloadReadCache.erase(old);
                }
                while ((mDownloadReadCache.size() >= kMaxEntries || mDownloadReadCacheBytes + bytes > kMaxBytes) &&
                       !mDownloadReadCacheOrder.empty())
                {
                    const auto victim = mDownloadReadCacheOrder.front();
                    mDownloadReadCacheOrder.pop_front();
                    if (const auto vit = mDownloadReadCache.find(victim.first);
                        vit != mDownloadReadCache.end() && vit->second.seq == victim.second)
                    {
                        mDownloadReadCacheBytes -= std::min<U64>(mDownloadReadCacheBytes, vit->second.data.size());
                        mDownloadReadCache.erase(vit);
                    }
                }
                // Trim stale FIFO tombstones if many overwrites/erases happened.
                while (mDownloadReadCacheOrder.size() > kMaxEntries * 4u)
                {
                    const auto front = mDownloadReadCacheOrder.front();
                    const auto fit = mDownloadReadCache.find(front.first);
                    if (fit != mDownloadReadCache.end() && fit->second.seq == front.second) break;
                    mDownloadReadCacheOrder.pop_front();
                }
                const U64 seq = ++mDownloadReadCacheSeq;
                CachedDownloadPayload entry{};
                entry.pictureBytes = pictureBytes;
                entry.knownDiskDataBytes = knownDiskDataBytes;
                entry.seq = seq;
                if (bytes > 0u)
                {
                    entry.data.assign(data, data + bytes);
                    mDownloadReadCacheBytes += bytes;
                }
                mDownloadReadCache[ukey] = std::move(entry);
                mDownloadReadCacheOrder.emplace_back(ukey, seq);
            }
            catch (...)
            {
            }
        }

        void eraseDownloadFromReadCache(const DiskBcnUuidKey16& ukey) noexcept
        {
            std::lock_guard<std::mutex> lock(mDownloadCacheMutex);
            if (const auto it = mDownloadReadCache.find(ukey); it != mDownloadReadCache.end())
            {
                mDownloadReadCacheBytes -= std::min<U64>(mDownloadReadCacheBytes, it->second.data.size());
                mDownloadReadCache.erase(it);
            }
        }

        void clearDownloadReadCache() noexcept
        {
            std::lock_guard<std::mutex> lock(mDownloadCacheMutex);
            mDownloadReadCache.clear();
            mDownloadReadCacheOrder.clear();
            mDownloadReadCacheBytes = 0u;
        }

        struct WarmHoldState
        {
            std::array<U8, 16> assetUuid{};
            U32 targetGoalDim = 0u;
            U32 satisfiedDim = 0u;
            bool wantBc5 = false;
            bool inFlight = false;
            bool failed = false;
            std::chrono::steady_clock::time_point expiresAt{};
        };

        struct WarmReadJob
        {
            std::array<U8, 16> assetUuid{};
            U64 textureKey = 0u;
            U32 goalDim = 0u;
            bool wantBc5 = false;
            bool needsWorkerLookup = false;
            std::vector<std::wstring> candidatePaths;
        };

        static bool isCacheableFormat(DXGI_FORMAT fmt) noexcept
        {
            return fmt == DXGI_FORMAT_BC1_UNORM ||
                   fmt == DXGI_FORMAT_BC3_UNORM ||
                   fmt == DXGI_FORMAT_BC5_UNORM ||
                   fmt == DXGI_FORMAT_BC7_UNORM ||
                   fmt == DXGI_FORMAT_BC7_UNORM_SRGB;
        }

        static const wchar_t* formatTagW(DXGI_FORMAT fmt) noexcept
        {
            switch (fmt)
            {
            case DXGI_FORMAT_BC1_UNORM: return L"bc1";
            case DXGI_FORMAT_BC3_UNORM: return L"bc3";
            case DXGI_FORMAT_BC5_UNORM: return L"bc5";
            case DXGI_FORMAT_BC7_UNORM:
            case DXGI_FORMAT_BC7_UNORM_SRGB: return L"bc7";
            case DXGI_FORMAT_UNKNOWN: return L"j2c"; // as it was downloaded
            default: return L"unk";
            }
        }

        static constexpr U32 revisionOf(DXGI_FORMAT fmt) noexcept
        {
            return fmt == DXGI_FORMAT_UNKNOWN ? kDownloadRevision : U32{kEncoderRevision};
        }

        static std::wstring utf8ToWide(const std::string& s)
        {
            return firedodoUtf8ToWidePath(s);
        }

        static U64 computeCacheHash64(const D3D12BcnCacheHeader& hdr, const U8* tightData, std::size_t tightLen) noexcept
        {
            U64 h = 0xCBF29CE484222325ULL;
            const U8* hdrBytes = reinterpret_cast<const U8*>(&hdr);
            for (std::size_t i = 0u; i < offsetof(D3D12BcnCacheHeader, hash64); ++i)
            {
                h ^= static_cast<U64>(hdrBytes[i]);
                h *= 0x100000001B3ULL;
            }
            for (std::size_t i = 0u; i < tightLen; ++i)
            {
                h ^= static_cast<U64>(tightData[i]);
                h *= 0x100000001B3ULL;
            }
            h ^= h >> 33u;
            h *= 0xFF51AFD7ED558CCDULL;
            h ^= h >> 33u;
            h *= 0xC4CEB9FE1A85EC53ULL;
            h ^= h >> 33u;
            return h != 0u ? h : 1u;
        }

        static DiskBcnUuidKey16 keyOf(const U8 assetUuidBytes[16]) noexcept
        {
            DiskBcnUuidKey16 ukey{};
            std::memcpy(ukey.bytes.data(), assetUuidBytes, 16u);
            return ukey;
        }

        static std::wstring buildShardDirPath(const std::wstring& rootDir, U8 shardByte)
        {
            wchar_t shardHex[8] = {};
            std::swprintf(shardHex, 8, L"\\%02x", static_cast<unsigned int>(shardByte));
            return rootDir + shardHex;
        }

        static std::wstring buildShardFilePath(
            const std::wstring& rootDir,
            const U8 uuidBytes[16],
            DXGI_FORMAT fmt,
            U32 targetW,
            U32 targetH)
        {
            wchar_t uuidHex[36] = {};
            for (int i = 0; i < 16; ++i)
            {
                std::swprintf(uuidHex + i * 2, 3, L"%02x", static_cast<unsigned int>(uuidBytes[i]));
            }
            wchar_t fileBuf[128] = {};
            std::swprintf(
                fileBuf,
                128,
                L"\\%s_%s_%ux%u_r%u.bcn",
                uuidHex,
                formatTagW(fmt),
                static_cast<unsigned int>(targetW),
                static_cast<unsigned int>(targetH),
                static_cast<unsigned int>(revisionOf(fmt)));
            return buildShardDirPath(rootDir, uuidBytes[0]) + fileBuf;
        }

        static bool parseBcnFilename(
            const std::wstring& fileName,
            std::array<U8, 16>& outUuid,
            U16& outDxgiFormat,
            U16& outW,
            U16& outH) noexcept
        {
            // Expected format: <32-hex-uuid>_<bc1|bc3|bc5|bc7|j2c>_<w>x<h>_r1.bcn
            if (fileName.size() < 46u || fileName[32] != L'_') return false;
            for (std::size_t i = 0u; i < 16u; ++i)
            {
                auto hexVal = [](wchar_t c) noexcept -> int {
                    if (c >= L'0' && c <= L'9') return static_cast<int>(c - L'0');
                    if (c >= L'a' && c <= L'f') return 10 + static_cast<int>(c - L'a');
                    if (c >= L'A' && c <= L'F') return 10 + static_cast<int>(c - L'A');
                    return -1;
                };
                const int hi = hexVal(fileName[i * 2u]);
                const int lo = hexVal(fileName[i * 2u + 1u]);
                if (hi < 0 || lo < 0) return false;
                outUuid[i] = static_cast<U8>((hi << 4) | lo);
            }
            const std::wstring_view rest(fileName.data() + 33u, fileName.size() - 33u);
            if (rest.size() < 12u) return false;
            if (rest.substr(0u, 4u) == L"bc1_") outDxgiFormat = static_cast<U16>(DXGI_FORMAT_BC1_UNORM);
            else if (rest.substr(0u, 4u) == L"bc3_") outDxgiFormat = static_cast<U16>(DXGI_FORMAT_BC3_UNORM);
            else if (rest.substr(0u, 4u) == L"bc5_") outDxgiFormat = static_cast<U16>(DXGI_FORMAT_BC5_UNORM);
            else if (rest.substr(0u, 4u) == L"bc7_") outDxgiFormat = static_cast<U16>(DXGI_FORMAT_BC7_UNORM);
            else if (rest.substr(0u, 4u) == L"j2c_") outDxgiFormat = static_cast<U16>(DXGI_FORMAT_UNKNOWN);
            else return false;

            const std::size_t xPos = rest.find(L'x', 4u);
            const std::size_t rPos = (xPos != std::wstring_view::npos) ? rest.find(L"_r", xPos + 1u) : std::wstring_view::npos;
            const std::size_t extPos = (rPos != std::wstring_view::npos) ? rest.find(L".bcn", rPos + 2u) : std::wstring_view::npos;
            if (xPos == std::wstring_view::npos || rPos == std::wstring_view::npos || extPos == std::wstring_view::npos)
                return false;
            if (extPos + 4u != rest.size()) return false;

            auto parseU32 = [](std::wstring_view sv, U32& outVal) noexcept -> bool {
                if (sv.empty() || sv.size() > 6u) return false;
                U32 acc = 0u;
                for (wchar_t c : sv)
                {
                    if (c < L'0' || c > L'9') return false;
                    acc = acc * 10u + static_cast<U32>(c - L'0');
                }
                outVal = acc;
                return true;
            };
            U32 w = 0u, h = 0u, rev = 0u;
            if (!parseU32(rest.substr(4u, xPos - 4u), w) ||
                !parseU32(rest.substr(xPos + 1u, rPos - (xPos + 1u)), h) ||
                !parseU32(rest.substr(rPos + 2u, extPos - (rPos + 2u)), rev))
            {
                return false;
            }
            const bool isDownload = outDxgiFormat == static_cast<U16>(DXGI_FORMAT_UNKNOWN);
            const U32 least = isDownload ? 1u : 64u;
            const U32 most = isDownload ? 0xFFFFu : kDirectNativeWorldTexDim;
            if (rev != revisionOf(static_cast<DXGI_FORMAT>(outDxgiFormat)) || w < least || h < least || w > most || h > most)
                return false;
            outW = static_cast<U16>(w);
            outH = static_cast<U16>(h);
            return true;
        }

        // The size while nobody has chosen one: a tenth of what is free on the drive, so that textures do not fill a
        // small one.
        static constexpr U32 kLeastMaxCacheGb = 2u;
        static constexpr U32 kUsualMaxCacheGb = 16u;
        static constexpr U64 kOneGb = 1024ULL * 1024ULL * 1024ULL;
        static constexpr U32 firstMaxCacheGb(U64 freeBytes) noexcept
        {
            return static_cast<U32>(std::clamp<U64>(freeBytes / (10u * kOneGb), kLeastMaxCacheGb, kUsualMaxCacheGb));
        }

        // Main-thread-only. 0 is a size nobody has chosen yet: it is chosen here as soon as the drive is known and
        // written to the settings, where the slider in the preferences shows it.
        U32 chosenMaxCacheGb() noexcept
        {
            const bool oneSizeForAll = wildfire_picture_cache::isTheOnlyOne();
            const char* const kSetting = oneSizeForAll ? wildfire_cache_size::kSetting : "RenderTextureDiskCacheGB";
            const U32 kUsual = oneSizeForAll ? wildfire_cache_size::kUsual : kUsualMaxCacheGb;
            try
            {
                if (!gSavedSettings.controlExists(kSetting)) return kUsual;
                U32 gb = gSavedSettings.getU32(kSetting);
                if (gb == 0u)
                {
                    std::wstring rootDir;
                    {
                        std::lock_guard<std::mutex> lock(mMutex);
                        rootDir = mRootDir;
                    }
                    if (rootDir.empty()) return kUsual; // not known yet, or no cache at all
                    const U64 freeBytes = freeBytesOnDriveOf(rootDir).value_or(0u);
                    gb = !oneSizeForAll ? firstMaxCacheGb(freeBytes) : wildfire_cache_size::first(freeBytes, {
                        gSavedSettings.getU32("CacheSize"),
                        gSavedSettings.getU32("RenderTextureDiskCacheGB"),
                        gSavedSettings.getU32("FSDiskCacheSize")});
                    gSavedSettings.setU32(kSetting, gb);
                    LL_INFOS("Firedodo") << "[D3D12BcnDiskCache] size chosen: " << gb << " GB, with " << freeBytes / kOneGb
                                         << " GB free on the drive" << LL_ENDL;
                }
                return gb;
            }
            catch (...)
            {
                return kUsual;
            }
        }

        // What is free on the drive of a folder that need not be there yet. Nothing when the drive does not say.
        static std::optional<U64> freeBytesOnDriveOf(const std::wstring& folder) noexcept
        {
            ULARGE_INTEGER freeBytesAvailable{};
            std::wstring probeDir = firedodoToExtendedWin32PathW(folder);
            const std::size_t rootLimit = ([&]() noexcept -> std::size_t {
                if (probeDir.rfind(L"\\\\?\\UNC\\", 0u) == 0u)
                {
                    const std::size_t s1 = probeDir.find(L'\\', 8u);
                    const std::size_t s2 = (s1 != std::wstring::npos) ? probeDir.find(L'\\', s1 + 1u) : std::wstring::npos;
                    return (s2 != std::wstring::npos) ? (s2 + 1u) : probeDir.size();
                }
                if (probeDir.size() >= 7u && probeDir.rfind(L"\\\\?\\", 0u) == 0u && probeDir[5] == L':')
                {
                    return 7u;
                }
                return 3u;
            }());
            while (!probeDir.empty())
            {
                std::wstring queryDir = probeDir;
                if (rootLimit == 7u && queryDir.size() == 6u)
                {
                    queryDir.push_back(L'\\');
                }
                if (::GetDiskFreeSpaceExW(queryDir.c_str(), &freeBytesAvailable, nullptr, nullptr))
                {
                    return static_cast<U64>(freeBytesAvailable.QuadPart);
                }
                if (probeDir.size() <= rootLimit)
                {
                    break;
                }
                const std::size_t slash = probeDir.find_last_of(L"\\/");
                if (slash == std::wstring::npos)
                {
                    break;
                }
                if (slash < rootLimit)
                {
                    if (rootLimit == 7u && slash == 6u)
                    {
                        probeDir.resize(7u);
                    }
                    else
                    {
                        break;
                    }
                }
                else
                {
                    probeDir.resize(slash);
                }
            }
            return std::nullopt;
        }

        U64 maxCacheBudgetBytes(const std::wstring& rootDir, U64 currentCachedBytes) const noexcept
        {
            const char* mbEnv = std::getenv("FIREDODO_D3D12_BCN_CACHE_MB");
            if (mbEnv && *mbEnv)
            {
                const long mb = std::strtol(mbEnv, nullptr, 10);
                if (mb > 0) return static_cast<U64>(mb) * 1024ULL * 1024ULL;
            }

            // Read the main-thread-cached size atomically; never touch LLControlGroup/LLSD from worker threads.
            const U32 chosenGb = mMaxCacheGb.load(std::memory_order_relaxed);
            const U64 desiredBytes = (chosenGb != 0u ? chosenGb : kUsualMaxCacheGb) * kOneGb;
            const std::optional<U64> freeBytes = rootDir.empty() ? std::nullopt : freeBytesOnDriveOf(rootDir);
            if (!freeBytes) return desiredBytes;

            // The cache makes way when the drive fills up: 10 GB stay free, and 20 GB before it takes more than its
            // usual size. Half a GB is always allowed.
            const U64 room = currentCachedBytes + *freeBytes;
            const auto leaving = [room](U64 gb) noexcept { return room > gb * kOneGb ? room - gb * kOneGb : 0u; };
            const U64 mayTake = std::max<U64>(std::min<U64>(leaving(10u), kUsualMaxCacheGb * kOneGb), leaving(20u));
            return std::min<U64>(desiredBytes, std::max<U64>(mayTake, kOneGb / 2u));
        }

        bool refreshRootDirLocked(bool allowDirUtilLookup) noexcept
        {
            if (!mRootDir.empty())
            {
                return true;
            }
            if (mCacheDisabledCached)
            {
                return false;
            }
            try
            {
                if (isSwitchedOffByEnvironment())
                {
                    mCacheDisabledCached = true;
                    mCacheDisabledAtomic.store(true, std::memory_order_release);
                    return false;
                }
                std::wstring desiredRoot;
                const char* overrideDir = std::getenv("FIREDODO_D3D12_BCN_CACHE_DIR");
                if (overrideDir && *overrideDir)
                {
                    desiredRoot = utf8ToWide(overrideDir);
                }
                else if (allowDirUtilLookup && gDirUtilp != nullptr)
                {
                    const std::string baseCache = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "");
                    if (!baseCache.empty())
                    {
                        desiredRoot = utf8ToWide(gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "d3d12_bcn_cache"));
                    }
                }
                if (desiredRoot.empty())
                {
                    return false;
                }
                desiredRoot = firedodoToExtendedWin32PathW(desiredRoot);
                if (desiredRoot.empty())
                {
                    return false;
                }
                mRootDir = std::move(desiredRoot);
                forgetFolderLocked();
                mRootReadyAtomic.store(true, std::memory_order_release);
                mReadCv.notify_all();
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        // Everything that is known about the files, for a folder that nobody has looked into yet.
        void forgetFolderLocked() noexcept
        {
            mRootReadyAtomic.store(false, std::memory_order_release);
            ++mRootDirGeneration;
            mEntriesByUuid.clear();
            clearAllNegativeMissesAtomic();
            for (auto& stAtom : mShardScanState)
            {
                stAtom.store(0u, std::memory_order_relaxed);
            }
            mNextStartupShard.store(0u, std::memory_order_release);
            mTotalCachedBytes = 0u;
            mDownloadBytes = 0u;
            mEntryCount = 0u;
            forgetWaitingLocked();
        }

        // What was to be read.
        void forgetWaitingLocked() noexcept
        {
            mReadQueue.clear();
            mQueuedReadSeqByKey.clear();
            mReadQueueHeadSeq = 0u;
            const std::lock_guard<std::mutex> holds(mHoldsMutex);
            mActiveWarmHolds.clear();
        }

        void countLocked(const CacheIndexEntry& e) noexcept
        {
            ++mEntryCount;
            mTotalCachedBytes += e.diskBytes;
            if (e.isDownload()) mDownloadBytes += e.diskBytes;
        }

        void discountLocked(const CacheIndexEntry& e) noexcept
        {
            mEntryCount -= std::min<U64>(mEntryCount, 1u);
            mTotalCachedBytes -= std::min<U64>(mTotalCachedBytes, e.diskBytes);
            if (e.isDownload()) mDownloadBytes -= std::min<U64>(mDownloadBytes, e.diskBytes);
        }

        // Background-worker-only directory scan (NEVER called on the main thread or under mMutex!).
        void scanSingleShardOnWorker(const std::wstring& rootDir, U64 expectedRootGen, U8 shardByte) noexcept
        {
            if (rootDir.empty()) return;
            U8 curState = mShardScanState[shardByte].load(std::memory_order_acquire);
            if (curState == 2u) return;

            bool wonClaim = false;
            {
                std::unique_lock<std::mutex> lock(mMutex);
                if (mRootDirGeneration != expectedRootGen) return;
                curState = mShardScanState[shardByte].load(std::memory_order_relaxed);
                if (curState == 2u) return;
                if (curState == 0u)
                {
                    mShardScanState[shardByte].store(1u, std::memory_order_release);
                    wonClaim = true;
                }
                else
                {
                    mShardScanCv.wait(lock, [&]() noexcept {
                        return mStopReaders ||
                               mRootDirGeneration != expectedRootGen ||
                               mShardScanState[shardByte].load(std::memory_order_acquire) == 2u;
                    });
                    return;
                }
            }

            if (!wonClaim) return;

            std::vector<CacheIndexEntry> parsedEntries;
            try
            {
                const std::wstring extShardDir = firedodoToExtendedWin32PathW(buildShardDirPath(rootDir, shardByte));
                if (!extShardDir.empty())
                {
                    WIN32_FIND_DATAW fd{};
                    const std::wstring searchPattern = extShardDir + L"\\*";
                    HANDLE hFind = ::FindFirstFileExW(
                        searchPattern.c_str(),
                        FindExInfoBasic,
                        &fd,
                        FindExSearchNameMatch,
                        nullptr,
                        FIND_FIRST_EX_LARGE_FETCH);
                    if (hFind != INVALID_HANDLE_VALUE)
                    {
                        do
                        {
                            const std::wstring fname(fd.cFileName);
                            if (fname == L"." || fname == L"..")
                            {
                                continue;
                            }
                            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
                            {
                                continue;
                            }
                            const std::wstring fullPath = extShardDir + L"\\" + fname;
                            if (fname.find(L".tmp.") != std::wstring::npos)
                            {
                                // Only reap stale crash-leftover temp files (> 60 s old). Deleting a freshly closed
                                // .tmp. file races with firedodoAtomicWriteBytesExtendedW's MoveFileExW()!
                                FILETIME nowFt{};
                                ::GetSystemTimeAsFileTime(&nowFt);
                                const U64 now64 =
                                    (static_cast<U64>(nowFt.dwHighDateTime) << 32u) |
                                    static_cast<U64>(nowFt.dwLowDateTime);
                                const U64 tmpWrite64 =
                                    (static_cast<U64>(fd.ftLastWriteTime.dwHighDateTime) << 32u) |
                                    static_cast<U64>(fd.ftLastWriteTime.dwLowDateTime);
                                constexpr U64 kStaleTmpAge100ns = 60ull * 10000000ull;
                                if (now64 > tmpWrite64 && (now64 - tmpWrite64) > kStaleTmpAge100ns)
                                {
                                    (void)firedodoDeleteFileExtendedW(fullPath);
                                }
                                continue;
                            }
                            std::array<U8, 16> uuid{};
                            U16 fmt = 0u, w = 0u, h = 0u;
                            if (!parseBcnFilename(fname, uuid, fmt, w, h) || uuid[0] != shardByte)
                            {
                                continue;
                            }
                            const U64 fsize =
                                (static_cast<U64>(fd.nFileSizeHigh) << 32u) |
                                static_cast<U64>(fd.nFileSizeLow);
                            if (fsize <= sizeof(D3D12BcnCacheHeader))
                            {
                                (void)firedodoDeleteFileExtendedW(fullPath);
                                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                                LL_WARNS("Firedodo")
                                    << "[D3D12BcnDiskCache] stage=corruptRejected reason=shortFile shard="
                                    << static_cast<U32>(shardByte) << LL_ENDL;
                                continue;
                            }
                            const U64 diskWriteTime =
                                (static_cast<U64>(fd.ftLastWriteTime.dwHighDateTime) << 32u) |
                                static_cast<U64>(fd.ftLastWriteTime.dwLowDateTime);

                            CacheIndexEntry idxEntry{};
                            idxEntry.assetUuid = uuid;
                            idxEntry.dxgiFormat = fmt;
                            idxEntry.targetW = w;
                            idxEntry.targetH = h;
                            idxEntry.filePath = fullPath;
                            idxEntry.diskBytes = fsize;
                            idxEntry.sessionLruTick = 0u;
                            idxEntry.diskWriteTime = diskWriteTime;
                            parsedEntries.push_back(std::move(idxEntry));
                        } while (::FindNextFileW(hFind, &fd));
                        ::FindClose(hFind);
                    }
                }
            }
            catch (...)
            {
            }

            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (mRootDirGeneration == expectedRootGen)
                {
                    try
                    {
                        for (auto& pe : parsedEntries)
                        {
                            DiskBcnUuidKey16 ukey{};
                            ukey.bytes = pe.assetUuid;
                            auto& vec = mEntriesByUuid[ukey];
                            bool alreadyPresent = false;
                            for (const auto& ex : vec)
                            {
                                if (ex.filePath == pe.filePath)
                                {
                                    alreadyPresent = true;
                                    break;
                                }
                            }
                            if (!alreadyPresent)
                            {
                                countLocked(pe);
                                vec.push_back(std::move(pe));
                            }
                        }
                    }
                    catch (...)
                    {
                    }
                    mShardScanState[shardByte].store(2u, std::memory_order_release);
                }
            }
            mShardScanCv.notify_all();
        }

        // False when there is no folder. The threads that read pictures may already have looked through it.
        bool lookThroughShardOf(const DiskBcnUuidKey16& ukey, std::wstring& outRootDir)
        {
            U64 rootGen = 0u;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (!refreshRootDirLocked(false)) return false;
                outRootDir = mRootDir;
                rootGen = mRootDirGeneration;
            }
            scanSingleShardOnWorker(outRootDir, rootGen, ukey.bytes[0]);
            return true;
        }

        // There is more than one only if another viewer uses the same folder. The longest has all of the others.
        const CacheIndexEntry* downloadLocked(const DiskBcnUuidKey16& ukey) const noexcept
        {
            const auto it = mEntriesByUuid.find(ukey);
            if (it == mEntriesByUuid.end()) return nullptr;
            const CacheIndexEntry* longest = nullptr;
            for (const auto& e : it->second)
            {
                if (e.isDownload() && (!longest || e.diskBytes > longest->diskBytes)) longest = &e;
            }
            return longest;
        }

        // Gives the files back, for the caller to delete.
        template <class Which>
        std::vector<std::wstring> takeFromList(const DiskBcnUuidKey16& ukey, const Which& which)
        {
            std::vector<std::wstring> paths;
            std::lock_guard<std::mutex> lock(mMutex);
            const auto it = mEntriesByUuid.find(ukey);
            if (it == mEntriesByUuid.end()) return paths;
            std::erase_if(it->second, [&](const CacheIndexEntry& e) {
                if (!which(e)) return false;
                paths.push_back(e.filePath);
                discountLocked(e);
                return true;
            });
            if (it->second.empty()) mEntriesByUuid.erase(it);
            return paths;
        }

        bool hasAnySameChannelClassLocked(const DiskBcnUuidKey16& ukey, bool wantBc5) const noexcept
        {
            const auto itAny = mEntriesByUuid.find(ukey);
            if (itAny == mEntriesByUuid.end()) return false;
            return std::any_of(itAny->second.begin(), itAny->second.end(), [wantBc5](const CacheIndexEntry& e) noexcept {
                return e.isReadyMade(wantBc5);
            });
        }

        void collectCandidatePathsLocked(
            const DiskBcnUuidKey16& ukey,
            U32 goalDim,
            bool wantBc5,
            bool exactDimOnly,
            U32 exactW,
            U32 exactH,
            U32 minExclusiveExtent,
            std::vector<std::wstring>& outPaths,
            bool preserveBc7Material = false) const noexcept
        {
            outPaths.clear();
            const auto it = mEntriesByUuid.find(ukey);
            if (it == mEntriesByUuid.end() || it->second.empty())
            {
                return;
            }
            try
            {
                struct ScoredPath
                {
                    int rank = 0;
                    U32 maxDim = 0u;
                    int formatPriority = 1;
                    std::wstring path;
                };
                const bool allowBc7 = firedodoBcnCacheGpuBc7Enabled();
                const bool preferOpaqueBc1 = firedodoOpaqueBc1Preferred();
                const bool effPreferOpaqueBc1 = preferOpaqueBc1 && !preserveBc7Material;
                std::vector<ScoredPath> matches;
                matches.reserve(it->second.size());
                for (const auto& e : it->second)
                {
                    if (!e.isReadyMade(wantBc5)) continue;
                    const bool isBc7 =
                        (e.dxgiFormat == static_cast<U16>(DXGI_FORMAT_BC7_UNORM)) ||
                        (e.dxgiFormat == static_cast<U16>(DXGI_FORMAT_BC7_UNORM_SRGB));
                    if (isBc7 && !allowBc7) continue;
                    const bool isBc1 = (e.dxgiFormat == static_cast<U16>(DXGI_FORMAT_BC1_UNORM));
                    // R152: Skip stale BC1 files for PBR ORM / specular maps so they upgrade cleanly to BC7.
                    if (preserveBc7Material && allowBc7 && isBc1) continue;
                    if (exactDimOnly && (e.targetW != exactW || e.targetH != exactH)) continue;
                    const U32 mDim = std::max<U32>(e.targetW, e.targetH);
                    if (!exactDimOnly && minExclusiveExtent > 0u &&
                        (e.targetW <= minExclusiveExtent && e.targetH <= minExclusiveExtent))
                    {
                        continue;
                    }
                    const int rank = (mDim >= goalDim) ? 0 : 1;
                    const int fmtPrio = effPreferOpaqueBc1
                        ? (isBc1 ? 0 : (isBc7 ? 1 : 2))
                        : (isBc7 ? 0 : 1);
                    matches.push_back({rank, mDim, fmtPrio, e.filePath});
                }
                std::sort(matches.begin(), matches.end(), [](const ScoredPath& a, const ScoredPath& b) noexcept {
                    if (a.rank != b.rank) return a.rank < b.rank;
                    if (a.rank == 0)
                    {
                        if (a.maxDim != b.maxDim) return a.maxDim < b.maxDim;
                        return a.formatPriority < b.formatPriority;
                    }
                    if (a.maxDim != b.maxDim) return a.maxDim > b.maxDim;
                    return a.formatPriority < b.formatPriority;
                });
                outPaths.reserve(matches.size());
                for (auto& m : matches)
                {
                    outPaths.push_back(std::move(m.path));
                }
            }
            catch (...)
            {
            }
        }

        void removeEntryByUuidAndPath(const U8 expectedUuid[16], const std::wstring& filePath) noexcept
        {
            const std::wstring extPath = firedodoToExtendedWin32PathW(filePath);
            DiskBcnUuidKey16 ukey{};
            std::memcpy(ukey.bytes.data(), expectedUuid, 16u);
            std::lock_guard<std::mutex> lock(mMutex);
            const auto it = mEntriesByUuid.find(ukey);
            if (it == mEntriesByUuid.end()) return;
            auto& vec = it->second;
            for (std::size_t i = 0u; i < vec.size(); ++i)
            {
                if (vec[i].filePath == filePath || (!extPath.empty() && vec[i].filePath == extPath))
                {
                    discountLocked(vec[i]);
                    vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(i));
                    if (vec.empty())
                    {
                        mEntriesByUuid.erase(it);
                    }
                    return;
                }
            }
        }

        // Worker threads only: may write to the disk.
        void touchEntryByUuidAndPath(
            const DiskBcnUuidKey16& ukey,
            const std::wstring& filePath,
            bool usedTopMip = false) noexcept
        {
            // The file's own time carries the last use over to the next session, where the files that
            // nobody has used yet go oldest first. Without it, places that are visited every day went
            // before places seen once. Half a day is close enough and saves a write for every read.
            constexpr U64 kStampAgainAfter = 12ull * 3600ull * 10000000ull; // in steps of 100 ns
            const std::wstring extPath = firedodoToExtendedWin32PathW(filePath);
            FILETIME nowFt{};
            ::GetSystemTimeAsFileTime(&nowFt);
            const U64 now =
                (static_cast<U64>(nowFt.dwHighDateTime) << 32u) |
                static_cast<U64>(nowFt.dwLowDateTime);
            bool stampFile = false;
            U64 usedBefore = now;
            std::wstring rootDir;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                const auto it = mEntriesByUuid.find(ukey);
                if (it == mEntriesByUuid.end()) return;
                rootDir = mRootDir;
                for (auto& e : it->second)
                {
                    if (e.filePath == filePath || (!extPath.empty() && e.filePath == extPath))
                    {
                        usedBefore = e.diskWriteTime;
                        e.sessionLruTick = ++mLruClock;
                        if (usedTopMip)
                        {
                            e.topMipUsedThisSession = true;
                        }
                        if (now > e.diskWriteTime + kStampAgainAfter)
                        {
                            e.diskWriteTime = now;
                            stampFile = true;
                        }
                        break;
                    }
                }
            }
            noteSeen(rootDir, ukey, usedBefore, now);
            if (stampFile && !extPath.empty())
            {
                const HANDLE hFile = ::CreateFileW(
                    extPath.c_str(),
                    FILE_WRITE_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr);
                if (hFile != INVALID_HANDLE_VALUE)
                {
                    (void)::SetFileTime(hFile, nullptr, nullptr, &nowFt);
                    ::CloseHandle(hFile);
                }
            }
        }

        // What has been seen on more than one visit. Worker threads only: the first call reads a file.
        // mSeenMutex and mMutex are never held at the same time.
        void noteSeen(const std::wstring& rootDir, const DiskBcnUuidKey16& ukey, U64 before, U64 now) noexcept
        {
            const auto minutes = [](U64 fileTime) noexcept { return static_cast<U32>(fileTime / 600000000ull); };
            try
            {
                std::lock_guard<std::mutex> lock(mSeenMutex);
                if (mSeenRoot != rootDir)
                {
                    mSeen.load(readWholeFile(rootDir + kSeenFileName), minutes(now));
                    mSeenRoot = rootDir;
                    mSeenSavedAt = std::chrono::steady_clock::now();
                }
                mSeen.see(ukey, minutes(before), minutes(now));
                mSeenChanged = true;
            }
            catch (...)
            {
            }
        }

        // From the writer thread every few minutes, and when the viewer closes.
        void saveSeen(bool evenIfRecent) noexcept
        {
            try
            {
                const std::shared_lock<std::shared_mutex> files(mFilesMutex);
                std::vector<U8> file;
                std::wstring path;
                {
                    std::lock_guard<std::mutex> lock(mSeenMutex);
                    const auto now = std::chrono::steady_clock::now();
                    if (!mSeenChanged || (!evenIfRecent && now - mSeenSavedAt < std::chrono::minutes(5))) return;
                    file = mSeen.save();
                    path = mSeenRoot + kSeenFileName;
                    mSeenSavedAt = now;
                    mSeenChanged = false;
                }
                (void)firedodoAtomicWriteBytesExtendedW(path, file.data(), file.size(), nullptr, 0u, mTempFileSeq);
            }
            catch (...)
            {
            }
        }

        static constexpr S32 kLargestFile = 32 * 1024 * 1024;
        static constexpr S32 kLargestDownload = kLargestFile - static_cast<S32>(sizeof(DownloadHeader));
        static std::vector<U8> readWholeFile(const std::wstring& path)
        {
            std::vector<U8> bytes;
            const HANDLE file = ::CreateFileW(
                firedodoToExtendedWin32PathW(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (file == INVALID_HANDLE_VALUE) return bytes;
            LARGE_INTEGER size{};
            if (::GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= kLargestFile)
            {
                bytes.resize(static_cast<std::size_t>(size.QuadPart));
                DWORD got = 0u;
                if (!::ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) || got != bytes.size())
                {
                    bytes.clear();
                }
            }
            ::CloseHandle(file);
            return bytes;
        }

        // In which turn a file goes when room is needed. Within a turn the one used longest ago goes first.
        enum class Turn : U8
        {
            Spare,        // redundant download or smaller BCn copy
            ColdOrdinary, // 1-visit file not touched in the current session
            TrimCold2048, // lossless mip-0 drop (2048 -> 1024) on v2 files whose top mip was not needed
            Ordinary,     // 1-visit file touched in the current session
            ComesBack     // returning multi-visit textures (protected up to 2/3 of budget)
        };

        static bool isSpare(const CacheIndexEntry& e, const std::vector<CacheIndexEntry>& ofThatPicture) noexcept
        {
            const U16 dim = std::max(e.targetW, e.targetH);
            // As it was downloaded it can still be made ready again, which takes longer than reading it ready-made.
            if (e.isDownload())
            {
                return std::any_of(ofThatPicture.begin(), ofThatPicture.end(), [&](const CacheIndexEntry& o) noexcept {
                    return !o.isDownload() && std::max(o.targetW, o.targetH) >= worldTextureTargetDimension(dim);
                });
            }
            // It can be cut out of a larger one, but readerWorkerProc cuts nothing smaller than 256.
            return dim >= 256u && std::any_of(ofThatPicture.begin(), ofThatPicture.end(), [&](const CacheIndexEntry& o) noexcept {
                return o.dxgiFormat == e.dxgiFormat && std::max(o.targetW, o.targetH) > dim;
            });
        }

        struct EvictPodCandidate
        {
            U64 sessionLruTick = 0u;
            U64 diskWriteTime = 0u;
            U64 diskBytes = 0u;
            DiskBcnUuidKey16 ukey{};
            U32 entryIdx = 0u;
            Turn turn = Turn::Ordinary;
            bool trimTopMip = false;
        };

        // Up to this much is for textures from places that are visited again and again. The rest of the cache is for
        // what is new, so that turning round in a club still finds what was there a minute ago.
        void keepWhatComesBack(std::vector<EvictPodCandidate>& files, U64 room)
        {
            std::vector<std::pair<U32, std::size_t>> activeComesBack;
            std::vector<std::pair<U32, std::size_t>> coldComesBack;
            {
                std::lock_guard<std::mutex> lock(mSeenMutex);
                for (std::size_t i = 0u; i < files.size(); ++i)
                {
                    if (files[i].turn != Turn::Ordinary && files[i].turn != Turn::ColdOrdinary) continue;
                    if (const U32 worth = mSeen.worth(files[i].ukey))
                    {
                        if (files[i].sessionLruTick > 0u) activeComesBack.emplace_back(worth, i);
                        else coldComesBack.emplace_back(worth, i);
                    }
                }
            }
            std::sort(activeComesBack.begin(), activeComesBack.end(), std::greater<>());
            std::sort(coldComesBack.begin(), coldComesBack.end(), std::greater<>());

            U64 kept = 0u;
            // First shield returning textures actively viewed in this session (up to half of ComesBack room),
            // so a heavy returning history from earlier days cannot evict returning textures on screen right now.
            const U64 activeCap = room / 2u;
            std::size_t activeIdx = 0u;
            for (; activeIdx < activeComesBack.size(); ++activeIdx)
            {
                const std::size_t i = activeComesBack[activeIdx].second;
                if (kept + files[i].diskBytes > activeCap)
                {
                    if (activeCap > kept && (activeCap - kept) < 4096u) break;
                    continue;
                }
                kept += files[i].diskBytes;
                files[i].turn = Turn::ComesBack;
            }
            // Next protect the highest-worth cold returning places (home + regular clubs).
            for (const auto& [worth, i] : coldComesBack)
            {
                if (kept + files[i].diskBytes > room)
                {
                    if (room - kept < 4096u) break;
                    continue;
                }
                kept += files[i].diskBytes;
                files[i].turn = Turn::ComesBack;
            }
            // Use any leftover room for remaining active-session returning textures.
            for (const auto& [worth, i] : activeComesBack)
            {
                if (files[i].turn == Turn::ComesBack) continue;
                if (kept + files[i].diskBytes > room)
                {
                    if (room - kept < 4096u) break;
                    continue;
                }
                kept += files[i].diskBytes;
                files[i].turn = Turn::ComesBack;
            }
            mComesBackBytes.store(kept, std::memory_order_relaxed);
        }

        // Into the list, after a file has been written. The same name again is the same file, written anew.
        void recordWritten(
            const std::wstring& rootDir,
            const U8 assetUuidBytes[16],
            DXGI_FORMAT fmt,
            U16 targetW,
            U16 targetH,
            const std::wstring& finalPath,
            U64 diskBytes,
            U8 knownVersion = 0u) noexcept
        {
            // Ensure shard scan is complete on this background writer thread if needed.
            U64 rootGen = 0u;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                rootGen = mRootDirGeneration;
            }
            scanSingleShardOnWorker(rootDir, rootGen, assetUuidBytes[0]);

            FILETIME nowFt{};
            ::GetSystemTimeAsFileTime(&nowFt);
            const U64 nowDiskWriteTime =
                (static_cast<U64>(nowFt.dwHighDateTime) << 32u) |
                static_cast<U64>(nowFt.dwLowDateTime);
            const DiskBcnUuidKey16 ukey = keyOf(assetUuidBytes);
            noteSeen(rootDir, ukey, nowDiskWriteTime, nowDiskWriteTime);
            try
            {
                std::lock_guard<std::mutex> lock(mMutex);
                auto& vec = mEntriesByUuid[ukey];
                auto entry = std::find_if(vec.begin(), vec.end(), [&](const CacheIndexEntry& e) noexcept {
                    return e.filePath == finalPath;
                });
                if (entry != vec.end())
                {
                    discountLocked(*entry);
                }
                else
                {
                    entry = vec.emplace(vec.end());
                    entry->assetUuid = ukey.bytes;
                    entry->dxgiFormat = static_cast<U16>(fmt);
                    entry->targetW = targetW;
                    entry->targetH = targetH;
                    entry->filePath = finalPath;
                }
                entry->diskBytes = diskBytes;
                entry->sessionLruTick = ++mLruClock;
                entry->diskWriteTime = nowDiskWriteTime;
                entry->formatVersion = knownVersion;
                entry->topMipUsedThisSession = false;
                countLocked(*entry);
                // After the list has it. Before, somebody could look, find nothing and note that down again.
                if (!entry->isDownload()) clearNegativeMissAtomic(assetUuidBytes, (fmt == DXGI_FORMAT_BC5_UNORM) ? 2u : 1u);
            }
            catch (...)
            {
            }
            askForRoom();
        }

        // The writer thread makes room when it gets to it.
        void askForRoom() noexcept
        {
            {
                std::lock_guard<std::mutex> wlock(mWriteMutex);
                if (mStopWriter || !ensureWriterStartedLocked()) return;
                mRoomWanted = true;
            }
            mWriteCv.notify_one();
        }

        // Every file there is. Read a part of the list at a time, because others want to look something up in it.
        std::vector<EvictPodCandidate> everyFile()
        {
            constexpr std::size_t kBucketsAtATime = 1024u;
            std::vector<EvictPodCandidate> files;
            files.reserve(static_cast<std::size_t>(mEntryCount));
            std::size_t buckets = 0u;
            for (std::size_t next = 0u;;)
            {
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    if (buckets != mEntriesByUuid.bucket_count())
                    {
                        // At the start, and from the start again if the list has grown and been laid out anew since.
                        buckets = mEntriesByUuid.bucket_count();
                        next = 0u;
                        files.clear();
                    }
                    for (const std::size_t end = std::min(next + kBucketsAtATime, buckets); next < end; ++next)
                    {
                        for (auto it = mEntriesByUuid.cbegin(next); it != mEntriesByUuid.cend(next); ++it)
                        {
                            const auto& vec = it->second;
                            for (std::size_t ei = 0u; ei < vec.size(); ++ei)
                            {
                                const auto& e = vec[ei];
                                const bool spare = isSpare(e, vec);
                                const Turn baseTurn = spare
                                    ? Turn::Spare
                                    : (e.sessionLruTick == 0u ? Turn::ColdOrdinary : Turn::Ordinary);
                                files.push_back({
                                    e.sessionLruTick,
                                    e.diskWriteTime,
                                    e.diskBytes,
                                    it->first,
                                    static_cast<U32>(ei),
                                    baseTurn,
                                    false});
                                // Cold/unused 2048px v2 files can shed mip 0 (2048 -> 1024) losslessly before
                                // evicting active-session or returning textures completely.
                                if (!spare && !e.isDownload() &&
                                    std::max(e.targetW, e.targetH) >= 2048u &&
                                    e.formatVersion != static_cast<U8>(kCacheVersionV1) &&
                                    !e.topMipUsedThisSession)
                                {
                                    files.push_back({
                                        e.sessionLruTick,
                                        e.diskWriteTime,
                                        e.diskBytes,
                                        it->first,
                                        static_cast<U32>(ei),
                                        Turn::TrimCold2048,
                                        true});
                                }
                            }
                        }
                    }
                }
                if (next == buckets) return files;
                ::Sleep(1u);
            }
        }

        // The files that have to go until no more than this is left, the last one first.
        std::vector<EvictPodCandidate> whatHasToGo(U64 maxBytes, U64 leaveBytes)
        {
            std::vector<EvictPodCandidate> files = everyFile();
            keepWhatComesBack(files, (maxBytes / 3u) * 2u);
            std::sort(files.begin(), files.end(),
                [](const EvictPodCandidate& a, const EvictPodCandidate& b) noexcept {
                    if (a.turn != b.turn)
                    {
                        return a.turn < b.turn;
                    }
                    if (a.sessionLruTick != b.sessionLruTick)
                    {
                        return a.sessionLruTick < b.sessionLruTick;
                    }
                    if (a.diskWriteTime != b.diskWriteTime)
                    {
                        return a.diskWriteTime < b.diskWriteTime;
                    }
                    if (a.diskBytes != b.diskBytes)
                    {
                        return a.diskBytes > b.diskBytes;
                    }
                    return a.entryIdx < b.entryIdx;
                });
            U64 left = mTotalCachedBytes;
            std::size_t count = 0u;
            for (; count < files.size() && left > leaveBytes; ++count)
            {
                const U64 freed = files[count].trimTopMip
                    ? ((files[count].diskBytes * 3u) / 4u)
                    : files[count].diskBytes;
                left -= std::min(left, freed);
            }
            return {files.rend() - static_cast<std::ptrdiff_t>(count), files.rend()};
        }

        // Lossless v2 prefix truncation: drops mip 0 (e.g. 2048 -> 1024) without recompression,
        // keeping the bit-exact 1024 mip chain on disk. Caller holds mFilesMutex (shared), NOT mMutex.
        bool trimV2TopMipCandidate(
            const std::wstring& rootDir,
            const EvictPodCandidate& cand,
            const std::wstring& oldPath) noexcept
        {
            try
            {
                const std::wstring extOld = firedodoToExtendedWin32PathW(oldPath);
                if (extOld.empty()) return false;
                HANDLE hFile = ::CreateFileW(
                    extOld.c_str(),
                    GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_DELETE,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                    nullptr);
                if (hFile == INVALID_HANDLE_VALUE) return false;

                auto readExact = [hFile](void* dst, std::size_t len) noexcept -> bool {
                    auto* p = static_cast<U8*>(dst);
                    std::size_t rem = len;
                    while (rem > 0u)
                    {
                        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(rem, 0x04000000u));
                        DWORD got = 0u;
                        if (!::ReadFile(hFile, p, chunk, &got, nullptr) || got == 0u) return false;
                        p += got;
                        rem -= got;
                    }
                    return true;
                };

                D3D12BcnCacheHeader hdr{};
                if (!readExact(&hdr, sizeof(hdr)))
                {
                    ::CloseHandle(hFile);
                    return false;
                }
                if (hdr.magic != D3D12BcnCacheHeader{}.magic)
                {
                    ::CloseHandle(hFile);
                    return false;
                }
                if (hdr.version != kCacheVersion)
                {
                    ::CloseHandle(hFile);
                    if (hdr.version == kCacheVersionV1)
                    {
                        // Tag legacy v1 entry so we never re-open it for trimming.
                        std::lock_guard<std::mutex> lock(mMutex);
                        if (const auto it = mEntriesByUuid.find(cand.ukey); it != mEntriesByUuid.end())
                        {
                            for (auto& e : it->second)
                            {
                                if (e.filePath == oldPath || e.filePath == extOld)
                                {
                                    e.formatVersion = static_cast<U8>(kCacheVersionV1);
                                    break;
                                }
                            }
                        }
                    }
                    return false;
                }

                const DXGI_FORMAT fmt = static_cast<DXGI_FORMAT>(hdr.dxgiFormat);
                const std::size_t oldMipTableBytes = static_cast<std::size_t>(hdr.mipCount) * sizeof(D3D12BcnV2MipDesc);
                if (!isCacheableFormat(fmt) ||
                    hdr.mipCount < 2u || hdr.mipCount > kDirectNativeWorldTexMipCapacity ||
                    (hdr.reserved0 & kFiredodoBcnV2FlagSmallestFirst) == 0u ||
                    hdr.reserved1 != oldMipTableBytes ||
                    std::max(hdr.targetW, hdr.targetH) < 2048u)
                {
                    ::CloseHandle(hFile);
                    return false;
                }

                std::array<D3D12BcnV2MipDesc, kDirectNativeWorldTexMipCapacity> descs{};
                if (!readExact(descs.data(), oldMipTableBytes) ||
                    hdr.hash64 != computeV2HeaderHash64(hdr, descs.data(), oldMipTableBytes))
                {
                    ::CloseHandle(hFile);
                    return false;
                }

                const U8 newMipCount = static_cast<U8>(hdr.mipCount - 1u);
                const U16 newW = std::max<U16>(1u, static_cast<U16>(hdr.targetW >> 1u));
                const U16 newH = std::max<U16>(1u, static_cast<U16>(hdr.targetH >> 1u));
                const D3D12WorldTexUploadLayout newLayout =
                    computeD3D12WorldTexUploadLayout(newW, newH, fmt, newMipCount);
                if (newLayout.mipCount != newMipCount)
                {
                    ::CloseHandle(hFile);
                    return false;
                }

                U64 keepMipBytes = 0u;
                for (U32 i = 0u; i < newMipCount; ++i)
                {
                    keepMipBytes += descs[i].storedBytes;
                }
                if (keepMipBytes == 0u || keepMipBytes >= hdr.tightPayloadBytes)
                {
                    ::CloseHandle(hFile);
                    return false;
                }

                const std::size_t newMipTableBytes = static_cast<std::size_t>(newMipCount) * sizeof(D3D12BcnV2MipDesc);
                std::vector<U8> newBody(newMipTableBytes + static_cast<std::size_t>(keepMipBytes));
                std::memcpy(newBody.data(), descs.data(), newMipTableBytes);
                const bool readOk = readExact(newBody.data() + newMipTableBytes, static_cast<std::size_t>(keepMipBytes));
                ::CloseHandle(hFile);
                if (!readOk) return false;

                D3D12BcnCacheHeader newHdr = hdr;
                newHdr.targetW = newW;
                newHdr.targetH = newH;
                const U16 newMaxDim = std::max(newW, newH);
                const U16 oldCap = hdr.cappedSrcExtent ? hdr.cappedSrcExtent : std::max(hdr.targetW, hdr.targetH);
                newHdr.cappedSrcExtent = std::min<U16>(oldCap, newMaxDim);
                newHdr.mipCount = newMipCount;
                newHdr.unpaddedGpuBytes = newLayout.totalGpuBytes;
                newHdr.tightPayloadBytes = static_cast<U32>(keepMipBytes);
                newHdr.reserved1 = static_cast<U32>(newMipTableBytes);
                newHdr.hash64 = computeV2HeaderHash64(newHdr, descs.data(), newMipTableBytes);

                const std::wstring newPath = buildShardFilePath(rootDir, hdr.assetUuid, fmt, newW, newH);
                const std::wstring extNew = firedodoToExtendedWin32PathW(newPath);
                const U64 newDiskBytes = static_cast<U64>(sizeof(newHdr)) + static_cast<U64>(newBody.size());
                if (extNew.empty() || extNew == extOld || newDiskBytes >= cand.diskBytes)
                {
                    return false;
                }

                if (!firedodoAtomicWriteBytesExtendedW(
                        newPath, &newHdr, sizeof(newHdr), newBody.data(), newBody.size(), mTempFileSeq))
                {
                    return false;
                }

                // Preserve original write timestamp so trimmed cold files retain their real age.
                if (cand.diskWriteTime != 0u)
                {
                    HANDLE hStamp = ::CreateFileW(
                        extNew.c_str(),
                        FILE_WRITE_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        nullptr,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        nullptr);
                    if (hStamp != INVALID_HANDLE_VALUE)
                    {
                        FILETIME origFt{};
                        origFt.dwLowDateTime = static_cast<DWORD>(cand.diskWriteTime & 0xFFFFFFFFull);
                        origFt.dwHighDateTime = static_cast<DWORD>(cand.diskWriteTime >> 32u);
                        (void)::SetFileTime(hStamp, nullptr, nullptr, &origFt);
                        ::CloseHandle(hStamp);
                    }
                }

                bool committed = false;
                bool newAlreadyIndexed = false;
                U64 freedBytes = 0u;
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    const auto itVec = mEntriesByUuid.find(cand.ukey);
                    if (itVec != mEntriesByUuid.end())
                    {
                        auto& vec = itVec->second;
                        std::size_t oldIdx = vec.size();
                        std::size_t existingNewIdx = vec.size();
                        for (std::size_t i = 0u; i < vec.size(); ++i)
                        {
                            if ((vec[i].filePath == oldPath || vec[i].filePath == extOld) &&
                                vec[i].sessionLruTick == cand.sessionLruTick &&
                                vec[i].diskWriteTime == cand.diskWriteTime &&
                                vec[i].diskBytes == cand.diskBytes &&
                                !vec[i].topMipUsedThisSession)
                            {
                                oldIdx = i;
                            }
                            else if (vec[i].filePath == extNew || vec[i].filePath == newPath)
                            {
                                existingNewIdx = i;
                            }
                        }
                        if (oldIdx < vec.size())
                        {
                            if (existingNewIdx < vec.size())
                            {
                                newAlreadyIndexed = true;
                                const U64 prevNewBytes = vec[existingNewIdx].diskBytes;
                                discountLocked(vec[existingNewIdx]);
                                vec[existingNewIdx].diskBytes = newDiskBytes;
                                vec[existingNewIdx].formatVersion = static_cast<U8>(kCacheVersion);
                                countLocked(vec[existingNewIdx]);
                                discountLocked(vec[oldIdx]);
                                vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(oldIdx));
                                freedBytes = (cand.diskBytes + prevNewBytes > newDiskBytes)
                                    ? (cand.diskBytes + prevNewBytes - newDiskBytes)
                                    : 0u;
                            }
                            else
                            {
                                discountLocked(vec[oldIdx]);
                                vec[oldIdx].targetW = newW;
                                vec[oldIdx].targetH = newH;
                                vec[oldIdx].filePath = extNew;
                                vec[oldIdx].diskBytes = newDiskBytes;
                                vec[oldIdx].formatVersion = static_cast<U8>(kCacheVersion);
                                vec[oldIdx].topMipUsedThisSession = false;
                                countLocked(vec[oldIdx]);
                                freedBytes = cand.diskBytes - newDiskBytes;
                            }
                            committed = true;
                        }
                        else
                        {
                            newAlreadyIndexed = (existingNewIdx < vec.size());
                        }
                    }
                }

                if (!committed)
                {
                    if (!newAlreadyIndexed) (void)firedodoDeleteFileExtendedW(extNew);
                    return false;
                }

                (void)firedodoDeleteFileExtendedW(extOld);
                mV2Trimmed2048Total.fetch_add(1u, std::memory_order_relaxed);
                mV2TrimSavedBytesTotal.fetch_add(freedBytes, std::memory_order_relaxed);
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        // The writer thread only, and it goes on writing in between: throws out a few files if there are too many. Which
        // ones is found out once, when it has got full. True if it has to be called again.
        bool makeRoom() noexcept
        {
            constexpr std::size_t kEraseBatchSize = 128u;
            constexpr std::size_t kTrimBatchSize = 16u;
            const std::shared_lock<std::shared_mutex> files(mFilesMutex);
            std::vector<std::wstring> pathsToDelete;
            std::vector<DiskBcnUuidKey16> evictedDownloadKeys;
            std::vector<std::pair<EvictPodCandidate, std::wstring>> trimBatch;
            std::wstring rootDir;
            U64 maxBytes = 0u;
            U64 lowWater = 0u;
            U64 spareDownloadsDeleted = 0u;
            bool more = false;
            try
            {
                U64 rootGen = 0u;
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    // Not before the main thread has told how large the cache may be.
                    if (mRootDir.empty() || mMaxCacheGb.load(std::memory_order_acquire) == 0u) return false;
                    rootDir = mRootDir;
                    rootGen = mRootDirGeneration;
                }
                if (mToGoFromRoot != rootGen) mToGo.clear();
                maxBytes = maxCacheBudgetBytes(rootDir, mTotalCachedBytes);
                if (mToGo.empty())
                {
                    if (mTotalCachedBytes > (maxBytes * 3u) / 4u)
                    {
                        // It is getting full, so what is in the folders that nobody has looked into yet counts as well.
                        for (U32 s = 0u; s < 256u; ++s)
                        {
                            scanSingleShardOnWorker(rootDir, rootGen, static_cast<U8>(s));
                        }
                        maxBytes = maxCacheBudgetBytes(rootDir, mTotalCachedBytes);
                    }
                    if (mTotalCachedBytes <= maxBytes) return false;
                    mToGo = whatHasToGo(maxBytes, (maxBytes * 90u) / 100u);
                    mToGoFromRoot = rootGen;
                }
                lowWater = (maxBytes * 90u) / 100u;
                U64 estimatedTrimFreed = 0u;
                std::lock_guard<std::mutex> lock(mMutex);
                for (std::size_t i = 0u; i < kEraseBatchSize && !mToGo.empty(); ++i)
                {
                    const U64 curBytes = mTotalCachedBytes.load(std::memory_order_relaxed);
                    if (curBytes <= lowWater || mEntryCount <= 1u)
                    {
                        mToGo.clear();
                        break;
                    }
                    // Run queued trims before popping later full-delete candidates so actual trimmed bytes count first.
                    if (!trimBatch.empty() &&
                        (!mToGo.back().trimTopMip ||
                         trimBatch.size() >= kTrimBatchSize ||
                         estimatedTrimFreed >= (curBytes - lowWater)))
                    {
                        break;
                    }
                    const EvictPodCandidate cand = mToGo.back();
                    mToGo.pop_back();
                    const auto itVec = mEntriesByUuid.find(cand.ukey);
                    if (itVec == mEntriesByUuid.end())
                    {
                        continue;
                    }
                    auto& vec = itVec->second;
                    for (std::size_t ei = 0u; ei < vec.size(); ++ei)
                    {
                        // Unless it has been used or written again since.
                        if (vec[ei].sessionLruTick == cand.sessionLruTick &&
                            vec[ei].diskWriteTime == cand.diskWriteTime &&
                            vec[ei].diskBytes == cand.diskBytes)
                        {
                            if (cand.trimTopMip)
                            {
                                if (!vec[ei].topMipUsedThisSession &&
                                    std::max(vec[ei].targetW, vec[ei].targetH) >= 2048u &&
                                    vec[ei].formatVersion != static_cast<U8>(kCacheVersionV1))
                                {
                                    trimBatch.emplace_back(cand, vec[ei].filePath);
                                    estimatedTrimFreed += (cand.diskBytes * 3u) / 4u;
                                }
                                break;
                            }
                            if (vec[ei].isDownload())
                            {
                                evictedDownloadKeys.push_back(cand.ukey);
                                if (cand.turn == Turn::Spare)
                                {
                                    ++spareDownloadsDeleted;
                                }
                            }
                            pathsToDelete.push_back(vec[ei].filePath);
                            discountLocked(vec[ei]);
                            vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(ei));
                            if (vec.empty())
                            {
                                mEntriesByUuid.erase(itVec);
                            }
                            break;
                        }
                    }
                }
            }
            catch (...)
            {
            }
            bool trimmedAny = false;
            for (const auto& [cand, oldPath] : trimBatch)
            {
                if (mTotalCachedBytes <= lowWater) break;
                if (trimV2TopMipCandidate(rootDir, cand, oldPath))
                {
                    trimmedAny = true;
                }
            }
            for (const auto& ukey : evictedDownloadKeys)
            {
                eraseDownloadFromReadCache(ukey);
            }
            for (const auto& delPath : pathsToDelete)
            {
                (void)firedodoDeleteFileExtendedW(delPath);
            }
            mThrownOutTotal.fetch_add(pathsToDelete.size(), std::memory_order_relaxed);
            if (spareDownloadsDeleted != 0u)
            {
                mDownloadsThrownOutSpare.fetch_add(spareDownloadsDeleted, std::memory_order_relaxed);
            }
            if (mTotalCachedBytes <= lowWater)
            {
                mToGo.clear();
            }
            more = !mToGo.empty() || (maxBytes > 0u && mTotalCachedBytes > maxBytes && (!pathsToDelete.empty() || trimmedAny));
            return more;
        }

        ReadResult readAndValidateFile(
            const std::wstring& filePath,
            const U8 expectedUuid[16],
            U64 textureKey,
            EncodedWorldTexturePayload& outPayload,
            U16& outFullW,
            U16& outFullH,
            U32 maxExtent = kDirectNativeWorldTexDim,
            U32* outDiskMaxDim = nullptr,
            bool* outSlicedOnRead = nullptr) noexcept
        {
            if (outDiskMaxDim) *outDiskMaxDim = 0u;
            if (outSlicedOnRead) *outSlicedOnRead = false;
            const std::wstring extPath = firedodoToExtendedWin32PathW(filePath);
            if (extPath.empty())
            {
                return ReadResult::Missing;
            }
            HANDLE hFile = ::CreateFileW(
                extPath.c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_SEQUENTIAL_SCAN,
                nullptr);
            if (hFile == INVALID_HANDLE_VALUE)
            {
                return ReadResult::Missing;
            }
            const auto tReadStart = std::chrono::steady_clock::now();
            struct ReadTimerGuard
            {
                FiredodoD3D12DiskBcnCacheImpl* self;
                std::chrono::steady_clock::time_point t0;
                ~ReadTimerGuard() noexcept
                {
                    const U64 elapsedUs = static_cast<U64>(
                        std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - t0).count());
                    self->recordDiskReadTimingUs(elapsedUs);
                }
            } readTimerGuard{this, tReadStart};

            auto rejectCorrupt = [&](const char* reason) noexcept -> ReadResult {
                if (hFile != INVALID_HANDLE_VALUE)
                {
                    ::CloseHandle(hFile);
                    hFile = INVALID_HANDLE_VALUE;
                }
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=" << reason
                                     << " key=" << textureKey << LL_ENDL;
                return ReadResult::Corrupt;
            };

            LARGE_INTEGER fileSizeLi{};
            if (!::GetFileSizeEx(hFile, &fileSizeLi) ||
                fileSizeLi.QuadPart <= static_cast<LONGLONG>(sizeof(D3D12BcnCacheHeader)) ||
                fileSizeLi.QuadPart > static_cast<LONGLONG>(32LL * 1024LL * 1024LL))
            {
                return rejectCorrupt("badSize");
            }
            const U64 fileSize = static_cast<U64>(fileSizeLi.QuadPart);

            static thread_local std::vector<U8> sTightReadScratch;
            constexpr U64 kInitialReadChunk = 65536ull;
            const U64 initialBytes = std::min<U64>(fileSize, kInitialReadChunk);
            try
            {
                if (sTightReadScratch.size() < initialBytes)
                {
                    sTightReadScratch.resize(static_cast<std::size_t>(initialBytes));
                }
            }
            catch (...)
            {
                ::CloseHandle(hFile);
                return ReadResult::Missing;
            }

            DWORD bytesReadInit = 0u;
            if (!::ReadFile(hFile, sTightReadScratch.data(), static_cast<DWORD>(initialBytes), &bytesReadInit, nullptr) ||
                bytesReadInit != static_cast<DWORD>(initialBytes))
            {
                return rejectCorrupt("shortHeader");
            }

            D3D12BcnCacheHeader hdr{};
            std::memcpy(&hdr, sTightReadScratch.data(), sizeof(hdr));

            const DXGI_FORMAT fmt = static_cast<DXGI_FORMAT>(hdr.dxgiFormat);
            const bool isV1 = (hdr.version == kCacheVersionV1);
            const bool isV2 = (hdr.version == kCacheVersion);
            const U64 mipTableBytes = isV2 ? (static_cast<U64>(hdr.mipCount) * sizeof(D3D12BcnV2MipDesc)) : 0ull;
            const U64 expectedFileSize =
                static_cast<U64>(sizeof(hdr)) + mipTableBytes + static_cast<U64>(hdr.tightPayloadBytes);
            const bool headerValid =
                hdr.magic == 0x314E43424F444F46ULL &&
                (isV1 || isV2) &&
                hdr.encoderRevision == kEncoderRevision &&
                std::memcmp(hdr.assetUuid, expectedUuid, 16u) == 0 &&
                isCacheableFormat(fmt) &&
                hdr.targetW >= 64u && hdr.targetH >= 64u &&
                hdr.targetW <= kDirectNativeWorldTexDim && hdr.targetH <= kDirectNativeWorldTexDim &&
                (hdr.targetW & 3u) == 0u && (hdr.targetH & 3u) == 0u &&
                hdr.mipCount >= 1u && hdr.mipCount <= kDirectNativeWorldTexMipCapacity &&
                hdr.tightPayloadBytes > 0u &&
                (!isV2 || (hdr.reserved0 == (kFiredodoBcnV2FlagSmallestFirst | kFiredodoBcnV2FlagRawDeflate) &&
                           hdr.reserved1 == mipTableBytes &&
                           sizeof(hdr) + mipTableBytes <= initialBytes)) &&
                expectedFileSize == fileSize;
            if (!headerValid)
            {
                return rejectCorrupt("badHeader");
            }

            const bool isBc7Fmt =
                (fmt == DXGI_FORMAT_BC7_UNORM) ||
                (fmt == DXGI_FORMAT_BC7_UNORM_SRGB);
            const bool isBc7OrRgba8 =
                isBc7Fmt ||
                (fmt == DXGI_FORMAT_R8G8B8A8_UNORM) ||
                (fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
            if (isBc7OrRgba8 && (hdr.metaFlags & kFiredodoBcnMetaFlagAlphaClassKnown) == 0u)
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                return ReadResult::Missing;
            }
            constexpr U8 kFiredodoBcnMetaAnyAlphaMask =
                kFiredodoBcnMetaFlagHasSemiTransparentPixels |
                kFiredodoBcnMetaFlagHasAlphaMaskPixels |
                kFiredodoBcnMetaFlagIsFullyTransparentTex;
            if ((hdr.metaFlags & kFiredodoBcnMetaAnyAlphaMask) != 0u &&
                (hdr.metaFlags & kFiredodoBcnMetaFlagZeroAlphaRgbPreserved) == 0u)
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                return ReadResult::Missing;
            }
            if ((hdr.metaFlags & kFiredodoBcnMetaFlagHasAlphaMaskPixels) != 0u &&
                (hdr.metaFlags & kFiredodoBcnMetaFlagStrictAlphaMaskV2) == 0u)
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                return ReadResult::Missing;
            }
            const bool keepBc7Material =
                ((hdr.metaFlags & kFiredodoBcnMetaFlagPreserveBc7Material) != 0u) ||
                firedodoBcnCacheWantsBc7MaterialQuality(textureKey);
            if (isBc7Fmt &&
                firedodoOpaqueBc1Preferred() &&
                (hdr.metaFlags & kFiredodoBcnMetaAnyAlphaMask) == 0u &&
                !keepBc7Material)
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                return ReadResult::Missing;
            }

            const D3D12WorldTexUploadLayout fullLayout = computeD3D12WorldTexUploadLayout(
                hdr.targetW, hdr.targetH, fmt, hdr.mipCount);
            if (fullLayout.mipCount != hdr.mipCount)
            {
                return rejectCorrupt("badMipLayout");
            }
            if (outDiskMaxDim) *outDiskMaxDim = std::max<U32>(hdr.targetW, hdr.targetH);

            if (isV1)
            {
                std::size_t expectedTightBytes = 0u;
                for (U32 mip = 0u; mip < fullLayout.mipCount; ++mip)
                {
                    expectedTightBytes +=
                        static_cast<std::size_t>(fullLayout.mips[mip].rowCount) * fullLayout.mips[mip].rawRowBytes;
                }
                if (expectedTightBytes != hdr.tightPayloadBytes)
                {
                    return rejectCorrupt("badMipLayout");
                }
                if (fileSize > initialBytes)
                {
                    try
                    {
                        if (sTightReadScratch.size() < fileSize)
                        {
                            sTightReadScratch.resize(static_cast<std::size_t>(fileSize));
                        }
                    }
                    catch (...)
                    {
                        ::CloseHandle(hFile);
                        return ReadResult::Missing;
                    }
                    const DWORD rem = static_cast<DWORD>(fileSize - initialBytes);
                    DWORD gotRem = 0u;
                    const BOOL okRem = ::ReadFile(hFile, sTightReadScratch.data() + initialBytes, rem, &gotRem, nullptr);
                    ::CloseHandle(hFile);
                    hFile = INVALID_HANDLE_VALUE;
                    if (!okRem || gotRem != rem)
                    {
                        return rejectCorrupt("shortPayload");
                    }
                }
                else
                {
                    ::CloseHandle(hFile);
                    hFile = INVALID_HANDLE_VALUE;
                }

                const U8* const v1PayloadPtr = sTightReadScratch.data() + sizeof(hdr);
                const U64 actualHash = computeCacheHash64(hdr, v1PayloadPtr, hdr.tightPayloadBytes);
                if (actualHash != hdr.hash64)
                {
                    return rejectCorrupt("hashMismatch");
                }

                try
                {
                    outPayload.encodedBytes.assign(fullLayout.totalUploadBytes, 0u);
                }
                catch (...)
                {
                    return ReadResult::Missing;
                }
                std::size_t srcOff = 0u;
                for (U32 mip = 0u; mip < fullLayout.mipCount; ++mip)
                {
                    const auto& mipInfo = fullLayout.mips[mip];
                    U8* dstSlice = outPayload.encodedBytes.data() + mipInfo.uploadOffset;
                    if (mipInfo.rowPitch == mipInfo.rawRowBytes)
                    {
                        const std::size_t span = static_cast<std::size_t>(mipInfo.rowCount) * mipInfo.rawRowBytes;
                        std::memcpy(dstSlice, v1PayloadPtr + srcOff, span);
                        srcOff += span;
                    }
                    else
                    {
                        for (U32 r = 0u; r < mipInfo.rowCount; ++r)
                        {
                            std::memcpy(
                                dstSlice + static_cast<std::size_t>(r) * mipInfo.rowPitch,
                                v1PayloadPtr + srcOff,
                                mipInfo.rawRowBytes);
                            srcOff += mipInfo.rawRowBytes;
                        }
                    }
                }
                outPayload.textureKey = textureKey;
                outPayload.cappedSrcExtent = hdr.cappedSrcExtent
                    ? static_cast<U32>(hdr.cappedSrcExtent)
                    : std::max<U32>(hdr.targetW, hdr.targetH);
                outPayload.targetW = hdr.targetW;
                outPayload.targetH = hdr.targetH;
                outPayload.chosenFormat = fmt;
                outPayload.mipCount = fullLayout.mipCount;
                outPayload.totalGpuBytes = fullLayout.totalGpuBytes;
                outPayload.hasAlphaMaskPixels = (hdr.metaFlags & kFiredodoBcnMetaFlagHasAlphaMaskPixels) != 0u;
                outPayload.hasSemiTransparentPixels =
                    ((hdr.metaFlags & kFiredodoBcnMetaFlagHasSemiTransparentPixels) != 0u) ||
                    (fmt == DXGI_FORMAT_BC3_UNORM) ||
                    (fmt == DXGI_FORMAT_BC3_UNORM_SRGB);
                outPayload.isFullyTransparentTex =
                    ((hdr.metaFlags & kFiredodoBcnMetaFlagIsFullyTransparentTex) != 0u) &&
                    (hdr.targetW > 64u) &&
                    (hdr.targetH > 64u) &&
                    (outPayload.cappedSrcExtent > 64u);
                outFullW = hdr.fullWidth;
                outFullH = hdr.fullHeight;
                tryEnqueueV1MigrationAsync(
                    extPath, hdr, fmt, fullLayout.totalGpuBytes, v1PayloadPtr, hdr.tightPayloadBytes, fileSize);
                return ReadResult::Hit;
            }

            // Format v2: smallest mip first, per-mip raw-deflate zlib-ng, per-mip XXH3-64 integrity hash.
            std::array<D3D12BcnV2MipDesc, kDirectNativeWorldTexMipCapacity> descs{};
            std::memcpy(descs.data(), sTightReadScratch.data() + sizeof(hdr), static_cast<std::size_t>(mipTableBytes));
            if (computeV2HeaderHash64(hdr, descs.data(), static_cast<std::size_t>(mipTableBytes)) != hdr.hash64)
            {
                return rejectCorrupt("v2HeaderHash");
            }

            U64 sumStoredBytes = 0u;
            for (U32 diskIdx = 0u; diskIdx < fullLayout.mipCount; ++diskIdx)
            {
                const U32 logicalMip = (fullLayout.mipCount - 1u) - diskIdx;
                const std::size_t expectedRaw =
                    static_cast<std::size_t>(fullLayout.mips[logicalMip].rowCount) * fullLayout.mips[logicalMip].rawRowBytes;
                const U32 rawLen = descs[diskIdx].flagsAndRaw & kFiredodoBcnV2MipRawBytesMask;
                const bool isComp = (descs[diskIdx].flagsAndRaw & kFiredodoBcnV2MipCompressedBit) != 0u;
                if (rawLen != expectedRaw || descs[diskIdx].storedBytes == 0u ||
                    descs[diskIdx].storedBytes > rawLen || (!isComp && descs[diskIdx].storedBytes != rawLen))
                {
                    return rejectCorrupt("v2BadMipDesc");
                }
                sumStoredBytes += descs[diskIdx].storedBytes;
            }
            if (sumStoredBytes != hdr.tightPayloadBytes)
            {
                return rejectCorrupt("v2BadMipSum");
            }

            // Compute exact mip prefix needed for maxExtent (matches sliceEncodedWorldTexturePayloadTopMips).
            U32 dropMips = 0u;
            const U32 fullMaxDim = std::max<U32>(hdr.targetW, hdr.targetH);
            if (maxExtent > 0u && fullMaxDim > maxExtent)
            {
                while (dropMips + 1u < fullLayout.mipCount)
                {
                    const U32 nextW = std::max<U32>(1u, static_cast<U32>(hdr.targetW) >> (dropMips + 1u));
                    const U32 nextH = std::max<U32>(1u, static_cast<U32>(hdr.targetH) >> (dropMips + 1u));
                    if (std::max(nextW, nextH) < 64u) break;
                    if (((nextW & 3u) != 0u) || ((nextH & 3u) != 0u)) break;
                    ++dropMips;
                    if (std::max(nextW, nextH) <= maxExtent) break;
                }
            }
            const U32 needMips = fullLayout.mipCount - dropMips;
            U64 prefixStoredBytes = 0u;
            for (U32 diskIdx = 0u; diskIdx < needMips; ++diskIdx)
            {
                prefixStoredBytes += descs[diskIdx].storedBytes;
            }
            const U64 needFileBytes = static_cast<U64>(sizeof(hdr)) + mipTableBytes + prefixStoredBytes;
            if (needFileBytes > initialBytes)
            {
                try
                {
                    if (sTightReadScratch.size() < needFileBytes)
                    {
                        sTightReadScratch.resize(static_cast<std::size_t>(needFileBytes));
                    }
                }
                catch (...)
                {
                    ::CloseHandle(hFile);
                    return ReadResult::Missing;
                }
                const DWORD rem = static_cast<DWORD>(needFileBytes - initialBytes);
                DWORD gotRem = 0u;
                const BOOL okRem = ::ReadFile(hFile, sTightReadScratch.data() + initialBytes, rem, &gotRem, nullptr);
                ::CloseHandle(hFile);
                hFile = INVALID_HANDLE_VALUE;
                if (!okRem || gotRem != rem)
                {
                    return rejectCorrupt("v2ShortPayload");
                }
            }
            else
            {
                ::CloseHandle(hFile);
                hFile = INVALID_HANDLE_VALUE;
            }

            if (hdr.tightPayloadBytes > prefixStoredBytes)
            {
                mV2PrefixBytesSkippedTotal.fetch_add(
                    static_cast<U64>(hdr.tightPayloadBytes) - prefixStoredBytes, std::memory_order_relaxed);
            }

            const U32 outW = std::max<U32>(1u, static_cast<U32>(hdr.targetW) >> dropMips);
            const U32 outH = std::max<U32>(1u, static_cast<U32>(hdr.targetH) >> dropMips);
            const D3D12WorldTexUploadLayout outLayout = computeD3D12WorldTexUploadLayout(outW, outH, fmt, needMips);
            if (outLayout.mipCount != needMips || outLayout.totalUploadBytes == 0u)
            {
                return rejectCorrupt("v2BadOutLayout");
            }
            try
            {
                outPayload.encodedBytes.assign(outLayout.totalUploadBytes, 0u);
            }
            catch (...)
            {
                return ReadResult::Missing;
            }

            static thread_local ThreadLocalInflater sInflater;
            static thread_local std::vector<U8> sInflateScratch;

            std::size_t storedCursor = static_cast<std::size_t>(sizeof(hdr) + mipTableBytes);
            for (U32 diskIdx = 0u; diskIdx < needMips; ++diskIdx)
            {
                const auto& desc = descs[diskIdx];
                const U32 rawLen = desc.flagsAndRaw & kFiredodoBcnV2MipRawBytesMask;
                const bool isComp = (desc.flagsAndRaw & kFiredodoBcnV2MipCompressedBit) != 0u;
                const U8* storedPtr = sTightReadScratch.data() + storedCursor;
                storedCursor += desc.storedBytes;

                const U8* rawPtr = storedPtr;
                if (isComp)
                {
                    try
                    {
                        if (sInflateScratch.size() < rawLen)
                        {
                            sInflateScratch.resize(rawLen);
                        }
                    }
                    catch (...)
                    {
                        return ReadResult::Missing;
                    }
                    if (!sInflater.ensure())
                    {
                        return rejectCorrupt("v2InflateInit");
                    }
                    sInflater.zs.next_in = const_cast<Bytef*>(storedPtr);
                    sInflater.zs.avail_in = static_cast<uInt>(desc.storedBytes);
                    sInflater.zs.next_out = sInflateScratch.data();
                    sInflater.zs.avail_out = static_cast<uInt>(rawLen);
                    const int rc = ::inflate(&sInflater.zs, Z_FINISH);
                    if (rc != Z_STREAM_END || sInflater.zs.total_out != rawLen)
                    {
                        return rejectCorrupt("v2InflateFail");
                    }
                    rawPtr = sInflateScratch.data();
                }

                if (HBXXH64::digest(rawPtr, rawLen) != desc.rawHash64)
                {
                    return rejectCorrupt("v2MipHash");
                }

                const U32 outMip = (needMips - 1u) - diskIdx;
                const auto& mipInfo = outLayout.mips[outMip];
                U8* dstSlice = outPayload.encodedBytes.data() + mipInfo.uploadOffset;
                if (mipInfo.rowPitch == mipInfo.rawRowBytes)
                {
                    std::memcpy(dstSlice, rawPtr, rawLen);
                }
                else
                {
                    std::size_t srcRowOff = 0u;
                    for (U32 r = 0u; r < mipInfo.rowCount; ++r)
                    {
                        std::memcpy(
                            dstSlice + static_cast<std::size_t>(r) * mipInfo.rowPitch,
                            rawPtr + srcRowOff,
                            mipInfo.rawRowBytes);
                        srcRowOff += mipInfo.rawRowBytes;
                    }
                }
            }

            U32 cappedExtent = hdr.cappedSrcExtent ? static_cast<U32>(hdr.cappedSrcExtent) : fullMaxDim;
            const U32 outMaxDim = std::max(outW, outH);
            if (dropMips > 0u)
            {
                if (cappedExtent > outMaxDim) cappedExtent = outMaxDim;
                if (outSlicedOnRead) *outSlicedOnRead = true;
                mWarmSlicedTotal.fetch_add(1u, std::memory_order_relaxed);
                if (fullLayout.totalGpuBytes > outLayout.totalGpuBytes)
                {
                    mWarmSliceSavedBytesTotal.fetch_add(
                        static_cast<U64>(fullLayout.totalGpuBytes - outLayout.totalGpuBytes),
                        std::memory_order_relaxed);
                }
            }

            outPayload.textureKey = textureKey;
            outPayload.cappedSrcExtent = cappedExtent;
            outPayload.targetW = outW;
            outPayload.targetH = outH;
            outPayload.chosenFormat = fmt;
            outPayload.mipCount = outLayout.mipCount;
            outPayload.totalGpuBytes = outLayout.totalGpuBytes;
            outPayload.hasAlphaMaskPixels = (hdr.metaFlags & kFiredodoBcnMetaFlagHasAlphaMaskPixels) != 0u;
            outPayload.hasSemiTransparentPixels =
                ((hdr.metaFlags & kFiredodoBcnMetaFlagHasSemiTransparentPixels) != 0u) ||
                (fmt == DXGI_FORMAT_BC3_UNORM) ||
                (fmt == DXGI_FORMAT_BC3_UNORM_SRGB);
            outPayload.isFullyTransparentTex =
                ((hdr.metaFlags & kFiredodoBcnMetaFlagIsFullyTransparentTex) != 0u) &&
                (hdr.targetW > 64u) &&
                (hdr.targetH > 64u) &&
                (outPayload.cappedSrcExtent > 64u);
            outFullW = hdr.fullWidth;
            outFullH = hdr.fullHeight;
            mV2ReadsTotal.fetch_add(1u, std::memory_order_relaxed);
            return ReadResult::Hit;
        }

        void ensureReadersStartedLocked() noexcept
        {
            if (mReadersStarted) return;
            mStopReaders = false;
            try
            {
                for (std::size_t i = 0u; i < mReaderThreads.size(); ++i)
                {
                    mReaderThreads[i] = std::thread([this]() noexcept { readerWorkerProc(); });
                }
                mReadersStarted = true;
            }
            catch (...)
            {
                mStopReaders = true;
                mReadCv.notify_all();
                mShardScanCv.notify_all();
                for (auto& t : mReaderThreads)
                {
                    if (t.joinable()) t.join();
                }
                mReadersStarted = false;
            }
        }

        bool ensureCompressorsStartedLocked() noexcept
        {
            if (mCompressorsStarted) return true;
            try
            {
                for (std::size_t i = 0u; i < mCompressThreads.size(); ++i)
                {
                    mCompressThreads[i] = std::thread([this]() noexcept { compressWorkerLoop(); });
                }
                mCompressorsStarted = true;
            }
            catch (...)
            {
                mStopCompressors = true;
                mCompressCv.notify_all();
                for (auto& t : mCompressThreads)
                {
                    if (t.joinable()) t.join();
                }
                mCompressorsStarted = false;
            }
            return mCompressorsStarted;
        }

        bool ensureWriterStartedLocked() noexcept
        {
            if (mWriterStarted) return true;
            try
            {
                mWriterThread = std::thread([this]() noexcept { writerWorkerLoop(); });
                mWriterStarted = true;
            }
            catch (...)
            {
            }
            return mWriterStarted;
        }

        void readerWorkerProc() noexcept
        {
            for (;;)
            {
                WarmReadJob job;
                bool hasJob = false;
                std::wstring rootDir;
                U64 rootGen = 0u;
                {
                    std::unique_lock<std::mutex> lock(mMutex);
                    if (mStopReaders)
                    {
                        return;
                    }
                    if (!mReadQueue.empty())
                    {
                        if (firedodoIsWorldTexStagingNearCapacity())
                        {
                            // Pause disk reads briefly while main-thread drain catches up so reader
                            // threads never thrash SSD and drop read payloads in a retry storm.
                            mReadCv.wait_for(lock, std::chrono::milliseconds(8));
                            continue;
                        }
                        job = std::move(mReadQueue.front());
                        mReadQueue.pop_front();
                        ++mReadQueueHeadSeq;
                        const auto itQ = mQueuedReadSeqByKey.find(job.textureKey);
                        if (itQ != mQueuedReadSeqByKey.end() && itQ->second < mReadQueueHeadSeq)
                        {
                            mQueuedReadSeqByKey.erase(itQ);
                        }
                        hasJob = true;
                        rootDir = mRootDir;
                        rootGen = mRootDirGeneration;
                    }
                    else if (!mRootDir.empty() && mNextStartupShard.load(std::memory_order_relaxed) < 256u)
                    {
                        rootDir = mRootDir;
                        rootGen = mRootDirGeneration;
                    }
                    else
                    {
                        mReadCv.wait(lock, [this]() noexcept {
                            return mStopReaders ||
                                   !mReadQueue.empty() ||
                                   (!mRootDir.empty() && mNextStartupShard.load(std::memory_order_relaxed) < 256u);
                        });
                        continue;
                    }
                }

                const std::shared_lock<std::shared_mutex> files(mFilesMutex);
                if (!hasJob)
                {
                    const U32 shardIdx = mNextStartupShard.fetch_add(1u, std::memory_order_relaxed);
                    if (shardIdx < 256u)
                    {
                        scanSingleShardOnWorker(rootDir, rootGen, static_cast<U8>(shardIdx));
                    }
                    continue;
                }

                const U32 pressureCap = mPressureMaxDim.load(std::memory_order_relaxed);
                const U32 goalCap = (job.goalDim > 0u)
                    ? std::clamp<U32>(job.goalDim, 256u, kDirectNativeWorldTexDim)
                    : kDirectNativeWorldTexDim;
                const U32 sliceTarget = std::clamp<U32>(
                    std::min<U32>(goalCap, pressureCap), 256u, kDirectNativeWorldTexDim);
                const U32 preReadSkipExtent = (job.goalDim > 0u)
                    ? std::min<U32>(job.goalDim, sliceTarget)
                    : sliceTarget;

                U32 currentResidentExtent = 0u;
                {
                    WorldTexStagedMirrorInfo mirrorInfo{};
                    if (queryWorldTexStagedMirror(job.textureKey, mirrorInfo) && mirrorInfo.stagedOrResident)
                    {
                        const bool curIsBc5 = (mirrorInfo.format == static_cast<U16>(DXGI_FORMAT_BC5_UNORM));
                        if (curIsBc5 == job.wantBc5 && mirrorInfo.srcExtent > 0u)
                        {
                            currentResidentExtent = std::max(mirrorInfo.maxDim, mirrorInfo.srcExtent);
                            if (currentResidentExtent >= preReadSkipExtent)
                            {
                                invalidateWarmHold(job.textureKey);
                                continue;
                            }
                        }
                    }
                }

                DiskBcnUuidKey16 ukey{};
                ukey.bytes = job.assetUuid;
                const U8 missBit = job.wantBc5 ? 2u : 1u;

                if (job.needsWorkerLookup || job.candidatePaths.empty())
                {
                    scanSingleShardOnWorker(rootDir, rootGen, job.assetUuid[0]);
                    std::lock_guard<std::mutex> lock(mMutex);
                    const bool wantBc7Material = firedodoBcnCacheWantsBc7MaterialQuality(job.textureKey);
                    collectCandidatePathsLocked(
                        ukey, job.goalDim, job.wantBc5, false, 0u, 0u, currentResidentExtent, job.candidatePaths, wantBc7Material);
                    if (job.candidatePaths.empty())
                    {
                        if (!hasAnySameChannelClassLocked(ukey, job.wantBc5))
                        {
                            recordNegativeMissAtomic(job.assetUuid.data(), missBit);
                            mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                        }
                        invalidateWarmHold(job.textureKey);
                        continue;
                    }
                }

                EncodedWorldTexturePayload payload;
                U16 fullW = 0u, fullH = 0u;
                U32 diskMaxDim = 0u;
                bool slicedOnRead = false;
                std::wstring hitPath;
                bool loadedOk = false;
                bool skippedLowerResident = false;
                for (const auto& candidatePath : job.candidatePaths)
                {
                    const ReadResult res = readAndValidateFile(
                        candidatePath, job.assetUuid.data(), job.textureKey, payload, fullW, fullH,
                        sliceTarget, &diskMaxDim, &slicedOnRead);
                    if (res == ReadResult::Hit)
                    {
                        if (currentResidentExtent > 0u &&
                            payload.targetW <= currentResidentExtent &&
                            payload.targetH <= currentResidentExtent)
                        {
                            skippedLowerResident = true;
                            continue;
                        }
                        hitPath = candidatePath;
                        loadedOk = true;
                        break;
                    }
                }

                if (!loadedOk)
                {
                    const std::lock_guard<std::mutex> lock(mHoldsMutex);
                    if (skippedLowerResident)
                    {
                        mActiveWarmHolds.erase(job.textureKey);
                    }
                    else
                    {
                        const auto itHold = mActiveWarmHolds.find(job.textureKey);
                        if (itHold != mActiveWarmHolds.end())
                        {
                            itHold->second.inFlight = false;
                            itHold->second.failed = true;
                            itHold->second.expiresAt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                        }
                        mMissesTotal.fetch_add(1u, std::memory_order_relaxed);
                    }
                    continue;
                }

                mHitsTotal.fetch_add(1u, std::memory_order_relaxed);

                if (diskMaxDim == 0u) diskMaxDim = std::max(payload.targetW, payload.targetH);
                const U32 diskTotalGpuBytes = payload.totalGpuBytes;
                const DXGI_FORMAT diskFormat = payload.chosenFormat;
                if (diskMaxDim >= 2048u)
                {
                    mWarm2048Reads.fetch_add(1u, std::memory_order_relaxed);
                }

                // Legacy v1 files were read in full; slice top mips here. v2 files were already prefix-read to sliceTarget.
                if (!slicedOnRead && sliceTarget < kDirectNativeWorldTexDim)
                {
                    if (currentResidentExtent >= sliceTarget)
                    {
                        touchEntryByUuidAndPath(ukey, hitPath, false);
                        invalidateWarmHold(job.textureKey);
                        continue;
                    }
                    if (std::max(payload.targetW, payload.targetH) > sliceTarget)
                    {
                        const U32 beforeGpuBytes = payload.totalGpuBytes;
                        if (sliceEncodedWorldTexturePayloadTopMips(payload, sliceTarget) > 0u)
                        {
                            mWarmSlicedTotal.fetch_add(1u, std::memory_order_relaxed);
                            if (beforeGpuBytes > payload.totalGpuBytes)
                            {
                                mWarmSliceSavedBytesTotal.fetch_add(
                                    static_cast<U64>(beforeGpuBytes - payload.totalGpuBytes),
                                    std::memory_order_relaxed);
                            }
                        }
                    }
                }
                const U32 finalMaxDim = std::max(payload.targetW, payload.targetH);
                const bool usedTopMip2048 = (diskMaxDim >= 2048u && finalMaxDim >= 2048u);
                touchEntryByUuidAndPath(ukey, hitPath, usedTopMip2048);
                if (usedTopMip2048)
                {
                    mWarm2048UsedTopMip.fetch_add(1u, std::memory_order_relaxed);
                }
                recordVisitTraceEvent(
                    rootDir, job.assetUuid.data(), diskTotalGpuBytes,
                    static_cast<U16>(std::min<U32>(diskMaxDim, 65535u)),
                    static_cast<U16>(std::min<U32>(finalMaxDim, 65535u)),
                    diskFormat, VisitEventKind::WarmRead);

                PendingWorldTexStagingItem stageItem{};
                stageItem.payload = std::move(payload);
                stageItem.warmAssetUuid = job.assetUuid;
                stageItem.warmFullW = fullW;
                stageItem.warmFullH = fullH;
                stageItem.enqueueEpoch = firedodoLoadAsyncWorldTexGlobalEpoch();
                stageItem.isWarmDiskCacheCommit = true;
                stageItem.previewOnly = false;
                const bool queuedOk = enqueuePendingWorldTexStaging(std::move(stageItem));

                {
                    const std::lock_guard<std::mutex> lock(mHoldsMutex);
                    const auto itHold = mActiveWarmHolds.find(job.textureKey);
                    if (itHold != mActiveWarmHolds.end())
                    {
                        if (queuedOk)
                        {
                            // Keep hold inFlight until drainPendingWorldTexStagingLocked actually
                            // commits the slot into directPresentWorldTexKeyToSlotIdx.
                            itHold->second.inFlight = true;
                            itHold->second.failed = false;
                            itHold->second.expiresAt = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                        }
                        else
                        {
                            // Staging queue transiently rejected the warm payload: hold briefly so
                            // main-thread frames do not immediately re-enqueue a 60 Hz SSD retry storm.
                            itHold->second.inFlight = false;
                            itHold->second.failed = true;
                            itHold->second.expiresAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
                        }
                    }
                }
            }
        }

        void compressWorkerLoop() noexcept
        {
            ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            constexpr std::size_t kMaxQueuedWriteJobs = 1024u;
            constexpr U64 kMaxQueuedWriteBytes = 128ull * 1024ull * 1024ull;
            for (;;)
            {
                AsyncTightWriteJob job;
                {
                    std::unique_lock<std::mutex> clock(mCompressMutex);
                    mCompressCv.wait(clock, [this]() noexcept {
                        return mStopCompressors || !mCompressQueue.empty();
                    });
                    if (mCompressQueue.empty())
                    {
                        if (mStopCompressors) return;
                        continue;
                    }
                    job = std::move(mCompressQueue.front());
                    mCompressQueue.pop_front();
                    mCompressQueuedBytes -= std::min<U64>(mCompressQueuedBytes, job.tightBytes.size());
                }

                CompressedWriteJob cjob{};
                if (!compressToV2Blob(
                        job.assetUuid.data(),
                        job.chosenFormat,
                        job.targetW,
                        job.targetH,
                        job.cappedSrcExtent,
                        job.fullWidth,
                        job.fullHeight,
                        job.mipCount,
                        job.metaFlags,
                        job.unpaddedGpuBytes,
                        job.tightBytes.data(),
                        job.tightBytes.size(),
                        cjob))
                {
                    continue;
                }
                cjob.isV1Migration = job.isV1Migration;
                cjob.v1OriginalDiskBytes = job.v1OriginalDiskBytes;
                std::vector<U8>().swap(job.tightBytes);

                bool queued = false;
                try
                {
                    std::lock_guard<std::mutex> wlock(mWriteMutex);
                    if (!mStopWriter && ensureWriterStartedLocked())
                    {
                        if (mWriteQueue.size() < kMaxQueuedWriteJobs &&
                            (mWriteQueuedBytes + cjob.bodyBlob.size()) <= kMaxQueuedWriteBytes)
                        {
                            mWriteQueuedBytes += cjob.bodyBlob.size();
                            mWriteQueue.push_back(std::move(cjob));
                            mWriteQueueDepth.store(static_cast<U32>(mWriteQueue.size()), std::memory_order_relaxed);
                            recordPeakAtomic(mWriteQueuePeakJobs, static_cast<U64>(mWriteQueue.size()));
                            recordPeakAtomic(mWriteQueuePeakBytes, mWriteQueuedBytes);
                            queued = true;
                        }
                        else if (!cjob.isV1Migration)
                        {
                            mWritesDroppedTotal.fetch_add(1u, std::memory_order_relaxed);
                        }
                    }
                }
                catch (...)
                {
                }
                if (queued) mWriteCv.notify_one();
            }
        }

        void writerWorkerLoop() noexcept
        {
            for (;;)
            {
                CompressedWriteJob job;
                bool hasJob = false;
                bool roomWanted = false;
                {
                    std::unique_lock<std::mutex> wlock(mWriteMutex);
                    mWriteCv.wait(wlock, [this]() noexcept {
                        return mStopWriter || !mWriteQueue.empty() || mRoomWanted;
                    });
                    hasJob = !mWriteQueue.empty();
                    if (hasJob)
                    {
                        job = std::move(mWriteQueue.front());
                        mWriteQueue.pop_front();
                        mWriteQueuedBytes -= std::min<U64>(mWriteQueuedBytes, job.bodyBlob.size());
                        mWriteQueueDepth.store(static_cast<U32>(mWriteQueue.size()), std::memory_order_relaxed);
                    }
                    else if (mStopWriter)
                    {
                        break;
                    }
                    roomWanted = !mStopWriter && std::exchange(mRoomWanted, false);
                }

                if (hasJob)
                {
                    (void)writeCompressedV2Atomic(job);
                }
                // One round at a time, so that writing goes on and the viewer can close in between.
                if (roomWanted && makeRoom()) askForRoom();
                saveSeen(false);
                flushVisitTrace(false);
            }
        }

        static constexpr std::size_t kNegativeMissWays = 4u;
        static constexpr std::size_t kNegativeMissSets = 16384u;
        static constexpr std::size_t kNegativeMissTotalWords = kNegativeMissSets * kNegativeMissWays;

        static std::uint64_t mixNegativeMiss64(std::uint64_t x) noexcept
        {
            x ^= (x >> 30u);
            x *= 0xBF58476D1CE4E5B9ULL;
            x ^= (x >> 27u);
            x *= 0x94D049BB133111EBULL;
            x ^= (x >> 31u);
            return x;
        }

        static void computeNegativeMissAddress(
            const U8 assetUuidBytes[16],
            std::size_t& outBaseWordIdx,
            std::uint64_t& outTag62) noexcept
        {
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
            std::memcpy(&lo, assetUuidBytes, 8u);
            std::memcpy(&hi, assetUuidBytes + 8u, 8u);
            const std::uint64_t h1 = mixNegativeMiss64(lo ^ (hi * 0x9E3779B97F4A7C15ULL));
            const std::uint64_t h2 = mixNegativeMiss64((lo * 0xD6E8FEB86659FD93ULL) ^ hi);
            outBaseWordIdx = static_cast<std::size_t>(h1 & (kNegativeMissSets - 1u)) * kNegativeMissWays;
            outTag62 = (h2 >> 2u) | 1ull;
        }

        bool probeNegativeMissWordsOnly(const U8 assetUuidBytes[16], U8 missBit) const noexcept
        {
            std::size_t baseIdx = 0u;
            std::uint64_t tag62 = 0u;
            computeNegativeMissAddress(assetUuidBytes, baseIdx, tag62);
            for (std::size_t w = 0u; w < kNegativeMissWays; ++w)
            {
                const std::uint64_t word = mNegativeMissWords[baseIdx + w].load(std::memory_order_acquire);
                if ((word >> 2u) == tag62 && (word & static_cast<std::uint64_t>(missBit)) != 0ull)
                {
                    return true;
                }
            }
            return false;
        }

        bool probeNegativeMissLockFree(const U8 assetUuidBytes[16], U8 shardByte, U8 missBit) const noexcept
        {
            if (!mRootReadyAtomic.load(std::memory_order_acquire))
            {
                return false;
            }
            if (mShardScanState[shardByte].load(std::memory_order_acquire) != 2u)
            {
                return false;
            }
            return probeNegativeMissWordsOnly(assetUuidBytes, missBit);
        }

        void recordNegativeMissAtomic(const U8 assetUuidBytes[16], U8 missBit) noexcept
        {
            std::size_t baseIdx = 0u;
            std::uint64_t tag62 = 0u;
            computeNegativeMissAddress(assetUuidBytes, baseIdx, tag62);
            const std::uint64_t bitMask = static_cast<std::uint64_t>(missBit & 3u);
            if (bitMask == 0ull) return;
            for (std::size_t w = 0u; w < kNegativeMissWays; ++w)
            {
                auto& slot = mNegativeMissWords[baseIdx + w];
                std::uint64_t cur = slot.load(std::memory_order_relaxed);
                while ((cur >> 2u) == tag62)
                {
                    const std::uint64_t desired = cur | bitMask;
                    if (desired == cur ||
                        slot.compare_exchange_weak(
                            cur, desired, std::memory_order_release, std::memory_order_relaxed))
                    {
                        return;
                    }
                }
            }
            const std::uint64_t freshWord = (tag62 << 2u) | bitMask;
            for (std::size_t w = 0u; w < kNegativeMissWays; ++w)
            {
                std::uint64_t expectedZero = 0ull;
                if (mNegativeMissWords[baseIdx + w].compare_exchange_strong(
                        expectedZero, freshWord, std::memory_order_release, std::memory_order_relaxed))
                {
                    return;
                }
            }
            const std::size_t victimWay = static_cast<std::size_t>(tag62 & (kNegativeMissWays - 1u));
            mNegativeMissWords[baseIdx + victimWay].store(freshWord, std::memory_order_release);
        }

        void clearNegativeMissAtomic(const U8 assetUuidBytes[16], U8 clearBit) noexcept
        {
            std::size_t baseIdx = 0u;
            std::uint64_t tag62 = 0u;
            computeNegativeMissAddress(assetUuidBytes, baseIdx, tag62);
            const std::uint64_t clearMask = static_cast<std::uint64_t>(clearBit & 3u);
            if (clearMask == 0ull) return;
            for (std::size_t w = 0u; w < kNegativeMissWays; ++w)
            {
                auto& slot = mNegativeMissWords[baseIdx + w];
                std::uint64_t cur = slot.load(std::memory_order_acquire);
                while ((cur >> 2u) == tag62)
                {
                    const std::uint64_t remBits = (cur & 3ull) & (~clearMask);
                    const std::uint64_t desired = (remBits == 0ull) ? 0ull : ((tag62 << 2u) | remBits);
                    if (slot.compare_exchange_weak(
                            cur, desired, std::memory_order_acq_rel, std::memory_order_acquire))
                    {
                        break;
                    }
                }
            }
        }

        void clearAllNegativeMissesAtomic() noexcept
        {
            for (auto& w : mNegativeMissWords)
            {
                w.store(0ull, std::memory_order_relaxed);
            }
            std::atomic_thread_fence(std::memory_order_release);
        }

        // Shared by everybody who reads, writes or deletes files, alone for whoever clears the folder. Taken before any of
        // the others, and only once: what is called with it does not take it again.
        std::shared_mutex mFilesMutex;
        mutable std::mutex mMutex;
        std::condition_variable mReadCv;
        std::condition_variable mShardScanCv;
        std::wstring mRootDir;
        U64 mRootDirGeneration = 0u;
        bool mCacheDisabledCached = false;
        std::atomic<bool> mRootReadyAtomic{false};
        std::atomic<bool> mCacheDisabledAtomic{false};
        std::atomic<U32> mMaxCacheGb{0u}; // 0 = the main thread has not told yet
        // These three for the main thread only: where the slider was last, since when, and the size that counts.
        U32 mLastChosenGb = 0u;
        std::chrono::steady_clock::time_point mLastChosenAt{};
        U32 mCountingGb = 0u;
        std::unordered_map<DiskBcnUuidKey16, std::vector<CacheIndexEntry>, DiskBcnUuidKey16Hash> mEntriesByUuid;
        std::array<std::atomic<std::uint64_t>, kNegativeMissTotalWords> mNegativeMissWords{};
        std::array<std::atomic<U8>, 256> mShardScanState{};
        std::atomic<U32> mNextStartupShard{0u};
        // Changed with mMutex, read without.
        std::atomic<U64> mTotalCachedBytes{0u};
        std::atomic<U64> mDownloadBytes{0u}; // of that, pictures as they were downloaded
        std::atomic<U64> mEntryCount{0u};
        U64 mLruClock = 1u;
        // With a lock of its own, because the drawing asks about it and must not wait for the list of files. Taken last, and
        // nothing is called with it.
        std::mutex mHoldsMutex;
        std::unordered_map<U64, WarmHoldState> mActiveWarmHolds;
        std::deque<WarmReadJob> mReadQueue;
        std::unordered_map<U64, U64> mQueuedReadSeqByKey;
        U64 mReadQueueHeadSeq = 0u;
        std::array<std::thread, kReaderThreadCount> mReaderThreads;
        bool mReadersStarted = false;
        bool mStopReaders = false;

        static constexpr const wchar_t* kSeenFileName = L"\\seen_textures.bin";
        std::mutex mSeenMutex;
        SeenTextures<DiskBcnUuidKey16, DiskBcnUuidKey16Hash> mSeen;
        std::wstring mSeenRoot; // the folder it was read from
        std::chrono::steady_clock::time_point mSeenSavedAt{};
        bool mSeenChanged = false;

        // The writer thread only.
        std::vector<EvictPodCandidate> mToGo;
        U64 mToGoFromRoot = 0u;
        std::atomic<U64> mDownloadsThrownOutSpare{0u};

        WildfireTexturePreviews mPreviews; // in the same folder, but with locks of its own

        enum class VisitEventKind : U8
        {
            WarmRead = 1u,
            WorkerRead = 2u,
            BcnWrite = 3u,
            J2cRead = 4u,
            J2cWrite = 5u
        };

        struct VisitTraceEvent
        {
            U64 timestampSec = 0u;
            U64 uuidHash64 = 0u;
            U32 diskBytes = 0u;
            U16 targetDim = 0u;
            U16 requestedDim = 0u;
            U8 formatCode = 0u;
            U8 eventKind = 0u;
            U16 reserved0 = 0u;
            U32 reserved1 = 0u;
        };
        static_assert(sizeof(VisitTraceEvent) == 32u);

        static bool visitTraceEnabledByEnv() noexcept
        {
            // Opt-in diagnostic trace (set FIREDODO_D3D12_CACHE_VISIT_TRACE=1 or =raw to collect).
            static const bool sEnabled = []() noexcept -> bool {
                const char* raw = std::getenv("FIREDODO_D3D12_CACHE_VISIT_TRACE");
                if (!raw || !*raw) return false;
                return std::strcmp(raw, "0") != 0 && std::strcmp(raw, "off") != 0;
            }();
            return sEnabled;
        }

        static U8 formatCodeOf(DXGI_FORMAT fmt) noexcept
        {
            switch (fmt)
            {
            case DXGI_FORMAT_BC1_UNORM: return 1u;
            case DXGI_FORMAT_BC3_UNORM:
            case DXGI_FORMAT_BC3_UNORM_SRGB: return 2u;
            case DXGI_FORMAT_BC5_UNORM: return 3u;
            case DXGI_FORMAT_BC7_UNORM:
            case DXGI_FORMAT_BC7_UNORM_SRGB: return 4u;
            default: return 0u;
            }
        }

        static bool visitTraceRawModeByEnv() noexcept
        {
            static const bool sRaw = []() noexcept -> bool {
                const char* raw = std::getenv("FIREDODO_D3D12_CACHE_VISIT_TRACE");
                return raw && std::strcmp(raw, "raw") == 0;
            }();
            return sRaw;
        }

        struct VisitDedupState
        {
            U64 lastTimestampSec = 0u;
            U16 maxRequestedDim = 0u;
        };

        void recordVisitTraceEvent(
            const std::wstring& rootDir,
            const U8 assetUuidBytes[16],
            U32 diskBytes,
            U16 targetDim,
            U16 requestedDim,
            DXGI_FORMAT fmt,
            VisitEventKind kind) noexcept
        {
            if (rootDir.empty() || !visitTraceEnabledByEnv() ||
                mVisitTraceReadOnly.load(std::memory_order_acquire))
            {
                return;
            }
            constexpr std::size_t kMaxPendingTraceEvents = 16384u;
            constexpr U64 kDedupWindowSec = 600u; // 10-minute window -> multi-week trace in 32 MiB
            constexpr std::size_t kMaxDedupEntries = 65536u;
            try
            {
                VisitTraceEvent ev{};
                ev.timestampSec = static_cast<U64>(
                    std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count());
                ev.uuidHash64 = HBXXH64::digest(assetUuidBytes, 16u);
                ev.diskBytes = diskBytes;
                ev.targetDim = targetDim;
                ev.requestedDim = requestedDim;
                ev.formatCode = formatCodeOf(fmt);
                ev.eventKind = static_cast<U8>(kind);

                const bool isJ2c = (kind == VisitEventKind::J2cRead || kind == VisitEventKind::J2cWrite);
                const U64 dedupKey = (ev.uuidHash64 & ~1ull) | (isJ2c ? 1ull : 0ull);
                const bool rawMode = visitTraceRawModeByEnv();

                std::lock_guard<std::mutex> lock(mVisitTraceMutex);
                if (mVisitTraceRoot != rootDir)
                {
                    mVisitTracePending.clear();
                    mVisitTraceDedup.clear();
                    mVisitTraceRoot = rootDir;
                    mVisitTraceFlushedAt = std::chrono::steady_clock::now();
                }
                if (!rawMode)
                {
                    const auto it = mVisitTraceDedup.find(dedupKey);
                    if (it != mVisitTraceDedup.end())
                    {
                        const bool withinWindow =
                            ev.timestampSec >= it->second.lastTimestampSec &&
                            (ev.timestampSec - it->second.lastTimestampSec) < kDedupWindowSec;
                        const bool escalatedToTopMip =
                            !isJ2c && requestedDim >= 2048u && it->second.maxRequestedDim < 2048u;
                        if (withinWindow && !escalatedToTopMip)
                        {
                            return;
                        }
                        it->second.lastTimestampSec = ev.timestampSec;
                        it->second.maxRequestedDim = std::max(it->second.maxRequestedDim, requestedDim);
                    }
                    else
                    {
                        if (mVisitTraceDedup.size() >= kMaxDedupEntries)
                        {
                            mVisitTraceDedup.clear();
                        }
                        mVisitTraceDedup.emplace(dedupKey, VisitDedupState{ev.timestampSec, requestedDim});
                    }
                }
                if (mVisitTracePending.size() < kMaxPendingTraceEvents)
                {
                    mVisitTracePending.push_back(ev);
                }
            }
            catch (...)
            {
            }
        }

        void flushVisitTrace(bool evenIfRecent) noexcept
        {
            if (!visitTraceEnabledByEnv() || mVisitTraceReadOnly.load(std::memory_order_acquire))
            {
                return;
            }
            constexpr U64 kMaxTraceFileBytes = 32ull * 1024ull * 1024ull;
            static constexpr char kVisitTraceHeader[16] = {
                'W', 'F', 'V', 'I', 'S', 'I', 'T', '0', '1', '\0', '\0', '\0', '\0', '\0', '\0', '\0'};
            try
            {
                const std::shared_lock<std::shared_mutex> files(mFilesMutex);
                std::vector<VisitTraceEvent> batch;
                std::wstring root;
                {
                    std::lock_guard<std::mutex> lock(mVisitTraceMutex);
                    const auto now = std::chrono::steady_clock::now();
                    if (mVisitTracePending.empty() || mVisitTraceRoot.empty() ||
                        (!evenIfRecent && mVisitTracePending.size() < 4096u &&
                         now - mVisitTraceFlushedAt < std::chrono::minutes(5)))
                    {
                        return;
                    }
                    batch.swap(mVisitTracePending);
                    root = mVisitTraceRoot;
                    mVisitTraceFlushedAt = now;
                }
                const std::wstring curPath = firedodoToExtendedWin32PathW(root + L"\\cache_visits.bin");
                if (curPath.empty()) return;

                HANDLE hFile = ::CreateFileW(
                    curPath.c_str(),
                    FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_DELETE,
                    nullptr,
                    OPEN_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr);
                if (hFile == INVALID_HANDLE_VALUE && ::GetLastError() == ERROR_PATH_NOT_FOUND)
                {
                    if (!firedodoEnsureParentDirectoryTreeW(curPath)) return;
                    hFile = ::CreateFileW(
                        curPath.c_str(),
                        FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_DELETE,
                        nullptr,
                        OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL,
                        nullptr);
                }
                if (hFile == INVALID_HANDLE_VALUE) return;

                LARGE_INTEGER curSize{};
                const bool haveSize = (::GetFileSizeEx(hFile, &curSize) != FALSE);
                if (haveSize && static_cast<U64>(curSize.QuadPart) >= kMaxTraceFileBytes)
                {
                    ::CloseHandle(hFile);
                    const std::wstring prevPath = firedodoToExtendedWin32PathW(root + L"\\cache_visits.prev.bin");
                    (void)::MoveFileExW(curPath.c_str(), prevPath.c_str(), MOVEFILE_REPLACE_EXISTING);
                    hFile = ::CreateFileW(
                        curPath.c_str(),
                        FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_DELETE,
                        nullptr,
                        CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL,
                        nullptr);
                    if (hFile == INVALID_HANDLE_VALUE) return;
                    curSize.QuadPart = 0;
                }

                DWORD written = 0u;
                if (!haveSize || curSize.QuadPart == 0)
                {
                    (void)::WriteFile(hFile, kVisitTraceHeader, sizeof(kVisitTraceHeader), &written, nullptr);
                }
                const DWORD byteCount = static_cast<DWORD>(batch.size() * sizeof(VisitTraceEvent));
                (void)::WriteFile(hFile, batch.data(), byteCount, &written, nullptr);
                ::CloseHandle(hFile);
            }
            catch (...)
            {
            }
        }

        std::mutex mVisitTraceMutex;
        std::vector<VisitTraceEvent> mVisitTracePending;
        std::unordered_map<U64, VisitDedupState> mVisitTraceDedup;
        std::wstring mVisitTraceRoot;
        std::chrono::steady_clock::time_point mVisitTraceFlushedAt{};
        std::atomic<bool> mVisitTraceReadOnly{false};

        std::mutex mCompressMutex;
        std::condition_variable mCompressCv;
        std::deque<AsyncTightWriteJob> mCompressQueue;
        std::unordered_set<U64> mV1MigrationQueued;
        U64 mCompressQueuedBytes = 0u;
        std::array<std::thread, kCompressThreadCount> mCompressThreads;
        bool mCompressorsStarted = false;
        bool mStopCompressors = false;

        std::mutex mWriteMutex;
        std::condition_variable mWriteCv;
        std::deque<CompressedWriteJob> mWriteQueue;
        U64 mWriteQueuedBytes = 0u;
        std::atomic<U32> mWriteQueueDepth{0u};
        std::thread mWriterThread;
        bool mWriterStarted = false;
        bool mStopWriter = false;
        bool mRoomWanted = false;

        std::mutex mDownloadCacheMutex;
        std::unordered_map<DiskBcnUuidKey16, CachedDownloadPayload, DiskBcnUuidKey16Hash> mDownloadReadCache;
        std::deque<std::pair<DiskBcnUuidKey16, U64>> mDownloadReadCacheOrder;
        U64 mDownloadReadCacheBytes = 0u;
        U64 mDownloadReadCacheSeq = 0u;

        static void recordPeakAtomic(std::atomic<U64>& peak, U64 val) noexcept
        {
            U64 prev = peak.load(std::memory_order_relaxed);
            while (val > prev &&
                   !peak.compare_exchange_weak(
                       prev, val, std::memory_order_relaxed, std::memory_order_relaxed))
            {
            }
        }

        void recordDiskReadTimingUs(U64 elapsedUs) noexcept
        {
            mDiskReadsTotal.fetch_add(1u, std::memory_order_relaxed);
            mDiskReadTotalUs.fetch_add(elapsedUs, std::memory_order_relaxed);
            U64 prevMax = mDiskReadMaxUs.load(std::memory_order_relaxed);
            while (elapsedUs > prevMax &&
                   !mDiskReadMaxUs.compare_exchange_weak(
                       prevMax, elapsedUs, std::memory_order_relaxed, std::memory_order_relaxed))
            {
            }
        }

        std::atomic<U64> mHitsTotal{0u};
        std::atomic<U64> mMissesTotal{0u};
        std::atomic<U64> mWarmCommitsTotal{0u};
        std::atomic<U64> mWritesTotal{0u};
        std::atomic<U64> mCorruptRejectedTotal{0u};
        std::atomic<U64> mThrownOutTotal{0u};
        std::atomic<U64> mDownloadsRead{0u};
        std::atomic<U64> mDownloadsNotThere{0u};
        std::atomic<U64> mDownloadsWritten{0u};
        std::atomic<U64> mWritesDroppedTotal{0u};
        std::atomic<U64> mWriteQueuePeakJobs{0u};
        std::atomic<U64> mWriteQueuePeakBytes{0u};
        std::atomic<U64> mCompressQueuePeakJobs{0u};
        std::atomic<U64> mCompressQueuePeakBytes{0u};
        std::atomic<U64> mDownloadsSuperseded{0u};
        std::atomic<U64> mDownloadsReadWithBcn{0u};
        std::atomic<U64> mDownloadCacheHits{0u};
        std::atomic<U64> mBcnSupersededTotal{0u};
        std::atomic<U64> mWarm2048Reads{0u};
        std::atomic<U64> mWarm2048UsedTopMip{0u};
        std::atomic<U64> mV2ReadsTotal{0u};
        std::atomic<U64> mV2WritesTotal{0u};
        std::atomic<U64> mV2PrefixBytesSkippedTotal{0u};
        std::atomic<U64> mV2Trimmed2048Total{0u};
        std::atomic<U64> mV2TrimSavedBytesTotal{0u};
        std::atomic<U64> mV1MigratedTotal{0u};
        std::atomic<U64> mV1MigratedSavedBytesTotal{0u};
        std::atomic<U64> mComesBackBytes{0u};
        std::atomic<U64> mWarmSlicedTotal{0u};
        std::atomic<U64> mWarmSliceSavedBytesTotal{0u};
        std::atomic<U64> mDiskReadsTotal{0u};
        std::atomic<U64> mDiskReadTotalUs{0u};
        std::atomic<U64> mDiskReadMaxUs{0u};
        std::atomic<U32> mPressureMaxDim{kDirectNativeWorldTexDim};
        std::atomic<U64> mTempFileSeq{0u};
    };

    FiredodoD3D12DiskBcnCache& FiredodoD3D12DiskBcnCache::instance() noexcept
    {
        static FiredodoD3D12DiskBcnCache sFacade;
        return sFacade;
    }

    void FiredodoD3D12DiskBcnCache::syncMainThreadConfig() noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().syncMainThreadConfig();
    }

    void FiredodoD3D12DiskBcnCache::primeMainThreadConfigIfUnset() noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().primeMainThreadConfigIfUnset();
    }

    void FiredodoD3D12DiskBcnCache::notifyWarmStagedCommitted() noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().notifyWarmStagedCommitted();
    }

    void FiredodoD3D12DiskBcnCache::invalidateWarmHold(U64 textureKey) noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().invalidateWarmHold(textureKey);
    }

    void FiredodoD3D12DiskBcnCache::satisfyWarmHoldOnCommit(
        U64 textureKey,
        U32 fullW,
        U32 fullH,
        U32 targetW,
        U32 targetH) noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().satisfyWarmHoldOnCommit(
            textureKey, fullW, fullH, targetW, targetH);
    }

    void FiredodoD3D12DiskBcnCache::shutdown() noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().shutdown();
    }

    void FiredodoD3D12DiskBcnCache::clearRuntimeHolds() noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().clearRuntimeHolds();
    }

    void FiredodoD3D12DiskBcnCache::setPressureMaxDim(U32 maxDim) noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().setPressureMaxDim(maxDim);
    }

    U32 FiredodoD3D12DiskBcnCache::pressureMaxDim() const noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().pressureMaxDim();
    }

    FiredodoD3D12DiskBcnCache::TelemetrySnapshot FiredodoD3D12DiskBcnCache::snapshotTelemetry() const noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().snapshotTelemetry();
    }

    bool FiredodoD3D12DiskBcnCache::hasCachedCandidateOrShardPendingFast(
        const U8 assetUuidBytes[16],
        U32 exactW,
        U32 exactH,
        bool wantBc5Normal) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().hasCachedCandidateOrShardPendingFast(
            assetUuidBytes, exactW, exactH, wantBc5Normal);
    }

    bool FiredodoD3D12DiskBcnCache::knownToBeMissing(
        const U8 assetUuidBytes[16],
        U64 textureKey,
        bool wantBc5Normal) const noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().knownToBeMissing(assetUuidBytes, textureKey, wantBc5Normal);
    }

    bool FiredodoD3D12DiskBcnCache::tryReadPayloadOnWorker(
        const U8 assetUuidBytes[16],
        U32 targetW,
        U32 targetH,
        bool wantBc5Normal,
        U64 textureKey,
        EncodedWorldTexturePayload& outPayload,
        U16* outFullW,
        U16* outFullH) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().tryReadPayloadOnWorker(
            assetUuidBytes, targetW, targetH, wantBc5Normal, textureKey, outPayload, outFullW, outFullH);
    }

    bool FiredodoD3D12DiskBcnCache::packPayloadTightBuffer(
        const EncodedWorldTexturePayload& payload,
        std::vector<U8>& outTight,
        D3D12WorldTexUploadLayout& outLayout) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::packPayloadTightBuffer(payload, outTight, outLayout);
    }

    bool FiredodoD3D12DiskBcnCache::writePayloadAtomic(
        const U8 assetUuidBytes[16],
        U16 fullWidth,
        U16 fullHeight,
        const EncodedWorldTexturePayload& payload) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().writePayloadAtomic(
            assetUuidBytes, fullWidth, fullHeight, payload);
    }

    bool FiredodoD3D12DiskBcnCache::writeTightBytesAtomic(
        const U8 assetUuidBytes[16],
        DXGI_FORMAT chosenFormat,
        U16 targetW,
        U16 targetH,
        U16 cappedSrcExtent,
        U16 fullWidth,
        U16 fullHeight,
        U8 mipCount,
        U8 metaFlags,
        U32 unpaddedGpuBytes,
        const U8* tightData,
        std::size_t tightBytes) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().writeTightBytesAtomic(
            assetUuidBytes,
            chosenFormat,
            targetW,
            targetH,
            cappedSrcExtent,
            fullWidth,
            fullHeight,
            mipCount,
            metaFlags,
            unpaddedGpuBytes,
            tightData,
            tightBytes);
    }

    bool FiredodoD3D12DiskBcnCache::enqueueTightWriteAsync(AsyncTightWriteJob&& job) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().enqueueTightWriteAsync(std::move(job));
    }

    bool FiredodoD3D12DiskBcnCache::enqueuePayloadWriteAsync(
        const U8 assetUuidBytes[16],
        U16 fullWidth,
        U16 fullHeight,
        const EncodedWorldTexturePayload& payload) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().enqueuePayloadWriteAsync(
            assetUuidBytes, fullWidth, fullHeight, payload);
    }

    bool FiredodoD3D12DiskBcnCache::requestWarmLoad(
        const U8 assetUuidBytes[16],
        U64 textureKey,
        LLViewerFetchedTexture* ownerTex,
        S32 requestedGoalDim,
        bool wantBc5Normal,
        bool* outEnqueuedNewRead) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().requestWarmLoad(
            assetUuidBytes, textureKey, ownerTex, requestedGoalDim, wantBc5Normal, outEnqueuedNewRead);
    }

    bool FiredodoD3D12DiskBcnCache::shouldHoldFetch(
        U64 textureKey,
        S32 desiredDiscard,
        S32 fullWidth,
        S32 fullHeight) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().shouldHoldFetch(
            textureKey, desiredDiscard, fullWidth, fullHeight);
    }
} // namespace firedodo_d3d12_cutover

namespace wildfire_picture_cache
{
    static firedodo_d3d12_cutover::FiredodoD3D12DiskBcnCacheImpl& cache() noexcept
    {
        return firedodo_d3d12_cutover::FiredodoD3D12DiskBcnCacheImpl::instance();
    }

    bool isTheOnlyOne() noexcept
    {
        static const bool sIsTheOnlyOne =
            !firedodo_d3d12_cutover::FiredodoD3D12DiskBcnCacheImpl::isSwitchedOffByEnvironment() &&
            gSavedSettings.getBOOL("WildfireOneTextureCache");
        return sIsTheOnlyOne;
    }

    void open(bool nextToAnotherViewer) noexcept { cache().openFolder(nextToAnotherViewer); }
    void throwOutEverything() noexcept { cache().throwOutEverything(); }
    Download read(const LLUUID& id, S32 offset, S32 bytes) noexcept { return cache().readDownload(id.mData, offset, bytes); }
    bool write(const LLUUID& id, S32 width, S32 height, const U8* data, S32 bytes, S32 pictureBytes) noexcept
    {
        return cache().writeDownload(id.mData, width, height, data, bytes, pictureBytes);
    }
    WildfireTexturePreviews& previews() noexcept { return cache().previews(); }
    void forget(const LLUUID& id) noexcept { cache().forget(id.mData); }
    Usage usage() noexcept { return cache().usage(); }
}
