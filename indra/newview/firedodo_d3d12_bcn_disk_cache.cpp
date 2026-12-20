// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_bcn_disk_cache.cpp
 * @brief Native D3D12 Asynchronous BCn Disk Cache Implementation (M2b)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_world_tex_encoder_internal.h"
#include "llviewertexture.h"
#include "llviewercontrol.h"
#include "lldir.h"
#include "llerror.h"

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
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace firedodo_d3d12_cutover
{
    class FiredodoD3D12DiskBcnCacheImpl
    {
    public:
        static constexpr U16 kCacheVersion = 1u;
        static constexpr U16 kEncoderRevision = kFiredodoEffectiveBcnEncoderRevision;
        static constexpr U64 kDefaultMaxCacheBytes = 16ULL * 1024ULL * 1024ULL * 1024ULL;
        static constexpr std::size_t kReaderThreadCount = 8u;

        using TelemetrySnapshot = FiredodoD3D12DiskBcnCache::TelemetrySnapshot;

        static FiredodoD3D12DiskBcnCacheImpl& instance() noexcept
        {
            static FiredodoD3D12DiskBcnCacheImpl* sInst = new FiredodoD3D12DiskBcnCacheImpl();
            return *sInst;
        }

        // Main-thread-only: publishes LLControlGroup values for lock-free worker reads and primes mRootDir.
        void syncMainThreadConfig(U32 fsDiskCacheSizeMb) noexcept
        {
            mCachedFsDiskCacheSizeMb.store(fsDiskCacheSizeMb, std::memory_order_relaxed);
            mHasCachedFsDiskCacheSizeAtomic.store(true, std::memory_order_release);
            if (mRootReadyAtomic.load(std::memory_order_acquire) ||
                mCacheDisabledAtomic.load(std::memory_order_acquire))
            {
                return;
            }
            std::lock_guard<std::mutex> lock(mMutex);
            (void)refreshRootDirLocked(true);
        }

        // Main-thread-only: ensures both FSDiskCacheSize and mRootDir are initialized before worker threads read them.
        void primeMainThreadConfigIfUnset() noexcept
        {
            if (!mHasCachedFsDiskCacheSizeAtomic.load(std::memory_order_acquire))
            {
                U32 fsCacheMb = 0u;
                try
                {
                    if (gSavedSettings.controlExists("FSDiskCacheSize"))
                    {
                        fsCacheMb = gSavedSettings.getU32("FSDiskCacheSize");
                    }
                }
                catch (...)
                {
                }
                syncMainThreadConfig(fsCacheMb);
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
            std::lock_guard<std::mutex> lock(mMutex);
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
            std::lock_guard<std::mutex> lock(mMutex);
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
                mReadQueue.clear();
                mQueuedReadSeqByKey.clear();
                mReadQueueHeadSeq = 0u;
                mActiveWarmHolds.clear();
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

            std::thread writerToJoin;
            {
                std::lock_guard<std::mutex> wlock(mWriteMutex);
                mStopWriter = true;
                while (mWriteQueue.size() > 16u)
                {
                    mWriteQueuedBytes -= std::min<U64>(mWriteQueuedBytes, mWriteQueue.back().tightBytes.size());
                    mWriteQueue.pop_back();
                }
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
            {
                std::lock_guard<std::mutex> wlock(mWriteMutex);
                mStopWriter = false;
            }
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mRootDir.clear();
                mCacheDisabledCached = false;
                mRootReadyAtomic.store(false, std::memory_order_release);
                mCacheDisabledAtomic.store(false, std::memory_order_release);
                ++mRootDirGeneration;
                mEntriesByUuid.clear();
                clearAllNegativeMissesAtomic();
                for (auto& stAtom : mShardScanState)
                {
                    stAtom.store(0u, std::memory_order_relaxed);
                }
                mNextStartupShard.store(0u, std::memory_order_release);
                mTotalCachedBytes = 0u;
                mEntryCount = 0u;
                mActiveWarmHolds.clear();
                mReadQueue.clear();
                mQueuedReadSeqByKey.clear();
                mReadQueueHeadSeq = 0u;
            }
        }

        void clearRuntimeHolds() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mReadQueue.clear();
            mQueuedReadSeqByKey.clear();
            mReadQueueHeadSeq = 0u;
            mActiveWarmHolds.clear();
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
            out.warmSliced = mWarmSlicedTotal.load(std::memory_order_relaxed);
            out.warmSliceSavedBytes = mWarmSliceSavedBytesTotal.load(std::memory_order_relaxed);
            out.diskReads = mDiskReadsTotal.load(std::memory_order_relaxed);
            out.diskReadTotalUs = mDiskReadTotalUs.load(std::memory_order_relaxed);
            out.diskReadMaxUs = mDiskReadMaxUs.load(std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(mMutex);
            out.entryCount = mEntryCount;
            out.totalBytes = mTotalCachedBytes;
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
                const bool isBc5 = (e.dxgiFormat == static_cast<U16>(DXGI_FORMAT_BC5_UNORM));
                if (isBc5 == wantBc5Normal && e.targetW == exactW && e.targetH == exactH)
                {
                    return true;
                }
            }
            return false;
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
                        touchEntryByUuidAndPath(ukey, path);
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
                ensureReadersStartedLocked();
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
            std::wstring rootDir;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (!refreshRootDirLocked(false)) return false;
                ensureReadersStartedLocked();
                rootDir = mRootDir;
            }

            D3D12BcnCacheHeader hdr{};
            std::memcpy(hdr.assetUuid, assetUuidBytes, 16u);
            hdr.dxgiFormat = static_cast<U16>(chosenFormat);
            hdr.targetW = targetW;
            hdr.targetH = targetH;
            hdr.cappedSrcExtent = cappedSrcExtent;
            hdr.fullWidth = fullWidth;
            hdr.fullHeight = fullHeight;
            hdr.mipCount = mipCount;
            hdr.metaFlags = metaFlags;
            hdr.unpaddedGpuBytes = unpaddedGpuBytes;
            hdr.tightPayloadBytes = static_cast<U32>(tightBytes);
            hdr.hash64 = computeCacheHash64(hdr, tightData, tightBytes);

            std::wstring finalPath;
            try
            {
                finalPath = buildShardFilePath(rootDir, assetUuidBytes, chosenFormat, targetW, targetH);
            }
            catch (...)
            {
                return false;
            }

            if (!firedodoAtomicWriteBytesExtendedW(
                    finalPath, &hdr, sizeof(hdr), tightData, tightBytes, mTempFileSeq))
            {
                return false;
            }

            const U64 diskBytes = static_cast<U64>(sizeof(hdr)) + static_cast<U64>(tightBytes);
            recordWrittenEntryAndEnforceBudget(
                rootDir, assetUuidBytes, chosenFormat, targetW, targetH,
                firedodoToExtendedWin32PathW(finalPath), diskBytes);
            recordDiskBcnWarmCommitInfo(
                assetUuidBytes,
                fullWidth,
                fullHeight,
                targetW,
                targetH,
                chosenFormat,
                (metaFlags & kFiredodoBcnMetaFlagHasAlphaMaskPixels) != 0u,
                (metaFlags & (kFiredodoBcnMetaFlagHasSemiTransparentPixels |
                              kFiredodoBcnMetaFlagHasAlphaMaskPixels |
                              kFiredodoBcnMetaFlagIsFullyTransparentTex)) != 0u);
            mWritesTotal.fetch_add(1u, std::memory_order_relaxed);
            return true;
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
            constexpr std::size_t kMaxQueuedWriteJobs = 512u;
            constexpr U64 kMaxQueuedWriteBytes = 128ull * 1024ull * 1024ull;
            try
            {
                std::lock_guard<std::mutex> wlock(mWriteMutex);
                if (mStopWriter)
                {
                    return false;
                }
                if (!mWriterStarted)
                {
                    mWriterThread = std::thread([this]() noexcept { writerWorkerLoop(); });
                    mWriterStarted = true;
                }
                if (mWriteQueue.size() >= kMaxQueuedWriteJobs ||
                    (mWriteQueuedBytes + job.tightBytes.size()) > kMaxQueuedWriteBytes)
                {
                    return false;
                }
                mWriteQueuedBytes += job.tightBytes.size();
                mWriteQueue.push_back(std::move(job));
            }
            catch (...)
            {
                return false;
            }
            mWriteCv.notify_one();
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
            bool wantBc5Normal) noexcept
        {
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
            std::unique_lock<std::mutex> lock(mMutex, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return false;
            }
            if (!refreshRootDirLocked(true)) return false;
            ensureReadersStartedLocked();

            if (!mActiveWarmHolds.empty())
            {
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
                             hold.targetGoalDim >= clampedGoal &&
                             now < hold.expiresAt &&
                             (hold.inFlight || currentResidentExtent > 0u))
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
            mActiveWarmHolds[textureKey] = hold;

            try
            {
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
                    mActiveWarmHolds.erase(textureKey);
                    return false;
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
            }
            catch (...)
            {
                mActiveWarmHolds.erase(textureKey);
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
                // Round 9.1: Never block the main thread during texture fetch scheduling behind
                // background disk-cache budget sweeps holding mMutex.
                std::unique_lock<std::mutex> lock(mMutex, std::try_to_lock);
                if (!lock.owns_lock())
                {
                    return false;
                }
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
            U16 dxgiFormat = 0u;
            U16 targetW = 0u;
            U16 targetH = 0u;
            std::wstring filePath;
            U64 diskBytes = 0u;
            U64 sessionLruTick = 0u;
            U64 diskWriteTime = 0u;
        };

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
            default: return L"unk";
            }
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
                static_cast<unsigned int>(kEncoderRevision));
            return buildShardDirPath(rootDir, uuidBytes[0]) + fileBuf;
        }

        static bool parseBcnFilename(
            const std::wstring& fileName,
            std::array<U8, 16>& outUuid,
            U16& outDxgiFormat,
            U16& outW,
            U16& outH) noexcept
        {
            // Expected format: <32-hex-uuid>_<bc1|bc3|bc5>_<w>x<h>_r1.bcn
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
            if (rev != kEncoderRevision || w < 64u || h < 64u || w > kDirectNativeWorldTexDim || h > kDirectNativeWorldTexDim)
                return false;
            outW = static_cast<U16>(w);
            outH = static_cast<U16>(h);
            return true;
        }

        U64 maxCacheBudgetBytes(const std::wstring& rootDir, U64 currentCachedBytes) const noexcept
        {
            const char* mbEnv = std::getenv("FIREDODO_D3D12_BCN_CACHE_MB");
            if (mbEnv && *mbEnv)
            {
                const long mb = std::strtol(mbEnv, nullptr, 10);
                if (mb > 0) return static_cast<U64>(mb) * 1024ULL * 1024ULL;
            }

            U64 desiredBytes = kDefaultMaxCacheBytes;
            // Read main-thread-cached FSDiskCacheSize atomically; never touch LLControlGroup/LLSD from worker threads.
            const U32 fsCacheMb = mCachedFsDiskCacheSizeMb.load(std::memory_order_relaxed);
            if (fsCacheMb > 0u && fsCacheMb < 2048u)
            {
                desiredBytes = std::max<U64>(
                    512ULL * 1024ULL * 1024ULL,
                    static_cast<U64>(fsCacheMb) * 1024ULL * 1024ULL);
            }
            else if (fsCacheMb > 2048u)
            {
                desiredBytes = std::max<U64>(
                    kDefaultMaxCacheBytes,
                    static_cast<U64>(fsCacheMb) * 1024ULL * 1024ULL);
            }

            // Safety floor on free disk space (reserve at least 4 GB free on the target volume).
            if (!rootDir.empty())
            {
                ULARGE_INTEGER freeBytesAvailable{};
                std::wstring probeDir = firedodoToExtendedWin32PathW(rootDir);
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
                        constexpr U64 kMinFreeDiskFloorBytes = 4ULL * 1024ULL * 1024ULL * 1024ULL;
                        constexpr U64 kHardMinCacheBudgetBytes = 512ULL * 1024ULL * 1024ULL;
                        const U64 freeAvail = static_cast<U64>(freeBytesAvailable.QuadPart);
                        const U64 totalPool = currentCachedBytes + freeAvail;
                        const U64 diskSafeCap = (totalPool > kMinFreeDiskFloorBytes)
                            ? std::max<U64>(kHardMinCacheBudgetBytes, totalPool - kMinFreeDiskFloorBytes)
                            : kHardMinCacheBudgetBytes;
                        desiredBytes = std::min<U64>(desiredBytes, diskSafeCap);
                        break;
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
            }
            return desiredBytes;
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
                const char* disableEnv = std::getenv("FIREDODO_D3D12_BCN_CACHE");
                if (disableEnv && (std::strcmp(disableEnv, "0") == 0 || std::strcmp(disableEnv, "off") == 0))
                {
                    mCacheDisabledCached = true;
                    mCacheDisabledAtomic.store(true, std::memory_order_release);
                    return false;
                }
                std::wstring desiredRoot;
                const char* overrideDir = std::getenv("FIREDODO_D3D12_BCN_CACHE_DIR");
                if (overrideDir && *overrideDir)
                {
                    if (std::strcmp(overrideDir, "0") == 0 || std::strcmp(overrideDir, "off") == 0)
                    {
                        mCacheDisabledCached = true;
                        mCacheDisabledAtomic.store(true, std::memory_order_release);
                        return false;
                    }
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
                ++mRootDirGeneration;
                mRootReadyAtomic.store(false, std::memory_order_release);
                mEntriesByUuid.clear();
                clearAllNegativeMissesAtomic();
                for (auto& stAtom : mShardScanState)
                {
                    stAtom.store(0u, std::memory_order_relaxed);
                }
                mNextStartupShard.store(0u, std::memory_order_release);
                mRootReadyAtomic.store(true, std::memory_order_release);
                mTotalCachedBytes = 0u;
                mEntryCount = 0u;
                mActiveWarmHolds.clear();
                mReadCv.notify_all();
                return true;
            }
            catch (...)
            {
                return false;
            }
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
                                (void)firedodoDeleteFileExtendedW(fullPath);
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
                                mTotalCachedBytes += pe.diskBytes;
                                ++mEntryCount;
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

        bool hasAnySameChannelClassLocked(const DiskBcnUuidKey16& ukey, bool wantBc5) const noexcept
        {
            const auto itAny = mEntriesByUuid.find(ukey);
            if (itAny == mEntriesByUuid.end()) return false;
            for (const auto& e : itAny->second)
            {
                if ((e.dxgiFormat == static_cast<U16>(DXGI_FORMAT_BC5_UNORM)) == wantBc5)
                {
                    return true;
                }
            }
            return false;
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
                    const bool isBc5 = (e.dxgiFormat == static_cast<U16>(DXGI_FORMAT_BC5_UNORM));
                    if (isBc5 != wantBc5) continue;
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
                    mTotalCachedBytes = (mTotalCachedBytes >= vec[i].diskBytes)
                        ? (mTotalCachedBytes - vec[i].diskBytes) : 0u;
                    if (mEntryCount > 0u) --mEntryCount;
                    vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(i));
                    if (vec.empty())
                    {
                        mEntriesByUuid.erase(it);
                    }
                    return;
                }
            }
        }

        void touchEntryByUuidAndPath(const DiskBcnUuidKey16& ukey, const std::wstring& filePath) noexcept
        {
            const std::wstring extPath = firedodoToExtendedWin32PathW(filePath);
            std::lock_guard<std::mutex> lock(mMutex);
            const auto it = mEntriesByUuid.find(ukey);
            if (it == mEntriesByUuid.end()) return;
            for (auto& e : it->second)
            {
                if (e.filePath == filePath || (!extPath.empty() && e.filePath == extPath))
                {
                    e.sessionLruTick = ++mLruClock;
                    return;
                }
            }
        }

        void recordWrittenEntryAndEnforceBudget(
            const std::wstring& rootDir,
            const U8 assetUuidBytes[16],
            DXGI_FORMAT fmt,
            U16 targetW,
            U16 targetH,
            const std::wstring& finalPath,
            U64 diskBytes) noexcept
        {
            // Ensure shard scan is complete on this background writer thread if needed.
            U64 rootGen = 0u;
            U64 curCachedBytes = 0u;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                rootGen = mRootDirGeneration;
                curCachedBytes = mTotalCachedBytes;
            }
            scanSingleShardOnWorker(rootDir, rootGen, assetUuidBytes[0]);
            {
                std::lock_guard<std::mutex> lock(mMutex);
                curCachedBytes = mTotalCachedBytes;
            }

            U64 maxBytes = maxCacheBudgetBytes(rootDir, curCachedBytes);
            if (curCachedBytes + diskBytes > (maxBytes * 3u) / 4u)
            {
                for (;;)
                {
                    const U32 s = mNextStartupShard.fetch_add(1u, std::memory_order_relaxed);
                    if (s >= 256u) break;
                    scanSingleShardOnWorker(rootDir, rootGen, static_cast<U8>(s));
                }
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    curCachedBytes = mTotalCachedBytes;
                }
                maxBytes = maxCacheBudgetBytes(rootDir, curCachedBytes);
            }

            const std::wstring extFinalPath = firedodoToExtendedWin32PathW(finalPath);
            const std::wstring& normalizedFinalPath = extFinalPath.empty() ? finalPath : extFinalPath;
            FILETIME nowFt{};
            ::GetSystemTimeAsFileTime(&nowFt);
            const U64 nowDiskWriteTime =
                (static_cast<U64>(nowFt.dwHighDateTime) << 32u) |
                static_cast<U64>(nowFt.dwLowDateTime);

            struct EvictPodCandidate
            {
                U64 sessionLruTick = 0u;
                U64 diskWriteTime = 0u;
                U64 diskBytes = 0u;
                DiskBcnUuidKey16 ukey{};
                U32 entryIdx = 0u;
            };
            std::vector<EvictPodCandidate> podEntries;
            bool shouldRunBudgetSweep = false;
            U64 bytesToFreeTarget = 0u;
            std::vector<std::wstring> pathsToDelete;
            {
                DiskBcnUuidKey16 ukey{};
                std::memcpy(ukey.bytes.data(), assetUuidBytes, 16u);
                const U8 clearBit = (fmt == DXGI_FORMAT_BC5_UNORM) ? 2u : 1u;
                clearNegativeMissAtomic(assetUuidBytes, clearBit);

                std::lock_guard<std::mutex> lock(mMutex);

                bool updated = false;
                try
                {
                    auto& vec = mEntriesByUuid[ukey];
                    for (auto& e : vec)
                    {
                        if (e.filePath == normalizedFinalPath)
                        {
                            mTotalCachedBytes = ((mTotalCachedBytes >= e.diskBytes)
                                ? (mTotalCachedBytes - e.diskBytes) : 0u) + diskBytes;
                            e.diskBytes = diskBytes;
                            e.sessionLruTick = ++mLruClock;
                            e.diskWriteTime = nowDiskWriteTime;
                            updated = true;
                            break;
                        }
                    }
                    if (!updated)
                    {
                        CacheIndexEntry ne{};
                        std::memcpy(ne.assetUuid.data(), assetUuidBytes, 16u);
                        ne.dxgiFormat = static_cast<U16>(fmt);
                        ne.targetW = targetW;
                        ne.targetH = targetH;
                        ne.filePath = normalizedFinalPath;
                        ne.diskBytes = diskBytes;
                        ne.sessionLruTick = ++mLruClock;
                        ne.diskWriteTime = nowDiskWriteTime;
                        vec.push_back(std::move(ne));
                        mTotalCachedBytes += diskBytes;
                        ++mEntryCount;
                    }
                }
                catch (...)
                {
                }

                if (mTotalCachedBytes > maxBytes && mEntryCount > 1u)
                {
                    ++mWritesSinceBudgetSweep;
                    const auto nowSweep = std::chrono::steady_clock::now();
                    const bool hardOver = mTotalCachedBytes > ((maxBytes * 105u) / 100u);
                    const bool intervalDue =
                        (mWritesSinceBudgetSweep >= 64u) ||
                        (mLastBudgetSweepTime.time_since_epoch().count() == 0) ||
                        (std::chrono::duration_cast<std::chrono::milliseconds>(
                            nowSweep - mLastBudgetSweepTime).count() >= 500);
                    if (hardOver || intervalDue)
                    {
                        mWritesSinceBudgetSweep = 0u;
                        mLastBudgetSweepTime = nowSweep;
                        const U64 lowWater = (maxBytes * 90u) / 100u;
                        bytesToFreeTarget = (mTotalCachedBytes > lowWater) ? (mTotalCachedBytes - lowWater) : 0u;
                        if (bytesToFreeTarget > 0u)
                        {
                            try
                            {
                                podEntries.reserve(static_cast<std::size_t>(mEntryCount));
                                for (const auto& kv : mEntriesByUuid)
                                {
                                    const auto& vec = kv.second;
                                    for (std::size_t ei = 0u; ei < vec.size(); ++ei)
                                    {
                                        const auto& e = vec[ei];
                                        if (e.filePath == normalizedFinalPath) continue;
                                        podEntries.push_back({
                                            e.sessionLruTick,
                                            e.diskWriteTime,
                                            e.diskBytes,
                                            kv.first,
                                            static_cast<U32>(ei)});
                                    }
                                }
                                shouldRunBudgetSweep = !podEntries.empty();
                            }
                            catch (...)
                            {
                                podEntries.clear();
                                shouldRunBudgetSweep = false;
                            }
                        }
                    }
                }
            }
            if (shouldRunBudgetSweep && bytesToFreeTarget > 0u && !podEntries.empty())
            {
                try
                {
                    std::sort(podEntries.begin(), podEntries.end(),
                        [](const EvictPodCandidate& a, const EvictPodCandidate& b) noexcept {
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
                    std::size_t victimCount = 0u;
                    U64 plannedBytes = 0u;
                    constexpr std::size_t kMaxVictimsPerSweep = 2048u;
                    for (; victimCount < podEntries.size() &&
                           victimCount < kMaxVictimsPerSweep &&
                           plannedBytes < bytesToFreeTarget;
                         ++victimCount)
                    {
                        plannedBytes += podEntries[victimCount].diskBytes;
                    }
                    const U64 lowWater = (maxBytes * 90u) / 100u;
                    constexpr std::size_t kEraseBatchSize = 128u;
                    for (std::size_t batchStart = 0u; batchStart < victimCount; batchStart += kEraseBatchSize)
                    {
                        const std::size_t batchEnd = std::min(victimCount, batchStart + kEraseBatchSize);
                        std::lock_guard<std::mutex> lock(mMutex);
                        if (mTotalCachedBytes <= lowWater || mEntryCount <= 1u)
                        {
                            break;
                        }
                        for (std::size_t vi = batchStart; vi < batchEnd; ++vi)
                        {
                            if (mTotalCachedBytes <= lowWater || mEntryCount <= 1u)
                            {
                                break;
                            }
                            const auto& cand = podEntries[vi];
                            const auto itVec = mEntriesByUuid.find(cand.ukey);
                            if (itVec == mEntriesByUuid.end())
                            {
                                continue;
                            }
                            auto& vec = itVec->second;
                            for (std::size_t ei = 0u; ei < vec.size(); ++ei)
                            {
                                if (vec[ei].sessionLruTick == cand.sessionLruTick &&
                                    vec[ei].diskWriteTime == cand.diskWriteTime &&
                                    vec[ei].diskBytes == cand.diskBytes &&
                                    vec[ei].filePath != normalizedFinalPath)
                                {
                                    pathsToDelete.push_back(std::move(vec[ei].filePath));
                                    mTotalCachedBytes = (mTotalCachedBytes >= vec[ei].diskBytes)
                                        ? (mTotalCachedBytes - vec[ei].diskBytes) : 0u;
                                    if (mEntryCount > 0u) --mEntryCount;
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
                }
                catch (...)
                {
                }
            }
            for (const auto& delPath : pathsToDelete)
            {
                (void)firedodoDeleteFileExtendedW(delPath);
            }
        }

        ReadResult readAndValidateFile(
            const std::wstring& filePath,
            const U8 expectedUuid[16],
            U64 textureKey,
            EncodedWorldTexturePayload& outPayload,
            U16& outFullW,
            U16& outFullH) noexcept
        {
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

            LARGE_INTEGER fileSizeLi{};
            if (!::GetFileSizeEx(hFile, &fileSizeLi) ||
                fileSizeLi.QuadPart <= static_cast<LONGLONG>(sizeof(D3D12BcnCacheHeader)) ||
                fileSizeLi.QuadPart > static_cast<LONGLONG>(32LL * 1024LL * 1024LL))
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=badSize key=" << textureKey << LL_ENDL;
                return ReadResult::Corrupt;
            }

            D3D12BcnCacheHeader hdr{};
            DWORD bytesReadHdr = 0u;
            if (!::ReadFile(hFile, &hdr, sizeof(hdr), &bytesReadHdr, nullptr) || bytesReadHdr != sizeof(hdr))
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=shortHeader key=" << textureKey << LL_ENDL;
                return ReadResult::Corrupt;
            }

            const DXGI_FORMAT fmt = static_cast<DXGI_FORMAT>(hdr.dxgiFormat);
            const U64 expectedFileSize = static_cast<U64>(sizeof(hdr)) + static_cast<U64>(hdr.tightPayloadBytes);
            const bool headerValid =
                hdr.magic == 0x314E43424F444F46ULL &&
                hdr.version == kCacheVersion &&
                hdr.encoderRevision == kEncoderRevision &&
                std::memcmp(hdr.assetUuid, expectedUuid, 16u) == 0 &&
                isCacheableFormat(fmt) &&
                hdr.targetW >= 64u && hdr.targetH >= 64u &&
                hdr.targetW <= kDirectNativeWorldTexDim && hdr.targetH <= kDirectNativeWorldTexDim &&
                (hdr.targetW & 3u) == 0u && (hdr.targetH & 3u) == 0u &&
                hdr.mipCount >= 1u && hdr.mipCount <= kDirectNativeWorldTexMipCapacity &&
                hdr.tightPayloadBytes > 0u &&
                expectedFileSize == static_cast<U64>(fileSizeLi.QuadPart);
            if (!headerValid)
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=badHeader key=" << textureKey << LL_ENDL;
                return ReadResult::Corrupt;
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
            // Re-encode previously cached alpha textures (e.g. BoM BAKED_UPPER) created before
            // zero-alpha RGB preservation so BoM body addons using DIFFUSE_ALPHA_MODE_NONE never
            // read stale pitch-black zero-alpha texels from disk cache; opaque entries stay warm.
            if ((hdr.metaFlags & kFiredodoBcnMetaAnyAlphaMask) != 0u &&
                (hdr.metaFlags & kFiredodoBcnMetaFlagZeroAlphaRgbPreserved) == 0u)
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

            const D3D12WorldTexUploadLayout layout = computeD3D12WorldTexUploadLayout(
                hdr.targetW, hdr.targetH, fmt, hdr.mipCount);
            std::size_t expectedTightBytes = 0u;
            for (U32 mip = 0u; mip < layout.mipCount; ++mip)
            {
                expectedTightBytes += static_cast<std::size_t>(layout.mips[mip].rowCount) * layout.mips[mip].rawRowBytes;
            }
            if (layout.mipCount != hdr.mipCount || expectedTightBytes != hdr.tightPayloadBytes)
            {
                ::CloseHandle(hFile);
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=badMipLayout key=" << textureKey << LL_ENDL;
                return ReadResult::Corrupt;
            }

            static thread_local std::vector<U8> sTightReadScratch;
            try
            {
                sTightReadScratch.resize(hdr.tightPayloadBytes);
            }
            catch (...)
            {
                ::CloseHandle(hFile);
                return ReadResult::Missing;
            }

            DWORD bytesReadBody = 0u;
            const BOOL okBody = ::ReadFile(
                hFile, sTightReadScratch.data(), hdr.tightPayloadBytes, &bytesReadBody, nullptr);
            ::CloseHandle(hFile);
            if (!okBody || bytesReadBody != hdr.tightPayloadBytes)
            {
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=shortPayload key=" << textureKey << LL_ENDL;
                return ReadResult::Corrupt;
            }

            const U64 actualHash = computeCacheHash64(hdr, sTightReadScratch.data(), hdr.tightPayloadBytes);
            if (actualHash != hdr.hash64)
            {
                (void)firedodoDeleteFileExtendedW(extPath);
                removeEntryByUuidAndPath(expectedUuid, extPath);
                mCorruptRejectedTotal.fetch_add(1u, std::memory_order_relaxed);
                LL_WARNS("Firedodo") << "[D3D12BcnDiskCache] stage=corruptRejected reason=hashMismatch key=" << textureKey << LL_ENDL;
                return ReadResult::Corrupt;
            }

            try
            {
                outPayload.encodedBytes.assign(layout.totalUploadBytes, 0u);
            }
            catch (...)
            {
                return ReadResult::Missing;
            }
            std::size_t srcOff = 0u;
            for (U32 mip = 0u; mip < layout.mipCount; ++mip)
            {
                const auto& mipInfo = layout.mips[mip];
                U8* dstSlice = outPayload.encodedBytes.data() + mipInfo.uploadOffset;
                for (U32 r = 0u; r < mipInfo.rowCount; ++r)
                {
                    std::memcpy(
                        dstSlice + static_cast<std::size_t>(r) * mipInfo.rowPitch,
                        sTightReadScratch.data() + srcOff,
                        mipInfo.rawRowBytes);
                    srcOff += mipInfo.rawRowBytes;
                }
            }
            outPayload.textureKey = textureKey;
            outPayload.cappedSrcExtent = hdr.cappedSrcExtent
                ? static_cast<U32>(hdr.cappedSrcExtent)
                : std::max<U32>(hdr.targetW, hdr.targetH);
            outPayload.targetW = hdr.targetW;
            outPayload.targetH = hdr.targetH;
            outPayload.chosenFormat = fmt;
            outPayload.mipCount = layout.mipCount;
            outPayload.totalGpuBytes = layout.totalGpuBytes;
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
                                std::lock_guard<std::mutex> lock(mMutex);
                                mActiveWarmHolds.erase(job.textureKey);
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
                        mActiveWarmHolds.erase(job.textureKey);
                        continue;
                    }
                }

                EncodedWorldTexturePayload payload;
                U16 fullW = 0u, fullH = 0u;
                std::wstring hitPath;
                bool loadedOk = false;
                bool skippedLowerResident = false;
                for (const auto& candidatePath : job.candidatePaths)
                {
                    const ReadResult res = readAndValidateFile(
                        candidatePath, job.assetUuid.data(), job.textureKey, payload, fullW, fullH);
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
                    std::lock_guard<std::mutex> lock(mMutex);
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

                touchEntryByUuidAndPath(ukey, hitPath);
                mHitsTotal.fetch_add(1u, std::memory_order_relaxed);

                // Round 40 + R115 (Punkt 5): Always honor demand-driven goalDim (and DXGI pressureCap)
                // by losslessly slicing top mip(s) from oversized cached BCn payloads directly on disk
                // load (e.g. 1024/2048 -> 512 for impostors or 256/512 for distant objects/avatars)
                // instead of inflating VRAM first and trimming afterward.
                if (sliceTarget < kDirectNativeWorldTexDim)
                {
                    if (currentResidentExtent >= sliceTarget)
                    {
                        std::lock_guard<std::mutex> lock(mMutex);
                        mActiveWarmHolds.erase(job.textureKey);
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
                    std::lock_guard<std::mutex> lock(mMutex);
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

        void writerWorkerLoop() noexcept
        {
            for (;;)
            {
                AsyncTightWriteJob job;
                {
                    std::unique_lock<std::mutex> wlock(mWriteMutex);
                    mWriteCv.wait(wlock, [this]() noexcept {
                        return mStopWriter || !mWriteQueue.empty();
                    });
                    if (mWriteQueue.empty())
                    {
                        if (mStopWriter)
                        {
                            break;
                        }
                        continue;
                    }
                    job = std::move(mWriteQueue.front());
                    mWriteQueue.pop_front();
                    mWriteQueuedBytes -= std::min<U64>(mWriteQueuedBytes, job.tightBytes.size());
                }

                (void)writeTightBytesAtomic(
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
                    job.tightBytes.size());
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

        mutable std::mutex mMutex;
        std::condition_variable mReadCv;
        std::condition_variable mShardScanCv;
        std::wstring mRootDir;
        U64 mRootDirGeneration = 0u;
        bool mCacheDisabledCached = false;
        std::atomic<bool> mRootReadyAtomic{false};
        std::atomic<bool> mCacheDisabledAtomic{false};
        std::atomic<bool> mHasCachedFsDiskCacheSizeAtomic{false};
        std::atomic<U32> mCachedFsDiskCacheSizeMb{0u};
        std::unordered_map<DiskBcnUuidKey16, std::vector<CacheIndexEntry>, DiskBcnUuidKey16Hash> mEntriesByUuid;
        std::array<std::atomic<std::uint64_t>, kNegativeMissTotalWords> mNegativeMissWords{};
        std::array<std::atomic<U8>, 256> mShardScanState{};
        std::atomic<U32> mNextStartupShard{0u};
        U64 mTotalCachedBytes = 0u;
        U64 mEntryCount = 0u;
        U64 mLruClock = 1u;
        U32 mWritesSinceBudgetSweep = 0u;
        std::chrono::steady_clock::time_point mLastBudgetSweepTime{};
        std::unordered_map<U64, WarmHoldState> mActiveWarmHolds;
        std::deque<WarmReadJob> mReadQueue;
        std::unordered_map<U64, U64> mQueuedReadSeqByKey;
        U64 mReadQueueHeadSeq = 0u;
        std::array<std::thread, kReaderThreadCount> mReaderThreads;
        bool mReadersStarted = false;
        bool mStopReaders = false;

        std::mutex mWriteMutex;
        std::condition_variable mWriteCv;
        std::deque<AsyncTightWriteJob> mWriteQueue;
        U64 mWriteQueuedBytes = 0u;
        std::thread mWriterThread;
        bool mWriterStarted = false;
        bool mStopWriter = false;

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

    void FiredodoD3D12DiskBcnCache::syncMainThreadConfig(U32 fsDiskCacheSizeMb) noexcept
    {
        FiredodoD3D12DiskBcnCacheImpl::instance().syncMainThreadConfig(fsDiskCacheSizeMb);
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
        bool wantBc5Normal) noexcept
    {
        return FiredodoD3D12DiskBcnCacheImpl::instance().requestWarmLoad(
            assetUuidBytes, textureKey, ownerTex, requestedGoalDim, wantBc5Normal);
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
