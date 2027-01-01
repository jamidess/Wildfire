// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_core_api_facade.cpp
 * @brief Native D3D12 public API facade, upload/present/telemetry entrypoints, and Zero-GL delayload hook (M3g).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_present_recorder_internal.h"
#include <delayimp.h>

namespace firedodo_d3d12_scene
{
    void sealAvatarRepresentationFrame(U32 slot);
}

namespace firedodo_d3d12_cutover
{
std::atomic<std::uint32_t> sZeroGlOpenGlPreLoadCount{0u};
std::atomic<std::uint32_t> sZeroGlOpenGlPreGetProcCount{0u};
} // namespace firedodo_d3d12_cutover

namespace
{
struct FiredodoSculptZeroGlDiagWire
{
    std::uint32_t structBytes = sizeof(FiredodoSculptZeroGlDiagWire);
    std::uint32_t delayLoadHookInstalled = 1u;
    std::uint32_t openGlPreLoadCount = 0u;
    std::uint32_t openGlPreGetProcCount = 0u;
    std::uint32_t nonOpenGlNotificationsIgnored = 0u;
    char firstOpenGlProcName[64]{};
};

using firedodo_d3d12_cutover::sZeroGlOpenGlPreLoadCount;
using firedodo_d3d12_cutover::sZeroGlOpenGlPreGetProcCount;
std::atomic<std::uint32_t> sZeroGlNonOpenGlNotificationsIgnored{0u};
std::atomic<std::uint32_t> sZeroGlFirstProcState{0u}; // 0=empty, 1=writing, 2=ready
char sZeroGlFirstOpenGlProcName[64]{};

bool isOpenGlDllNameCaseInsensitive(const char* dllName) noexcept
{
    if (dllName == nullptr || *dllName == '\0')
    {
        return false;
    }
    const char* base = dllName;
    for (const char* p = dllName; *p != '\0'; ++p)
    {
        if (*p == '\\' || *p == '/')
        {
            base = p + 1;
        }
    }
    return _stricmp(base, "opengl32.dll") == 0;
}

void recordFirstOpenGlProcIfEmpty(const DelayLoadProc& dlp) noexcept
{
    std::uint32_t expected = 0u;
    if (!sZeroGlFirstProcState.compare_exchange_strong(
            expected, 1u, std::memory_order_acq_rel, std::memory_order_relaxed))
    {
        return;
    }
    std::memset(sZeroGlFirstOpenGlProcName, 0, sizeof(sZeroGlFirstOpenGlProcName));
    if (dlp.fImportByName && dlp.szProcName != nullptr && dlp.szProcName[0] != '\0')
    {
        std::size_t i = 0u;
        for (; i + 1u < sizeof(sZeroGlFirstOpenGlProcName) && dlp.szProcName[i] != '\0'; ++i)
        {
            sZeroGlFirstOpenGlProcName[i] = dlp.szProcName[i];
        }
        sZeroGlFirstOpenGlProcName[i] = '\0';
    }
    else
    {
        std::snprintf(
            sZeroGlFirstOpenGlProcName,
            sizeof(sZeroGlFirstOpenGlProcName),
            "ordinal:%u",
            static_cast<unsigned>(dlp.dwOrdinal));
    }
    sZeroGlFirstProcState.store(2u, std::memory_order_release);
}

FARPROC WINAPI firedodoDelayLoadNotifyHook(unsigned dliNotify, PDelayLoadInfo pdli) noexcept
{
    if (pdli == nullptr || pdli->szDll == nullptr)
    {
        return nullptr;
    }
    if (dliNotify != dliNotePreLoadLibrary && dliNotify != dliNotePreGetProcAddress)
    {
        return nullptr;
    }
    if (!isOpenGlDllNameCaseInsensitive(pdli->szDll))
    {
        sZeroGlNonOpenGlNotificationsIgnored.fetch_add(1u, std::memory_order_relaxed);
        return nullptr;
    }
    if (dliNotify == dliNotePreLoadLibrary)
    {
        sZeroGlOpenGlPreLoadCount.fetch_add(1u, std::memory_order_relaxed);
        if (pdli->dlp.fImportByName && pdli->dlp.szProcName != nullptr && pdli->dlp.szProcName[0] != '\0')
        {
            recordFirstOpenGlProcIfEmpty(pdli->dlp);
        }
    }
    else if (dliNotify == dliNotePreGetProcAddress)
    {
        sZeroGlOpenGlPreGetProcCount.fetch_add(1u, std::memory_order_relaxed);
        recordFirstOpenGlProcIfEmpty(pdli->dlp);
    }
    return nullptr;
}
} // namespace

extern "C" const PfnDliHook __pfnDliNotifyHook2 = &firedodoDelayLoadNotifyHook;


namespace firedodo_d3d12_cutover
{
    using firedodo_d3d12_bc5::kTableSize;
    bool firedodoUploadNativeD3D12WorldTextureRGBA8(
        U64 textureKey,
        U32 width,
        U32 height,
        const std::uint8_t* rgbaPixels,
        U32& outSrvSlot,
        bool flipY,
        U32 srcComponents,
        bool isAlphaOnlyFormat) noexcept
    {
        TaggedWorldTexAssetMeta assetMeta{};
        bool hasImmutableMeta = false;
        if (!flipY && !worldTexRequiresLegacyEmissiveRgb(textureKey))
        {
            firedodo_step2a_raw::Span lookup(firedodo_step2a_raw::Stage::AssetLookup);
            hasImmutableMeta = lookupWorldTexAssetMeta(textureKey, assetMeta);
        }

        EncodedWorldTexturePayload payload;
        {
            PendingGpuBcnRawJob gpuJob;
            if (gpuBcnEnabled() &&
                preClassifyWorldTextureForGpuBcn(
                    textureKey,
                    nullptr,
                    hasImmutableMeta ? assetMeta.assetUuid.data() : nullptr,
                    assetMeta.fullWidth,
                    assetMeta.fullHeight,
                    width,
                    height,
                    rgbaPixels,
                    flipY,
                    srcComponents,
                    isAlphaOnlyFormat,
                    gpuJob))
            {
                auto& st = nativeCutoverState();
                bool canRouteToGpu = false;
                {
                    // Round 11: Cap per-texture inline staging drain to at most once per viewer frame
                    // in interactive mode (prevents 16-32 x 1.5ms main-thread stalls inside geometry:).
                    static thread_local U32 sLastInlineGpuRouteDrainFrame = 0u;
                    const U32 curDrainFr = LLFrameTimer::getFrameCount();
                    if (gHeadlessClient || sLastInlineGpuRouteDrainFrame != curDrainFr)
                    {
                        sLastInlineGpuRouteDrainFrame = curDrainFr;
                        drainPendingWorldTexStagingLocked(st, 8u, 4ull * 1024ull * 1024ull, gHeadlessClient ? 25.0 : 1.5, false);
                    }
                }
                {
                    WorldTexRegistryLockGuard regLock(st);
                    if (st.directPresentDevice != nullptr)
                    {
                        const U64 curTexFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
                        U32 chosenIdx = kDirectNativeWorldTexSlotCount;
                        auto itEx = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(textureKey));
                        if (itEx != st.directPresentWorldTexKeyToSlotIdx.end() &&
                            itEx->second < kDirectNativeWorldTexSlotCount &&
                            st.directPresentWorldTexKey[itEx->second] == textureKey)
                        {
                            chosenIdx = itEx->second;
                            if (gpuBcnMediaOwnsKeyLocked(st, textureKey))
                            {
                                outSrvSlot = firedodoWorldTexPoolIdxToSrvSlot(chosenIdx);
                                return true;
                            }
                            if (st.directPresentWorldTexSrcExtent[chosenIdx] > gpuJob.cappedSrcExtent)
                            {
                                outSrvSlot = firedodoWorldTexPoolIdxToSrvSlot(chosenIdx);
                                ++sWorldLowerExtentResultsSkippedTotal;
                                return true;
                            }
                        }
                        if (chosenIdx >= kDirectNativeWorldTexSlotCount)
                        {
                            chosenIdx = selectEvictableWorldTexSlotClockLocked(
                                st, curTexFrame, &st.sceneTextureKeyPacket, true);
                        }
                        if (chosenIdx < kDirectNativeWorldTexSlotCount)
                        {
                            const U64 evictedKey = st.directPresentWorldTexKey[chosenIdx];
                            if (evictedKey != textureKey)
                            {
                                st.directPresentWorldTexKeyAtomic[chosenIdx].store(0u, std::memory_order_release);
                                if (st.hasWorldMediaSlots) st.worldMediaSlots.reset(chosenIdx);
                                if (st.directPresentWorldTexFirstResidentMip[chosenIdx] != 0u)
                                {
                                    removeWorldTextureMipRestoreLocked(chosenIdx);
                                }
                                bumpWorldTexSlotGenerationLocked(st, chosenIdx, evictedKey);
                                st.directPresentWorldTexSubmittedExtent[chosenIdx] = 0u;
                                st.directPresentWorldTexFirstResidentMip[chosenIdx] = 0u;
                                st.worldTexLastSubmittedFrame[chosenIdx] = 0u;
                                st.worldTexLastHudSubmittedFrame[chosenIdx] = 0u;
                                st.worldTexUploadedFrame[chosenIdx] = curTexFrame;
                                if (evictedKey != 0u)
                                {
                                    st.directPresentWorldTexKeyToSlotIdx.erase(static_cast<std::uintptr_t>(evictedKey));
                                    ++st.worldSlotReplacementsTotal;
                                    if (evictedKey != textureKey)
                                    {
                                        clearWorldTexDemandTrackingSlot(st, chosenIdx);
                                    }
                                }
                            }
                            clearWorldTexSlotDirtyAndStagingLocked(st, chosenIdx);
                            markWorldTexSlotOccupiedLocked(st, chosenIdx);
                            st.directPresentWorldTexKey[chosenIdx] = textureKey;
                            st.directPresentWorldTexKeyToSlotIdx[static_cast<std::uintptr_t>(textureKey)] = chosenIdx;
                            st.directPresentWorldTexSrcExtent[chosenIdx] = gpuJob.cappedSrcExtent;
                            st.directPresentWorldTexSrcExtentAtomic[chosenIdx].store(
                                gpuJob.cappedSrcExtent, std::memory_order_release);
                            st.directPresentWorldTexWidth[chosenIdx] = static_cast<std::uint16_t>(gpuJob.targetW);
                            st.directPresentWorldTexHeight[chosenIdx] = static_cast<std::uint16_t>(gpuJob.targetH);
                            st.directPresentWorldTexFormat[chosenIdx] = static_cast<std::uint16_t>(gpuJob.chosenFormat);
                            st.directPresentWorldTexMipCount[chosenIdx] = static_cast<std::uint8_t>(gpuJob.mipCount);
                            st.directPresentWorldTexHasAlpha[chosenIdx] = gpuJob.hasAlphaMaskPixels;
                            st.directPresentWorldTexHasAlphaAtomic[chosenIdx].store(
                                gpuJob.hasAlphaMaskPixels, std::memory_order_release);
                            gpuMipFeedbackTable().hasSemiAlpha[chosenIdx].store(
                                (gpuJob.hasSemiTransparentPixels || gpuJob.hasAlphaMaskPixels ||
                                 gpuJob.chosenFormat == DXGI_FORMAT_BC3_UNORM) ? 1u : 0u,
                                std::memory_order_release);
                            st.directPresentWorldTexIsFullyTransparentAtomic[chosenIdx].store(
                                false, std::memory_order_release);
                            st.directPresentWorldTexLru[chosenIdx] = ++st.directPresentWorldTexLruClock;
                            st.directPresentWorldTexLastUsedFrame[chosenIdx] = curTexFrame;
                            st.directPresentWorldTexKeyAtomic[chosenIdx].store(textureKey, std::memory_order_release);
                            st.worldTexCommitSerialAtomic.fetch_add(1u, std::memory_order_release);
                            recordWorldTexDirtyResidencySlot(chosenIdx);
                            bumpWorldTexResidencyMutationEpoch();
                            refreshDirtyWorldTexBacklogAtomicsLocked(st);
                            updateWorldTexStagedMirrorOnCommit(
                                evictedKey,
                                textureKey,
                                gpuJob.targetW,
                                gpuJob.targetH,
                                gpuJob.cappedSrcExtent,
                                gpuJob.chosenFormat,
                                true,
                                gpuJob.hasAlphaMaskPixels,
                                gpuJob.hasSemiTransparentPixels ||
                                gpuJob.hasAlphaMaskPixels ||
                                gpuJob.chosenFormat == DXGI_FORMAT_BC3_UNORM ||
                                gpuJob.chosenFormat == DXGI_FORMAT_BC3_UNORM_SRGB);
                            gpuJob.preReservedSlotIdx = chosenIdx;
                            gpuJob.preReservedSlotGen = st.directPresentWorldTexSlotGeneration[chosenIdx];
                            outSrvSlot = firedodoWorldTexPoolIdxToSrvSlot(chosenIdx);
                            canRouteToGpu = true;
                        }
                    }
                }
                if (canRouteToGpu && enqueuePendingGpuBcnRawJob(std::move(gpuJob)))
                {
                    return true;
                }
            }

            if (!encodeDirectNativeWorldTexturePayload(
                    textureKey,
                    width,
                    height,
                    rgbaPixels,
                    flipY,
                    srcComponents,
                    isAlphaOnlyFormat,
                    payload))
            {
                return false;
            }
            if (hasImmutableMeta)
            {
                firedodo_step2a_raw::Span cacheWrite(firedodo_step2a_raw::Stage::InlineDiskWrite);
                (void)FiredodoD3D12DiskBcnCache::instance().enqueuePayloadWriteAsync(
                    assetMeta.assetUuid.data(), assetMeta.fullWidth, assetMeta.fullHeight, payload);
            }
        }
        auto& st = nativeCutoverState();
        {
            static thread_local U32 sLastInlineSyncEncodeDrainFrame = 0u;
            const U32 curDrainFr = LLFrameTimer::getFrameCount();
            if (gHeadlessClient || sLastInlineSyncEncodeDrainFrame != curDrainFr)
            {
                sLastInlineSyncEncodeDrainFrame = curDrainFr;
                drainPendingWorldTexStagingLocked(st, 8u, 4ull * 1024ull * 1024ull, gHeadlessClient ? 25.0 : 1.5, false);
            }
        }
        WorldTexRegistryLockGuard regLock(st);
        if (skipLowerExtentWorldTextureResultLocked(st, payload, &outSrvSlot))
        {
            return true;
        }
        return commitDirectNativeWorldTextureLocked(st, payload, outSrvSlot);
    }

    struct AsyncWorldTexEncodeJob
    {
        U64 textureKey = 0u;
        U32 width = 0u;
        U32 height = 0u;
        U32 srcComponents = 4u;
        bool isAlphaOnlyFormat = false;
        U64 frameStamp = 0u;
        U64 globalEpoch = 0u;
        U64 keyEvictEpoch = 0u;
        WorldTextureSlotOwner owner;
        TaggedWorldTexAssetMeta assetMeta{};
        bool diskFirst = false; // the disk cache seems to have it
        bool gpuRoute = false;  // the graphics card may compress it
        LLPointer<LLImageRaw> decoded;      // the pixels: the decoded picture itself,
        std::vector<std::uint8_t> rawBytes; // or a copy

        U64 bytes() const noexcept
        {
            return decoded.notNull() ? static_cast<U64>(width) * height * srcComponents : static_cast<U64>(rawBytes.size());
        }
    };

    static std::mutex sAsyncTexEncodeMutex;
    static std::condition_variable sAsyncTexEncodeCv;
    static std::deque<AsyncWorldTexEncodeJob> sAsyncTexEncodeQueue;
    // Workers also observe stop under the cutover mutex, outside the encoder mutex.
    static std::atomic<bool> sAsyncTexEncodeStop{false};
    static bool sAsyncTexEncodeStarted = false;
    static std::array<std::thread, 8> sAsyncTexEncodeThreads;
    static U32 sAsyncTexEncodeActiveCount = 0u;
    static U64 sAsyncTexEncodeActiveBytes = 0u;
    static U64 sAsyncTexEncodeQueuedBytes = 0u;
    static U64 sAsyncTexEncodeDropped = 0u;
    static U64 sAsyncTexEncodeFullFallbacks = 0u;

    struct AsyncWorldTexActiveScope
    {
        U64 bytes;
        ~AsyncWorldTexActiveScope() noexcept
        {
            std::lock_guard<std::mutex> qlock(sAsyncTexEncodeMutex);
            --sAsyncTexEncodeActiveCount;
            sAsyncTexEncodeActiveBytes -= bytes;
        }
    };

    // False: the processor has to compress it.
    static bool queueForGpuBcn(const AsyncWorldTexEncodeJob& job, const std::uint8_t* pixels) noexcept
    {
        PendingGpuBcnRawJob gpuJob;
        if (sPendingGpuBcnQueuedBytes.load(std::memory_order_relaxed) + job.bytes() > kGpuBcnMaxQueuedRawBytes ||
            !preClassifyWorldTextureForGpuBcn(
                job.textureKey,
                nullptr,
                job.assetMeta.isImmutable ? job.assetMeta.assetUuid.data() : nullptr,
                job.assetMeta.fullWidth,
                job.assetMeta.fullHeight,
                job.width,
                job.height,
                pixels,
                false,
                job.srcComponents,
                job.isAlphaOnlyFormat,
                gpuJob))
        {
            return false;
        }
        gpuJob.enqueueEpoch = job.globalEpoch;
        if (job.owner.slot < kDirectNativeWorldTexSlotCount)
        {
            gpuJob.preReservedSlotIdx = job.owner.slot;
            gpuJob.preReservedSlotGen = job.owner.generation;
        }
        return enqueuePendingGpuBcnRawJob(std::move(gpuJob));
    }

    static void asyncWorldTexEncoderWorkerProc() noexcept
    {
        for (;;)
        {
            AsyncWorldTexEncodeJob job;
            {
                std::unique_lock<std::mutex> qlock(sAsyncTexEncodeMutex);
                sAsyncTexEncodeCv.wait(qlock, []() noexcept {
                    return sAsyncTexEncodeStop || !sAsyncTexEncodeQueue.empty();
                });
                if (sAsyncTexEncodeStop)
                {
                    return;
                }
                job = std::move(sAsyncTexEncodeQueue.front());
                sAsyncTexEncodeQueue.pop_front();
                const U64 popBytes = job.bytes();
                sAsyncTexEncodeQueuedBytes = (sAsyncTexEncodeQueuedBytes >= popBytes)
                    ? (sAsyncTexEncodeQueuedBytes - popBytes)
                    : 0u;
                ++sAsyncTexEncodeActiveCount;
                sAsyncTexEncodeActiveBytes += popBytes;
            }
            // Keep the raw-byte reservation until encode and commit have ended.
            const AsyncWorldTexActiveScope activeScope{job.bytes()};

            if (job.textureKey == 0u || job.bytes() == 0u)
            {
                continue;
            }

            // Fast lock-free cancellation check BEFORE expensive BCn compression.
            const U64 curGlobalEpoch = sAsyncWorldTexGlobalEpoch.load(std::memory_order_acquire);
            const U64 teleportCutoffFrame = sAsyncWorldTexTeleportCutoffFrame.load(std::memory_order_acquire);
            bool staleBeforeEncode = (job.globalEpoch != curGlobalEpoch);
            if (!staleBeforeEncode && !job.owner.restoreMip &&
                job.owner.slot >= kDirectNativeWorldTexSlotCount &&
                teleportCutoffFrame != 0u && job.frameStamp <= teleportCutoffFrame)
            {
                staleBeforeEncode = true;
            }
            if (!staleBeforeEncode && job.owner.slot < kDirectNativeWorldTexSlotCount)
            {
                const auto& stSnap = nativeCutoverState();
                if (stSnap.directPresentWorldTexKeyAtomic[job.owner.slot].load(std::memory_order_acquire) != job.textureKey ||
                    sWorldTexSlotGenerationAtomic[job.owner.slot].load(std::memory_order_acquire) != job.owner.generation)
                {
                    staleBeforeEncode = true;
                }
            }
            if (!staleBeforeEncode && !job.owner.restoreMip && job.owner.slot >= kDirectNativeWorldTexSlotCount)
            {
                if (sWorldTexKeyEvictEpoch[worldTexKeyEvictBucket(job.textureKey)].load(std::memory_order_acquire) !=
                    job.keyEvictEpoch)
                {
                    staleBeforeEncode = true;
                }
            }

            EncodedWorldTexturePayload payload;
            bool encodedOk = false;
            bool fromDiskCache = false;
            U16 diskHitFullW = 0u;
            U16 diskHitFullH = 0u;
            if (staleBeforeEncode)
            {
                std::lock_guard<std::mutex> qlock(sAsyncTexEncodeMutex);
                ++sAsyncTexEncodeDropped;
            }
            else
            {
                // Nobody writes to a decoded picture. One that has been scaled since then no longer fits the job.
                const LLImageDataSharedLock decodedLock(job.decoded.get());
                const LLImageRaw* decoded = job.decoded.get();
                const bool sameShape = decoded && decoded->getWidth() == job.width && decoded->getHeight() == job.height &&
                    static_cast<U32>(decoded->getComponents()) == job.srcComponents;
                const std::uint8_t* pixels = !decoded ? job.rawBytes.data() : sameShape ? decoded->getData() : nullptr;
                const bool useDiskCache = !job.owner.restoreMip && job.assetMeta.isImmutable &&
                    !worldTexRequiresLegacyEmissiveRgb(job.textureKey);
                if (useDiskCache && (job.diskFirst || !job.gpuRoute))
                {
                    const U32 targetW = worldTextureTargetDimension(job.width);
                    const U32 targetH = worldTextureTargetDimension(job.height);
                    const bool wantBc5 = (job.srcComponents == 3u || job.srcComponents == 4u) &&
                        !job.isAlphaOnlyFormat && worldBc5TrialWantsNormal(job.textureKey);
                    fromDiskCache = FiredodoD3D12DiskBcnCache::instance().tryReadPayloadOnWorker(
                        job.assetMeta.assetUuid.data(),
                        targetW,
                        targetH,
                        wantBc5,
                        job.textureKey,
                        payload,
                        &diskHitFullW,
                        &diskHitFullH);
                    encodedOk = fromDiskCache;
                }
                if (!encodedOk && pixels && job.gpuRoute && queueForGpuBcn(job, pixels))
                {
                    continue;
                }
                if (!encodedOk && pixels)
                {
                    encodedOk = encodeDirectNativeWorldTexturePayload(
                        job.textureKey,
                        job.width,
                        job.height,
                        pixels,
                        false,
                        job.srcComponents,
                        job.isAlphaOnlyFormat,
                        payload);
                    if (encodedOk && useDiskCache)
                    {
                        (void)FiredodoD3D12DiskBcnCache::instance().writePayloadAtomic(
                            job.assetMeta.assetUuid.data(),
                            job.assetMeta.fullWidth,
                            job.assetMeta.fullHeight,
                            payload);
                    }
                }
            }
            std::vector<std::uint8_t>().swap(job.rawBytes);
            job.decoded = nullptr;
            if (!encodedOk && !job.owner.restoreMip)
            {
                continue;
            }

            if (!job.owner.restoreMip)
            {
                if (sAsyncTexEncodeStop.load(std::memory_order_relaxed))
                {
                    continue;
                }
                PendingWorldTexStagingItem stageItem{};
                stageItem.payload = std::move(payload);
                stageItem.owner = job.owner;
                stageItem.enqueueEpoch = curGlobalEpoch;
                stageItem.isWarmDiskCacheCommit = fromDiskCache;
                if (fromDiskCache && job.assetMeta.isImmutable)
                {
                    stageItem.warmAssetUuid = job.assetMeta.assetUuid;
                    stageItem.warmFullW = job.assetMeta.fullWidth != 0u ? job.assetMeta.fullWidth : diskHitFullW;
                    stageItem.warmFullH = job.assetMeta.fullHeight != 0u ? job.assetMeta.fullHeight : diskHitFullH;
                }
                (void)enqueuePendingWorldTexStaging(std::move(stageItem));
                continue;
            }

            auto& st = nativeCutoverState();
            drainPendingWorldTexStagingLocked(st, 8u, 4ull * 1024ull * 1024ull, gHeadlessClient ? 25.0 : 1.5, false);
            bool logRestoreStaged = false;
            {
                WorldTexRegistryLockGuard regLock(st);
                if (sAsyncTexEncodeStop || !st.directPresentDevice)
                {
                    continue;
                }
                if (job.owner.restoreMip)
                {
                    const auto* demand = activeWorldTextureMipRestoreLocked(job.textureKey);
                    const bool valid = demand && !demand->forbidden && worldTextureMipRestoreOwnsSlotLocked(st, *demand) &&
                        demand->owner == job.owner && demand->encoding && WorldTraceClock::now() < demand->expires &&
                        encodedOk && payload.cappedSrcExtent >= demand->sourceExtent &&
                        payload.targetW >= demand->width && payload.targetH >= demand->height &&
                        (!demand->requiresDraw || (payload.chosenFormat == DXGI_FORMAT_R8G8B8A8_UNORM &&
                            payload.targetW == demand->width && payload.targetH == demand->height)) &&
                        !st.directPresentWorldTexDirty[demand->owner.slot];
                    endWorldTextureMipRestoreEncodeLocked(job.owner);
                    if (!valid) continue;
                }
                if (skipStaleWorldTextureOwnerLocked(st, job.textureKey, job.owner) ||
                    skipLowerExtentWorldTextureResultLocked(st, payload))
                {
                    continue;
                }
                U32 outSlot = 0u;
                if (commitDirectNativeWorldTextureLocked(st, payload, outSlot))
                {
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(outSlot);
                    if (wi < kDirectNativeWorldTexSlotCount)
                    {
                        if (job.frameStamp > st.directPresentWorldTexLastUsedFrame[wi])
                        {
                            st.directPresentWorldTexLastUsedFrame[wi] = job.frameStamp;
                        }
                        if (job.owner.restoreMip)
                        {
                            logRestoreStaged = true;
                        }
                    }
                }
            }
            if (logRestoreStaged)
            {
                LL_INFOS("Firedodo") << "D3D12WorldMipTrial stage=restoreStaged key=" << job.textureKey
                    << " sourceExtent=" << payload.cappedSrcExtent << LL_ENDL;
            }
        }
    }

    static void stopAsyncWorldTexEncoders() noexcept
    {
        clearPendingGpuBcnQueue();
        {
            std::lock_guard<std::mutex> qlock(sAsyncTexEncodeMutex);
            if (!sAsyncTexEncodeStarted)
            {
                return;
            }
            sAsyncTexEncodeStop = true;
            sAsyncTexEncodeQueue.clear();
            sAsyncTexEncodeQueuedBytes = 0u;
        }
        sAsyncTexEncodeCv.notify_all();
        for (std::thread& t : sAsyncTexEncodeThreads)
        {
            if (t.joinable())
            {
                t.join();
            }
        }
        std::lock_guard<std::mutex> qlock(sAsyncTexEncodeMutex);
        sAsyncTexEncodeStarted = false;
    }

    bool enqueueAsyncWorldTexEncode(
        U64 textureKey,
        U32 width,
        U32 height,
        const std::uint8_t* rawPixels,
        U32 srcComponents,
        bool isAlphaOnlyFormat,
        U64 frameStamp,
        const WorldTextureSlotOwner& owner,
        bool forceCpuOnly,
        LLImageRaw* decoded) noexcept
    {
        const std::size_t byteCount =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * static_cast<std::size_t>(srcComponents);
        if (byteCount == 0u || byteCount > 16u * 1024u * 1024u)
        {
            return false;
        }
        using namespace firedodo_step2a_raw;
        TaggedWorldTexAssetMeta taggedMeta{};
        if (!owner.restoreMip)
        {
            Span lookup(Stage::AssetLookup);
            if (!worldTexRequiresLegacyEmissiveRgb(textureKey))
                (void)lookupWorldTexAssetMeta(textureKey, taggedMeta);
        }

        bool preferWorkerDiskRead = false;
        if (!owner.restoreMip && taggedMeta.isImmutable)
        {
            const U32 targetW = worldTextureTargetDimension(width);
            const U32 targetH = worldTextureTargetDimension(height);
            const bool wantBc5 = (srcComponents == 3u || srcComponents == 4u) &&
                !isAlphaOnlyFormat && worldBc5TrialWantsNormal(textureKey);
            Span probe(Stage::DiskCandidateProbe);
            preferWorkerDiskRead =
                FiredodoD3D12DiskBcnCache::instance().hasCachedCandidateOrShardPendingFast(
                    taggedMeta.assetUuid.data(), targetW, targetH, wantBc5);
        }

        const bool gpuRoute = !forceCpuOnly &&
            !owner.restoreMip &&
            gpuBcnEnabled() &&
            !nextGenState().bcnComputeInitFailed &&
            !sAsyncTexEncodeStop.load(std::memory_order_relaxed) &&
            sHasLiveDirectPresentDevice.load(std::memory_order_acquire);
        // With the decoded picture at hand a worker does this. Copying a picture of 1024 x 1024 takes 1.5 ms here.
        if (gpuRoute && !decoded && !preferWorkerDiskRead &&
            (sPendingGpuBcnQueuedBytes.load(std::memory_order_relaxed) + byteCount <= kGpuBcnMaxQueuedRawBytes))
        {
            PendingGpuBcnRawJob gpuJob;
            if (preClassifyWorldTextureForGpuBcn(
                    textureKey,
                    nullptr,
                    taggedMeta.isImmutable ? taggedMeta.assetUuid.data() : nullptr,
                    taggedMeta.fullWidth,
                    taggedMeta.fullHeight,
                    width,
                    height,
                    rawPixels,
                    false,
                    srcComponents,
                    isAlphaOnlyFormat,
                    gpuJob))
            {
                if (owner.slot < kDirectNativeWorldTexSlotCount)
                {
                    gpuJob.preReservedSlotIdx = owner.slot;
                    gpuJob.preReservedSlotGen = owner.generation;
                }
                if (enqueuePendingGpuBcnRawJob(std::move(gpuJob)))
                {
                    return true;
                }
            }
        }

        // A successfully queued GPU job already owns a copy. Allocate a CPU
        // input only if this request still needs the CPU encoder.
        std::vector<std::uint8_t> rawCopy;
        if (!decoded) try
        {
            Span copy(Stage::CpuOwnedCopy);
            rawCopy.assign(rawPixels, rawPixels + byteCount);
            copy.copied(byteCount);
        }
        catch (...)
        {
            return false;
        }

        const U64 curGlobalEpoch = sAsyncWorldTexGlobalEpoch.load(std::memory_order_acquire);
        const U64 curKeyEvictEpoch =
            sWorldTexKeyEvictEpoch[worldTexKeyEvictBucket(textureKey)].load(std::memory_order_acquire);
        constexpr U64 kMaxAsyncEncodeQueuedBytes = 192ull * 1024ull * 1024ull;

        Span queue(Stage::CpuQueue);
        FiredodoD3D12DiskBcnCache::instance().primeMainThreadConfigIfUnset();
        {
            std::lock_guard<std::mutex> qlock(sAsyncTexEncodeMutex);
            if (sAsyncTexEncodeStop)
            {
                return false;
            }
            if (!sAsyncTexEncodeStarted)
            {
                sAsyncTexEncodeStarted = true;
                const U32 hwThreads = std::thread::hardware_concurrency();
                const U32 workerCount = std::clamp<U32>(
                    hwThreads > 0u ? (hwThreads / 2u) : 4u,
                    4u,
                    static_cast<U32>(sAsyncTexEncodeThreads.size()));
                for (U32 ti = 0u; ti < workerCount; ++ti)
                {
                    sAsyncTexEncodeThreads[ti] = std::thread(asyncWorldTexEncoderWorkerProc);
                }
            }
            for (auto& existing : sAsyncTexEncodeQueue)
            {
                if (existing.textureKey == textureKey &&
                    (existing.owner == owner || (!existing.owner.restoreMip && !owner.restoreMip)))
                {
                    const bool ownerChanged = !(existing.owner == owner);
                    if (ownerChanged || existing.keyEvictEpoch != curKeyEvictEpoch ||
                        std::max(width, height) >= std::max(existing.width, existing.height))
                    {
                        const U64 oldBytes = existing.bytes();
                        const U64 newBytes = static_cast<U64>(byteCount);
                        const U64 projectedQueued =
                            ((sAsyncTexEncodeQueuedBytes >= oldBytes) ? (sAsyncTexEncodeQueuedBytes - oldBytes) : 0u) + newBytes;
                        if (projectedQueued > kMaxAsyncEncodeQueuedBytes)
                        {
                            ++sAsyncTexEncodeFullFallbacks;
                            return false;
                        }
                        sAsyncTexEncodeQueuedBytes = projectedQueued;
                        existing.width = width;
                        existing.height = height;
                        existing.srcComponents = srcComponents;
                        existing.isAlphaOnlyFormat = isAlphaOnlyFormat;
                        existing.frameStamp = frameStamp;
                        existing.owner = owner;
                        existing.assetMeta = taggedMeta;
                        existing.globalEpoch = curGlobalEpoch;
                        existing.keyEvictEpoch = curKeyEvictEpoch;
                        existing.diskFirst = preferWorkerDiskRead;
                        existing.gpuRoute = gpuRoute;
                        existing.decoded = decoded;
                        existing.rawBytes = std::move(rawCopy);
                        queue.replaced();
                    }
                    else
                    {
                        queue.kept();
                        if (frameStamp > existing.frameStamp)
                        {
                            existing.frameStamp = frameStamp;
                            if (taggedMeta.isImmutable) existing.assetMeta = taggedMeta;
                            existing.globalEpoch = curGlobalEpoch;
                            existing.keyEvictEpoch = curKeyEvictEpoch;
                        }
                    }
                    ++sAsyncTexEncodeDropped;
                    return true;
                }
            }
            const U64 newJobBytes = static_cast<U64>(byteCount);
            if (sAsyncTexEncodeQueue.size() >= 768u ||
                (sAsyncTexEncodeQueuedBytes + newJobBytes) > kMaxAsyncEncodeQueuedBytes ||
                (sAsyncTexEncodeActiveBytes + sAsyncTexEncodeQueuedBytes + newJobBytes) > (320ull * 1024ull * 1024ull))
            {
                ++sAsyncTexEncodeFullFallbacks;
                return false;
            }
            AsyncWorldTexEncodeJob job;
            job.textureKey = textureKey;
            job.width = width;
            job.height = height;
            job.srcComponents = srcComponents;
            job.isAlphaOnlyFormat = isAlphaOnlyFormat;
            job.frameStamp = frameStamp;
            job.globalEpoch = curGlobalEpoch;
            job.keyEvictEpoch = curKeyEvictEpoch;
            job.owner = owner;
            job.assetMeta = taggedMeta;
            job.diskFirst = preferWorkerDiskRead;
            job.gpuRoute = gpuRoute;
            job.decoded = decoded;
            job.rawBytes = std::move(rawCopy);
            sAsyncTexEncodeQueuedBytes += newJobBytes;
            sAsyncTexEncodeQueue.push_back(std::move(job));
            queue.inserted();
        }
        sAsyncTexEncodeCv.notify_one();
        return true;
    }

    bool firedodoBcnCacheGpuBc7Enabled() noexcept
    {
        return gpuBc7Enabled();
    }

    U32 firedodoBcnCacheWorldBc5TrialSceneLimit() noexcept
    {
        return worldBc5TrialSceneLimit();
    }

    bool firedodoBcnCacheWorldBc5TrialWantsNormal(U64 key) noexcept
    {
        return worldBc5TrialWantsNormal(key);
    }

    U32 firedodoBcnCacheEnrollWorldTexRole(
        U64 key,
        bool normalOnly,
        U32 limit,
        bool* outInserted) noexcept
    {
        return enrollWorldTexRole(key, normalOnly, limit, outInserted);
    }

    bool firedodoBcnCacheWantsBc7MaterialQuality(U64 key) noexcept
    {
        return worldTexWantsBc7MaterialQuality(key);
    }

    U64 firedodoLoadAsyncWorldTexGlobalEpoch() noexcept
    {
        return sAsyncWorldTexGlobalEpoch.load(std::memory_order_acquire);
    }

    std::recursive_mutex& firedodoUiCoreRenderFrameMutex() noexcept
    {
        return renderFrameMutex();
    }

    bool firedodoUiCoreIsDirectNativeCmdListOpen() noexcept
    {
        return sDirectNativeCmdListOpen;
    }

    bool firedodoUiCoreIsDeviceRemoved(ID3D12Device* device, ID3D12Fence* fence) noexcept
    {
        return isNativeD3D12DeviceRemoved(device, fence);
    }

    bool firedodoUiCoreDrainQueueLocked(FiredodoD3D12NativeCutoverState& st, const char* reason) noexcept
    {
        return drainDirectNativeQueueLocked(st, reason);
    }

    bool firedodoUiCoreWaitForFenceLocked(
        ID3D12Fence* fence,
        HANDLE eventHandle,
        U64 targetValue,
        const char* reason) noexcept
    {
        return waitForDirectNativeFenceLocked(fence, eventHandle, targetValue, reason);
    }

    void firedodoUiCoreRetireDeferredResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 completedFence) noexcept
    {
        retireDirectNativeDeferredResourcesLocked(st, completedFence);
    }

    U64 firedodoUiCoreLoadWorldTexSlotGeneration(U32 slot) noexcept
    {
        return (slot < kDirectNativeWorldTexSlotCount)
            ? sWorldTexSlotGenerationAtomic[slot].load(std::memory_order_acquire)
            : 0u;
    }

    bool firedodoUiCoreAllocateSlabTexture2D(
        ID3D12Device* dev,
        const D3D12_RESOURCE_DESC& td,
        D3D12_RESOURCE_STATES initialState,
        ID3D12Resource*& outRes,
        U64& outAllocBytes) noexcept
    {
        return textureSlabAllocator().allocateTexture2D(
            dev, td, initialState, outRes, outAllocBytes, nullptr, false);
    }

    void firedodoUiCoreReapEmptyTextureSlabs(U32 keepWarmEmptySlabs) noexcept
    {
        textureSlabAllocator().reapEmptySlabs(keepWarmEmptySlabs);
    }

    void firedodoUiCoreLockWorldTexRegistry(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        const auto t0 = std::chrono::steady_clock::now();
        st.mutex.lock();
        const auto t1 = std::chrono::steady_clock::now();
        const U64 waitNs = static_cast<U64>(
            std::max<long long>(0ll, std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
        sWorldTexRegistryLockCount.fetch_add(1u, std::memory_order_relaxed);
        U64 curMax = sWorldTexRegistryMaxWaitNs.load(std::memory_order_relaxed);
        while (waitNs > curMax &&
               !sWorldTexRegistryMaxWaitNs.compare_exchange_weak(
                   curMax, waitNs, std::memory_order_relaxed, std::memory_order_relaxed))
        {
        }
    }

    void firedodoUiCoreUnlockWorldTexRegistry(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        st.mutex.unlock();
    }

    bool firedodoUiCoreRequireWorldTextureFullChannelsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 wi) noexcept
    {
        return requireWorldTextureFullChannelsLocked(st, wi);
    }

    void firedodoUiCoreRequireWorldBc5TrialColorLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 key) noexcept
    {
        requireWorldBc5TrialColorLocked(st, key);
    }

    bool firedodoUiCoreWorldMediaOwnsSlot(
        const FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        return worldMediaOwnsSlot(st, slot);
    }

    U32 firedodoUiCoreActiveViewerFrameCount32() noexcept
    {
        return activeViewerFrameCount32();
    }

    U64 firedodoUiCoreActiveViewerFrameCount64() noexcept
    {
        return activeViewerFrameCount64();
    }

    D3D12_CPU_DESCRIPTOR_HANDLE firedodoUiCoreUnifiedSvCpuHandle(
        ID3D12DescriptorHeap* heap,
        U32 descSize,
        U32 slot,
        U32 base,
        U32 idx) noexcept
    {
        return unifiedSvCpuHandle(heap, descSize, slot, base, idx);
    }

    D3D12_GPU_DESCRIPTOR_HANDLE firedodoUiCoreUnifiedSvGpuHandle(
        ID3D12DescriptorHeap* heap,
        U32 descSize,
        U32 slot,
        U32 base,
        U32 idx) noexcept
    {
        return unifiedSvGpuHandle(heap, descSize, slot, base, idx);
    }

    void firedodoUiCoreSetReversePainterDemotions(U32 count, bool addToTotal) noexcept
    {
        auto& ng = nextGenState();
        ng.uiReversePainterDemotionsLastFrame.store(count, std::memory_order_relaxed);
        if (addToTotal && count > 0u)
        {
            ng.uiReversePainterDemotionsTotal.fetch_add(count, std::memory_order_relaxed);
        }
    }

    void firedodoUiCoreSetRtt3DPreviewDraws(
        U32 replayed3D,
        U32 replayedSkinned,
        U32 replayedGltf) noexcept
    {
        auto& ng = nextGenState();
        ng.wave3cRtt3DPreviewDrawsLastFrame.store(replayed3D, std::memory_order_relaxed);
        if (replayed3D > 0u)
        {
            ng.wave3cRtt3DPreviewDrawsTotal.fetch_add(replayed3D, std::memory_order_relaxed);
        }
        if (replayedSkinned > 0u)
        {
            ng.wave3cRtt3DSkinnedDrawsTotal.fetch_add(replayedSkinned, std::memory_order_relaxed);
        }
        if (replayedGltf > 0u)
        {
            ng.wave3cRtt3DGltfPreviewDrawsTotal.fetch_add(replayedGltf, std::memory_order_relaxed);
        }
    }

    void firedodoUiCoreMarkUiDepthClearedBeforeHud() noexcept
    {
        nextGenState().wave3cUiDepthClearedBeforeHudLastFrame.store(1u, std::memory_order_relaxed);
    }

    bool firedodoUiCoreIsGpuBcnMediaEnabled() noexcept
    {
        return gpuBcnEnabled() && !nextGenState().bcnComputeInitFailed;
    }

    bool firedodoUiCoreIsGpuBcnMediaSourceShape(U32 width, U32 height) noexcept
    {
        return gpuBcnMediaSourceShape(width, height);
    }

    bool firedodoUiCoreEncodeWorldMediaPayload(
        U64 key,
        U32 width,
        U32 height,
        const U8* rgba,
        EncodedWorldTexturePayload& outPayload) noexcept
    {
        return encodeDirectNativeWorldTexturePayload(
            key, width, height, rgba, false, 4u, false, outPayload);
    }

    bool firedodoUiCoreCommitWorldMediaPayloadLocked(
        FiredodoD3D12NativeCutoverState& st,
        EncodedWorldTexturePayload& payload,
        U32& outSrvSlot) noexcept
    {
        return commitDirectNativeWorldTextureLocked(st, payload, outSrvSlot);
    }

    std::shared_ptr<GpuBcnMediaRefreshState> firedodoUiCoreBindInitialGpuBcnMediaJobLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 key,
        U32 slot,
        U64 revision,
        const std::vector<U8>& cpuBytes,
        std::size_t maxSlots) noexcept
    {
        return bindInitialGpuBcnMediaJobLocked(st, key, slot, revision, cpuBytes, maxSlots);
    }

    std::shared_ptr<GpuBcnMediaRefreshState> firedodoUiCoreGetGpuBcnMediaOwnerLocked(
        const FiredodoD3D12NativeCutoverState& st,
        U64 key) noexcept
    {
        return gpuBcnMediaOwnerLocked(st, key);
    }

    std::shared_ptr<void> firedodoUiCorePreClassifyGpuBcnMediaJob(
        U64 key,
        U32 width,
        U32 height,
        const U8* rgba) noexcept
    {
        try
        {
            auto job = std::make_shared<PendingGpuBcnRawJob>();
            if (!preClassifyWorldTextureForGpuBcn(
                    key, nullptr, nullptr, 0u, 0u, width, height, rgba, false, 4u, false, *job) ||
                !isGpuBcnMediaJobShape(*job))
            {
                return {};
            }
            return job;
        }
        catch (...)
        {
            return {};
        }
    }

    bool firedodoUiCoreTryQueueGpuBcnMediaRefreshLocked(
        FiredodoD3D12NativeCutoverState& st,
        const std::shared_ptr<void>& preparedJob,
        const std::shared_ptr<GpuBcnMediaRefreshState>& owner,
        U64 key,
        U32 slot,
        U64 slotGeneration,
        U64 revision) noexcept
    {
        if (!preparedJob || !owner) return false;
        auto& gpuJob = *static_cast<PendingGpuBcnRawJob*>(preparedJob.get());
        if (!owner->submittedFence || !st.directPresentFence || gpuJob.enqueueEpoch != owner->epoch ||
            owner->latestRevision.load(std::memory_order_acquire) != revision)
        {
            return false;
        }
        const U64 completed = st.directPresentFence->GetCompletedValue();
        if (completed == UINT64_MAX || completed < owner->submittedFence)
        {
            return false;
        }
        U64 none = 0u;
        if (!owner->queuedRevision.compare_exchange_strong(none, revision, std::memory_order_acq_rel))
        {
            return false;
        }
        try
        {
            gpuJob.mediaRefresh = std::make_unique<GpuBcnMediaRefreshTicket>(
                owner, key, slot, slotGeneration, revision, owner->epoch);
        }
        catch (...)
        {
            owner->queuedRevision.store(0u, std::memory_order_release);
            return false;
        }
        gpuJob.preReservedSlotIdx = slot;
        gpuJob.preReservedSlotGen = slotGeneration;
        if (canRecordGpuBcnMediaRefreshLocked(st, gpuJob, *gpuJob.mediaRefresh))
        {
            requeuePendingGpuBcnRawJob(gpuJob);
        }
        return true;
    }

    bool firedodoWorldPostIsEnhancedBarriersActive(ID3D12Device* dev) noexcept
    {
        return isEnhancedBarriersActiveForDevice(dev);
    }

    bool firedodoWorldPostIsTransientAliasingEnabled() noexcept
    {
        return transientAliasingEnabled();
    }

    void firedodoCoreMarkMasterSrvDescriptorDirtyLocked(U32 descIdx) noexcept
    {
        markMasterSrvDescriptorDirtyLocked(descIdx);
    }

    void firedodoCoreMarkAllMasterSrvSlotsFullSyncLocked() noexcept
    {
        markAllMasterSrvSlotsFullSyncLocked();
    }

    void firedodoCoreResetAllImpostorSlotEpochs() noexcept
    {
        resetAllImpostorSlotEpochs();
    }

    bool firedodoCoreIsTransientAliasingEnabled() noexcept
    {
        return transientAliasingEnabled();
    }

    bool firedodoCoreActiveIsSnapshot() noexcept
    {
        return activeIsSnapshot();
    }

    bool firedodoCoreActiveIsCubeSnapshot() noexcept
    {
        return activeIsCubeSnapshot();
    }

    const FiredodoRenderSettingsSnapshot& firedodoCoreActiveRenderSettings(
        FiredodoRenderSettingsSnapshot& fallbackStorage) noexcept
    {
        return activeRenderSettings(fallbackStorage);
    }

    bool firedodoCoreBindlessSceneTrialEnabled() noexcept
    {
        return bindlessSceneTrialEnabled();
    }

    bool firedodoCoreExecuteIndirectTrialEnabled() noexcept
    {
        return executeIndirectTrialEnabled();
    }

    bool firedodoCoreNativeMainReverseZTrialEnabled() noexcept
    {
        return nativeMainReverseZTrialEnabled();
    }

    bool firedodoCorePbrAlphaSidednessTrialEnabled() noexcept
    {
        return pbrAlphaSidednessTrialEnabled();
    }

    bool firedodoCorePbrAuthoredMaskTrialEnabled() noexcept
    {
        return pbrAuthoredMaskTrialEnabled();
    }

    bool firedodoCorePbrBrdfLutTrialEnabled() noexcept
    {
        return pbrBrdfLutTrialEnabled();
    }

    bool firedodoCorePbrCapturedIblTrialEnabled() noexcept
    {
        return pbrCapturedIblTrialEnabled();
    }

    bool firedodoCorePbrEmissiveRgbTrialEnabled() noexcept
    {
        return pbrEmissiveRgbTrialEnabled();
    }

    bool firedodoCorePbrGeometricAlphaTrialEnabled() noexcept
    {
        return pbrGeometricAlphaTrialEnabled();
    }

    bool firedodoCorePbrRoleUvTrialEnabled() noexcept
    {
        return pbrRoleUvTrialEnabled();
    }

    bool firedodoCorePersistentGpuSceneEnabled() noexcept
    {
        return persistentGpuSceneEnabled();
    }

    bool firedodoCoreRiggedPbrGeometricDepthTrialEnabled() noexcept
    {
        return riggedPbrGeometricDepthTrialEnabled();
    }

    bool firedodoCoreWboitTrialEnabled() noexcept
    {
        return wboitTrialEnabled();
    }

    bool firedodoCoreRiggedAlphaWboitEnabled() noexcept
    {
        return riggedAlphaWboitEnabled();
    }

    bool firedodoCoreExactRiggedOitEnabled() noexcept
    {
        return exactRiggedOitEnabled();
    }

    bool firedodoCoreGpuBc7Enabled() noexcept
    {
        return gpuBc7Enabled();
    }

    bool firedodoCoreWorldBc5TrialWantsNormal(U64 key) noexcept
    {
        return worldBc5TrialWantsNormal(key);
    }

    bool firedodoCoreWorldMediaOwnsSlot(const FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        return worldMediaOwnsSlot(st, wi);
    }

    bool firedodoCoreWorldTexRequiresLegacyEmissiveRgb(U64 key) noexcept
    {
        return worldTexRequiresLegacyEmissiveRgb(key);
    }

    bool firedodoCoreWorldTexIsLinearData(U64 key) noexcept
    {
        return worldTexIsLinearData(key);
    }

    U32 firedodoCoreWorldTextureTargetDimension(U32 sourceDimension) noexcept
    {
        return worldTextureTargetDimension(sourceDimension);
    }

    U32 firedodoCoreWarmUpShaderLibraryStep(U32 maxSteps) noexcept
    {
        return warmUpShaderLibraryStepInternal(
            FiredodoD3D12ShaderCompiler::instance(), maxSteps);
    }

    std::atomic<bool> sLastFrameDlssEvaluated{false};
    std::atomic<bool> sLastFrameDirectSwapChainComposite{false};
    std::atomic<bool> sSuppressSwapChainPresentForSnapshot{false};
std::atomic<bool> sSnapshotThumbnailPass{false};

    void firedodoCoreTraceWorldTextureGpu(U64 key, const char* stage, S32 extent, S32 detail) noexcept
    {
        traceWorldTextureGpu(key, stage, extent, detail);
    }

    FiredodoLocalProbePublicationProof* firedodoCoreGetLocalProbePublicationProof() noexcept
    {
        return sLocalProbePublicationProof;
    }

    bool firedodoCoreResetDirectNativeCommandListLocked(FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept
    {
        return resetDirectNativeCommandListLocked(st, slot);
    }

    void firedodoCoreSetDirectNativeCmdListOpen(bool open) noexcept
    {
        sDirectNativeCmdListOpen = open;
    }

    bool firedodoCorePbrSdrColorTrialRequested() noexcept
    {
        return pbrSdrColorTrialRequested();
    }

    bool firedodoCoreGpuMipFeedbackEnabled() noexcept
    {
        return gpuMipFeedbackEnabled();
    }
} // namespace firedodo_d3d12_cutover

using firedodo_d3d12_bc5::kTableSize;

void firedodoInvalidateD3D12WorldMedia(U64 owner, U32 epoch) noexcept
{
    auto& st = firedodo_d3d12_cutover::nativeCutoverState();
    WorldTexRegistryLockGuard regLock(st);
    if (owner == st.worldMedia.owner && epoch == st.worldMedia.epoch)
        firedodo_d3d12_cutover::clearWorldMediaLocked(st);
}

bool firedodoD3D12WorldMediaDrawCompleted(U64 owner, U32 epoch, U32 revision) noexcept
{
    auto& st = firedodo_d3d12_cutover::nativeCutoverState();
    WorldTexRegistryLockGuard regLock(st);
    const auto& media = st.worldMedia;
    if (!owner || owner != media.owner || !epoch || epoch != media.epoch || !revision ||
        revision != media.drawnRevision || revision != media.submittedRevision || !media.drawnFence ||
        st.directPresentSubmissionUnfenced || !st.directPresentFence ||
        !firedodo_d3d12_cutover::worldMediaOwnsSlot(st, media.slot)) return false;
    const U64 completed = st.directPresentFence->GetCompletedValue();
    return completed != UINT64_MAX && completed >= media.drawnFence;
}

S32 firedodoWorldTextureMipRestoreDiscard(U64 key, U32 width, U32 height,
    S32 desiredDiscard, S32 maxDiscard, bool mayStart) noexcept
{
    using namespace firedodo_d3d12_cutover;
    if (key == 0u) return -1;
    const bool restoreKey = key == sWorldTextureMipRestoreKey.load(std::memory_order_relaxed);
    if (!restoreKey && key != sWorldTextureMipCohortCandidateKey.load(std::memory_order_relaxed)) return -1;
    if (!firedodoIsNativeD3D12FullCutoverActive()) return -1;
    auto& st = nativeCutoverState();
    bool logRestoreRequested = false;
    U32 logSourceExtent = 0u;
    S32 discard = -1;
    {
        WorldTexRegistryLockGuard regLock(st);
        if (!restoreKey)
        {
            // Only the normal fetched-texture path can confirm that this source can be requested again.
            auto& candidate = sWorldTextureMipCohortCandidate;
            if (candidate.key == key && mayStart && !candidate.sourceConfirmed && WorldTraceClock::now() < candidate.deadline &&
                worldTextureMipCohortCandidateIsCurrentLocked(st, candidate))
            {
                const U32 wi = candidate.owner.slot;
                candidate.sourceConfirmed = findWorldTextureMipSourceDiscard(width, height, maxDiscard,
                    st.directPresentWorldTexWidth[wi], st.directPresentWorldTexHeight[wi], st.directPresentWorldTexSrcExtent[wi], true) >= 0;
                if (candidate.sourceConfirmed) ++sWorldTextureMipCohortSourceConfirmed;
            }
            return -1;
        }
        auto* active = activeWorldTextureMipRestoreLocked(key);
        if (!active || active->forbidden || !worldTextureMipRestoreOwnsSlotLocked(st, *active) || !st.directPresentDevice) return -1;
        auto& demand = *active;
        const U32 wi = demand.owner.slot;
        if (st.directPresentWorldTexDirty[wi]) return -1;
        const auto now = WorldTraceClock::now();
        const bool started = demand.expires != WorldTraceClock::time_point{};
        if (started && now >= demand.expires) return -1;
        if (!started && demand.offerDeadline != WorldTraceClock::time_point{} && now >= demand.offerDeadline) return -1;
        if (demand.encoding || now < demand.nextAttempt) return -1;
        discard = findWorldTextureMipSourceDiscard(width, height, maxDiscard,
            demand.width, demand.height, demand.sourceExtent, demand.requiresDraw);
        if (discard < 0) return -1;
        if (!started)
        {
            const U32 frame = LLFrameTimer::getFrameCount();
            const U64 submitted = st.worldTexLastSubmittedFrame[wi];
            const bool recentlyUsed = demand.requiresDraw
                ? submitted != 0u && frame - static_cast<U32>(submitted - 1u) <= 12u
                : st.directPresentWorldTexLastUsedFrame[wi] + 12u >= frame;
            if (!mayStart || desiredDiscard < 0 || desiredDiscard > discard ||
                !recentlyUsed ||
                !worldTextureMipTrialHasHeadroom(st.directPresentDevice, demand.allocationBytes)) return -1;
            demand.expires = now + std::chrono::seconds(demand.requiresDraw ? 5 : 90);
            logRestoreRequested = true;
            logSourceExtent = demand.sourceExtent;
        }
    }
    if (logRestoreRequested)
    {
        LL_INFOS("Firedodo") << "D3D12WorldMipTrial stage=restoreRequested key=" << key
            << " sourceExtent=" << logSourceExtent << " discard=" << discard << LL_ENDL;
    }
    return discard;
}

void firedodoWorldTextureMipRestoreFetchState(U64 key, bool fetching) noexcept
{
    using namespace firedodo_d3d12_cutover;
    if (key == 0u || isNativeCutoverStateDestroyed() ||
        key != sWorldTextureMipRestoreKey.load(std::memory_order_relaxed))
    {
        return;
    }
    auto& st = nativeCutoverState();
    WorldTexRegistryLockGuard regLock(st);
    auto* demand = activeWorldTextureMipRestoreLocked(key);
    if (!demand) return;
    demand->fetching = fetching;
    if (fetching && !demand->abandoned)
        demand->expires = WorldTraceClock::now() + std::chrono::seconds(90);
}

void firedodoCancelWorldTextureMipRestore(U64 key) noexcept
{
    using namespace firedodo_d3d12_cutover;
    if (key == 0u || isNativeCutoverStateDestroyed()) return;
    auto& st = nativeCutoverState();
    bool logForbidden = false;
    {
        WorldTexRegistryLockGuard regLock(st);
        auto* demand = activeWorldTextureMipRestoreLocked(key);
        if (!demand || !worldTextureMipRestoreOwnsSlotLocked(st, *demand)) return;
        demand->forbidden = true;
        logForbidden = true;
    }
    if (logForbidden)
    {
        LL_INFOS("Firedodo") << "D3D12WorldMipTrial stage=restoreForbidden key=" << key << LL_ENDL;
    }
}

bool firedodo_d3d12_login_media::stage(std::span<const std::uint8_t> source, U32 width, U32 height,
    const void* browser) noexcept
{
    (void)source;
    (void)width;
    (void)height;
    (void)browser;
    return false;
}

void firedodo_d3d12_login_media::invalidate(const void* browser) noexcept
{
    (void)browser;
}

void firedodo_d3d12_login_media::beginOverlay() noexcept
{
}

void firedodo_d3d12_login_media::noteLegacyDraw() noexcept
{
}

bool firedodo_d3d12_login_media::claimDraw(const void* browser, U32 width, U32 height, const Placement& placement) noexcept
{
    (void)browser;
    (void)width;
    (void)height;
    (void)placement;
    return false;
}

void firedodo_d3d12_startup_screen::beginFrame() noexcept
{
}

void firedodo_d3d12_startup_screen::releaseImage() noexcept
{
}

bool firedodo_d3d12_startup_screen::claimDraw(const LLImageRaw& image, const Viewport& viewport, U32 width, U32 height)
{
    (void)image;
    (void)viewport;
    (void)width;
    (void)height;
    return false;
}

bool firedodo_d3d12_startup_screen::holdAfterPresentAttempt(bool directRendered) noexcept
{
    (void)directRendered;
    return false;
}

bool firedodo_d3d12_debug_text::claimTerminalLine(const firedodo_native::SkyTextureSnapshot& page,
    std::span<const TerminalVertex> vertices, U32 width, U32 height) noexcept
{
    (void)page;
    (void)vertices;
    (void)width;
    (void)height;
    return false;
}

bool firedodo_d3d12_debug_text::claimFullOverlay(std::span<const firedodo_native::SkyTextureSnapshot> pages,
    std::span<const TerminalVertex> vertices, std::span<const FullOverlayRun> runs,
    U32 width, U32 height, U32 lines) noexcept
{
    (void)pages;
    (void)vertices;
    (void)runs;
    (void)width;
    (void)height;
    (void)lines;
    return false;
}

bool firedodo_d3d12_startup_menu::claimLateDraw(const void* owner, PixelRect clip, U32 width, U32 height,
    std::span<const firedodo_native::SkyTextureSnapshot> pages, std::span<const TerminalVertex> vertices,
    std::span<const FullOverlayRun> runs) noexcept
{
    (void)owner;
    (void)clip;
    (void)width;
    (void)height;
    (void)pages;
    (void)vertices;
    (void)runs;
    return false;
}

bool firedodo_d3d12_startup_menu::finishSubmission(const void* owner) noexcept
{
    (void)owner;
    return false;
}

bool firedodo_d3d12_debug_text::finishTerminalLineSubmission() noexcept
{
    return false;
}

bool firedodo_d3d12_debug_text::stageAtlasPages(AtlasPages&& pages) noexcept
{
    if (pages.empty() || pages.size() > kMaxAtlasPages) return false;
    auto& st = firedodo_d3d12_cutover::nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(renderFrameMutex());
    if (!st.directPresentDevice || !st.directPresentQueue) return false;

    firedodo_d3d12_cutover::sPendingDebugTextAtlas = firedodo_d3d12_cutover::PendingDebugTextAtlas{
        LLFrameTimer::getFrameCount(), std::move(pages)};
    return true;
}

const LLUUID& firedodoWorldBc5TrialTexture() noexcept
{
    static const LLUUID target = [] {
        LLUUID id;
        const char* value = std::getenv("FIREDODO_D3D12_BC5_NORMAL");
        if (value && std::strcmp(value, "0") != 0 && std::strcmp(value, "off") != 0 &&
            !firedodoWorldBc5TrialUsesSelection() && !firedodoWorldBc5TrialUsesScene() && !id.set(value, false))
            id.setNull();
        return id;
    }();
    return target;
}

bool firedodoWorldBc5TrialUsesSelection() noexcept
{
    static const bool enabled = [] {
        const char* value = std::getenv("FIREDODO_D3D12_BC5_NORMAL");
        return value && std::strcmp(value, "selection") == 0;
    }();
    return enabled;
}

bool firedodoWorldBc5TrialUsesScene() noexcept
{
    return worldBc5TrialSceneLimit() != 0u;
}

bool firedodoWorldBc5TrialUsesEarlyRawRoles() noexcept
{
    return worldBc5NormalEnabled();
}

bool firedodoWorldBc5RawCensusEnabled() noexcept
{
    static const bool enabled = []() {
        const char* value = std::getenv("FIREDODO_D3D12_BC5_RAW_CENSUS");
        return value && std::strcmp(value, "1") == 0;
    }();
    return enabled;
}

U32 firedodoNoteWorldBc5TrialUse(U64 textureKey, bool isGltfNormal, bool sceneTrial) noexcept
{
    using namespace firedodo_d3d12_cutover;
    if (textureKey == 0u || !worldBc5NormalEnabled()) return 0xFFFFFFFFu;
    const U32 limit = sceneTrial ? worldBc5TrialSceneLimit() : 1u;
    if (limit == 0u) return 0xFFFFFFFFu;

    const WorldTexRole existingRole = worldTexRoleOf(textureKey);
    if (existingRole != WorldTexRole::Unknown)
    {
        if (isGltfNormal || existingRole == WorldTexRole::FullChannelsRequired)
        {
            return isGltfNormal ? worldTexRoleSlotOf(textureKey) : 0xFFFFFFFFu;
        }
        auto& st = nativeCutoverState();
        WorldTexRegistryLockGuard regLock(st);
        requireWorldBc5TrialColorLocked(st, textureKey);
        return 0xFFFFFFFFu;
    }

    if (!isGltfNormal)
    {
        (void)markWorldTexFullChannelsRole(textureKey);
        return 0xFFFFFFFFu;
    }
    if (worldBc5TrialRawOnly())
    {
        return 0xFFFFFFFFu;
    }

    bool inserted = false;
    const U32 slotId = enrollWorldTexRole(textureKey, true, limit, &inserted);
    if (inserted && slotId != 0xFFFFFFFFu && !sceneTrial)
    {
        LL_INFOS("Firedodo") << "D3D12WorldBc5Trial stage=firstUse key=" << textureKey
            << " gltfNormal=" << isGltfNormal << " scene=" << sceneTrial << LL_ENDL;
    }
    return slotId;
}

U64 firedodoQueryD3D12TrackedUploadRingBytes() noexcept
{
    return firedodo_d3d12_cutover::sTrackedUploadRingBytesAtomic.load(std::memory_order_relaxed);
}

U32 firedodoWorldBc5TrialRawExtent(U64 textureKey) noexcept
{
    using namespace firedodo_d3d12_cutover;
    if (worldTexRoleOf(textureKey) == WorldTexRole::Unknown) return 0u;

    auto& st = nativeCutoverState();
    WorldTexRegistryLockGuard regLock(st);
    const auto it = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(textureKey));
    if (it == st.directPresentWorldTexKeyToSlotIdx.end()) return 0u;
    const U32 wi = it->second;
    if (wi >= kDirectNativeWorldTexSlotCount || st.directPresentWorldTexKey[wi] != textureKey ||
        st.directPresentWorldTexWidth[wi] < 64u || st.directPresentWorldTexHeight[wi] < 64u) return 0u;

    const bool stagedBc5 = st.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM;
    const bool needsFormat = stagedBc5 != worldBc5TrialWantsNormal(textureKey);
    return needsFormat ? st.directPresentWorldTexSrcExtent[wi] : 0u;
}

bool firedodoRememberD3D12FastCachePreview(U64 textureKey, U32 width, U32 height, U32 components,
    const std::uint8_t* pixels, std::size_t byteCount) noexcept
{
    if (textureKey == 0u || !pixels || width == 0u || width > 64u || height == 0u || height > 64u ||
        (components != 3u && components != 4u))
    {
        return false;
    }

    const std::size_t size = static_cast<std::size_t>(width) * height * components;
    std::lock_guard<std::mutex> lock(sFastCachePreviewMutex);
    auto& preview = fastCachePreviewForKey(textureKey);
    if (size > preview.pixels.size() || size > byteCount) return false;

    preview.key = textureKey;
    preview.expires = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    preview.width = width;
    preview.height = height;
    preview.components = components;
    std::memcpy(preview.pixels.data(), pixels, size);
    return true;
}

bool firedodoStageD3D12FastCachePreview(U64 textureKey, U32& outSlot) noexcept
{
    if (textureKey == 0u)
    {
        return false;
    }
    auto& st = nativeCutoverState();
    {
        WorldTexRegistryLockGuard regLock(st);
        const auto itRes = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(textureKey));
        if (itRes != st.directPresentWorldTexKeyToSlotIdx.end())
        {
            const U32 wi = itRes->second;
            if (wi < kDirectNativeWorldTexSlotCount &&
                st.directPresentWorldTexKey[wi] == textureKey &&
                (st.directPresentWorldTexSubmittedExtent[wi] != 0u || st.directPresentWorldTexDirty[wi]))
            {
                outSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                return true;
            }
        }
    }

    std::optional<FastCachePreview> preview;
    {
        std::lock_guard<std::mutex> lock(sFastCachePreviewMutex);
        auto& entry = fastCachePreviewForKey(textureKey);
        const auto now = std::chrono::steady_clock::now();
        if (entry.key != textureKey || entry.expires <= now)
        {
            return false;
        }
        // Fas 19 (Problem B): Keep FastCache preview non-destructively (do NOT zero entry.key)
        // so the preview survives world-slot eviction under VRAM pressure while full mips queue.
        const auto refreshedExpiry = now + std::chrono::seconds(180);
        if (entry.expires < refreshedExpiry)
        {
            entry.expires = refreshedExpiry;
        }
        preview.emplace(entry);
    }

    traceWorldTextureGpu(textureKey, "fastCachePreviewOffered",
        static_cast<S32>(std::max(preview->width, preview->height)), 0);
    EncodedWorldTexturePayload payload;
    const U32 previewComps = (preview->components == 4u) ? 4u : 3u;
    if (!encodeDirectNativeWorldTexturePayload(textureKey, preview->width, preview->height,
            preview->pixels.data(), false, previewComps, false, payload, true))
    {
        return false;
    }
    {
        static thread_local U32 sLastInlinePreviewDrainFrame = 0u;
        const U32 curDrainFr = LLFrameTimer::getFrameCount();
        if (gHeadlessClient || sLastInlinePreviewDrainFrame != curDrainFr)
        {
            sLastInlinePreviewDrainFrame = curDrainFr;
            firedodo_d3d12_cutover::drainPendingWorldTexStagingLocked(st, 8u, 4ull * 1024ull * 1024ull, gHeadlessClient ? 25.0 : 1.5, false);
        }
    }
    WorldTexRegistryLockGuard regLock(st);
    return firedodo_d3d12_cutover::commitDirectNativeWorldTextureLocked(st, payload, outSlot, true);
}

bool firedodoIsD3D12WorldTextureUnderPressure() noexcept
{
    return firedodo_d3d12_cutover::nativeCutoverState().worldTexResidencyPressure.load(std::memory_order_relaxed);
}

bool firedodoShouldHoldD3D12WorldMipUpgrade(U64 key, U32 requestedExtent) noexcept
{
    using namespace firedodo_d3d12_cutover;
    const U32 pressureMaxDim = sWorldTexPressureMaxDimAtomic.load(std::memory_order_relaxed);
    const U32 minResidentExtent = std::min<U32>(1024u, std::max<U32>(512u, pressureMaxDim));
    if (key == 0u || requestedExtent <= minResidentExtent) return false;
    auto& st = nativeCutoverState();
    WorldTexRegistryLockGuard regLock(st);
    constexpr U32 coldFrames = D3D12WorldTextureDrawAgeCounts::windowViewerFrames;
    const U32 frame = LLFrameTimer::getFrameCount();
    if (!st.directPresentWorldStarted || !st.directPresentDevice || st.localProbePendingScene ||
        st.worldTexTrackedSubmissions < coldFrames || st.worldTexFirstTrackedFrame == 0u ||
        frame - static_cast<U32>(st.worldTexFirstTrackedFrame - 1u) <= coldFrames) return false;
    const auto slot = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(key));
    if (slot == st.directPresentWorldTexKeyToSlotIdx.end()) return false;
    const U32 wi = slot->second;
    if (wi >= kDirectNativeWorldTexSlotCount || st.directPresentWorldTexKey[wi] != key) return false;

    const U32 submitted = st.directPresentWorldTexSubmittedExtent[wi];
    const U64 lastDraw = st.worldTexLastSubmittedFrame[wi];
    auto* resource = st.directPresentWorldTexD3D12[wi];
    const bool coldEnough =
        (pressureMaxDim < kDirectNativeWorldTexDim && submitted >= pressureMaxDim) ||
        (lastDraw == 0u || frame - static_cast<U32>(lastDraw - 1u) > coldFrames);
    return submitted >= minResidentExtent && requestedExtent > submitted && resource &&
        st.directPresentWorldTexResourceInSrvState[wi] && !st.directPresentWorldTexDirty[wi] &&
        st.directPresentWorldTexSrcExtent[wi] != 0u && st.directPresentWorldTexFirstResidentMip[wi] == 0u &&
        coldEnough &&
        !worldTextureMipSourceCapturedByProbe(st, resource);
}

firedodo_d3d12_texture_flow::Backlog firedodoGetD3D12TextureBacklog() noexcept
{
    using namespace firedodo_d3d12_cutover;
    firedodo_d3d12_texture_flow::Backlog result;
    result.pendingUploadCount =
        sDirtyWorldTexUploadCountAtomic.load(std::memory_order_relaxed) +
        sPendingWorldTexStagingCount.load(std::memory_order_relaxed);
    result.pendingUploadBytes =
        sDirtyWorldTexUploadBytesAtomic.load(std::memory_order_relaxed) +
        sPendingWorldTexStagingBytes.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> qlock(sAsyncTexEncodeMutex);
        result.asyncCount = static_cast<U32>(sAsyncTexEncodeQueue.size()) + sAsyncTexEncodeActiveCount;
        result.asyncBytes = sAsyncTexEncodeActiveBytes + sAsyncTexEncodeQueuedBytes;
        result.asyncDropped = sAsyncTexEncodeDropped;
        result.asyncFullFallbacks = sAsyncTexEncodeFullFallbacks;
    }
    result.asyncCount += sPendingGpuBcnQueuedCount.load(std::memory_order_relaxed);
    result.asyncBytes += static_cast<U64>(sPendingGpuBcnQueuedBytes.load(std::memory_order_relaxed));
    return result;
}

static std::atomic<U64> sWorldRawNotNeededTotal{0u};

std::uint64_t firedodoWorldRawNotNeededTotal() noexcept
{
    return sWorldRawNotNeededTotal.load(std::memory_order_relaxed);
}

bool firedodoNotifyWorldTextureRawCreated(
    U64 textureKey,
    U32 width,
    U32 height,
    const std::uint8_t* rawPixels,
    U32 srcComponents,
    bool isAlphaOnlyFormat,
    bool allowNewSlotAllocation,
    firedodo_d3d12_bc5::RawRole role,
    U32& earlyTrial,
    bool observeBc5Raw,
    LLImageRaw* decoded) noexcept
{
    using firedodo_d3d12_bc5::RawRole;
    earlyTrial = 0xFFFFFFFFu;
    if (textureKey == 0u || width == 0u || height == 0u || !rawPixels ||
        srcComponents < 1u || srcComponents > 4u)
    {
        return false;
    }
    const U32 cappedSrcExtent = std::min<U32>(std::max<U32>(width, height), kDirectNativeWorldTexDim);
    const bool isCoarsePreview =
        firedodo_d3d12_cutover::isWorldTexTaggedCoarsePreview(textureKey, width, height);
    const U32 effectiveSrcExtent = isCoarsePreview ? 0u : cappedSrcExtent;
    const U64 curTexFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
    auto& st = nativeCutoverState();
    const auto canNominate = [=]() noexcept {
        return !isCoarsePreview &&
            role == RawRole::NormalOnly &&
            (srcComponents == 3u || srcComponents == 4u) &&
            !isAlphaOnlyFormat &&
            width >= 64u && height >= 64u &&
            (width & 3u) == 0u && (height & 3u) == 0u;
    };
    const bool observedCandidate = observeBc5Raw && canNominate();
    const U32 savingsBytes = observedCandidate ? estimateWorldBc5RawSavingsBytes(width, height) : 0u;

    if (!observeBc5Raw &&
        role != RawRole::FullChannels &&
        textureKey != firedodo_d3d12_cutover::sWorldTextureMipRestoreKey.load(std::memory_order_relaxed))
    {
        firedodo_d3d12_cutover::WorldTexStagedMirrorInfo mirrorInfo{};
        if (firedodo_d3d12_cutover::queryWorldTexStagedMirror(textureKey, mirrorInfo) &&
            mirrorInfo.stagedOrResident)
        {
            if (isCoarsePreview)
            {
                return true;
            }
            const bool trialKey = worldTexRoleOf(textureKey) != WorldTexRole::Unknown;
            const bool stagedBc5 = (mirrorInfo.format == static_cast<U16>(DXGI_FORMAT_BC5_UNORM));
            const bool wantsBc5 = (srcComponents == 3u || srcComponents == 4u) &&
                !isAlphaOnlyFormat && worldBc5TrialWantsNormal(textureKey);
            const bool needsTrialFormat = trialKey && (stagedBc5 != wantsBc5);
            if (!needsTrialFormat && effectiveSrcExtent <= mirrorInfo.srcExtent)
            {
                sWorldRawNotNeededTotal.fetch_add(1u, std::memory_order_relaxed);
                return true;
            }
        }
    }

    if (sPendingWorldTexStagingCount.load(std::memory_order_relaxed) >= 512u)
    {
        firedodo_d3d12_cutover::drainPendingWorldTexStagingLocked(
            st, 4u, 2ull * 1024ull * 1024ull, gHeadlessClient ? 25.0 : 0.35, false);
    }

    WorldTextureSlotOwner owner;
    {
        WorldTexRegistryLockGuard regLock(st);
        auto* censusEntry = observeBc5Raw ? worldBc5RawCensusLocked().observe(textureKey, role, savingsBytes) : nullptr;
        if (role == RawRole::FullChannels && firedodoWorldBc5TrialUsesEarlyRawRoles())
        {
            requireWorldBc5TrialColorLocked(st, textureKey);
        }
        auto itExisting = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(textureKey));
        if (itExisting != st.directPresentWorldTexKeyToSlotIdx.end())
        {
            const U32 wi = itExisting->second;
            if (wi < kDirectNativeWorldTexSlotCount && st.directPresentWorldTexKey[wi] == textureKey)
            {
                if (isCoarsePreview)
                {
                    return true;
                }
                const bool trialKey = worldTexRoleOf(textureKey) != WorldTexRole::Unknown;
                const bool stagedBc5 = st.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM;
                const bool wantsBc5 = (srcComponents == 3u || srcComponents == 4u) &&
                    !isAlphaOnlyFormat && worldBc5TrialWantsNormal(textureKey);
                const bool needsTrialFormat = trialKey && (stagedBc5 != wantsBc5);
                const U32 stagedExtent = st.directPresentWorldTexSrcExtent[wi];
                // Active mip restoration reuses the existing slot even when the caller may allocate a new one.
                const bool restoreRaw = cappedSrcExtent == stagedExtent && !needsTrialFormat &&
                    beginWorldTextureMipRestoreEncodeLocked(st, textureKey, width, height, owner);
                if (!restoreRaw && (cappedSrcExtent < stagedExtent ||
                    (cappedSrcExtent == stagedExtent && !needsTrialFormat)))
                {
                    sWorldRawNotNeededTotal.fetch_add(1u, std::memory_order_relaxed);
                    return true;
                }
                if (!allowNewSlotAllocation && !restoreRaw &&
                    curTexFrame > 600u &&
                    st.directPresentWorldTexLastUsedFrame[wi] + 600u < curTexFrame)
                {
                    return false;
                }
                if (!allowNewSlotAllocation && !restoreRaw)
                {
                    owner = {wi, st.directPresentWorldTexSlotGeneration[wi]};
                }
            }
        }
        else
        {
            if (isCoarsePreview)
            {
                firedodo_d3d12_cutover::WorldTexStagedMirrorInfo mirrorInfo{};
                if (firedodo_d3d12_cutover::queryWorldTexStagedMirror(textureKey, mirrorInfo) &&
                    mirrorInfo.stagedOrResident)
                {
                    return true;
                }
            }
            bool isWantedByScene = allowNewSlotAllocation;
            if (!isWantedByScene)
            {
                auto itWanted = st.directPresentWantedTexKeyLastFrame.find(static_cast<std::uintptr_t>(textureKey));
                if (itWanted != st.directPresentWantedTexKeyLastFrame.end() &&
                    (curTexFrame <= 1800u || itWanted->second + 1800u >= curTexFrame))
                {
                    isWantedByScene = true;
                }
                else if (!st.worldTexResidencyPressure.load(std::memory_order_relaxed) &&
                         st.residentWorldTexGpuCount < (kDirectNativeWorldTexSlotCount * 3u) / 4u)
                {
                    // Admit early FastCache/bootstrap previews even before frame 1 (directPresentDevice not yet bound).
                    isWantedByScene = true;
                }
            }
            if (!isWantedByScene)
            {
                return false;
            }
            bool canAllocateSlot =
                !st.freeWorldTexSlots.empty() ||
                (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount) ||
                sWorldTexHasAllocatableSlotAtomic.load(std::memory_order_relaxed);
            if (!canAllocateSlot && !isCoarsePreview)
            {
                canAllocateSlot =
                    (firedodo_d3d12_cutover::selectEvictableWorldTexSlotClockLocked(
                         st, curTexFrame, &st.sceneTextureKeyPacket, true) < kDirectNativeWorldTexSlotCount);
            }
            if (!canAllocateSlot)
            {
                return false;
            }
        }
        // An ordinary admitted source can reveal its role before encode. Keep equal-extent
        // mip restores in their existing format and do not reoffer an already accepted source.
        if (!owner.restoreMip && !isCoarsePreview && (observeBc5Raw ? observedCandidate : canNominate()))
        {
            if (censusEntry)
                censusEntry->admittedSavingsBytes = std::max(censusEntry->admittedSavingsBytes, savingsBytes);
            if (firedodoWorldBc5TrialUsesEarlyRawRoles() &&
                worldTexRoleOf(textureKey) == WorldTexRole::Unknown)
            {
                bool inserted = false;
                const U32 slotId = enrollWorldTexRole(
                    textureKey, true, worldBc5TrialSceneLimit(), &inserted);
                if (inserted && slotId != 0xFFFFFFFFu)
                {
                    ++sWorldBc5EarlyRawKeys;
                    if (slotId < kTableSize)
                    {
                        earlyTrial = slotId;
                    }
                }
            }
        }
    }

    if (owner.restoreMip ||
        (!isCoarsePreview && static_cast<std::size_t>(width) * static_cast<std::size_t>(height) >= 64u * 64u))
    {
        if (firedodo_d3d12_cutover::enqueueAsyncWorldTexEncode(
                textureKey,
                width,
                height,
                rawPixels,
                srcComponents,
                isAlphaOnlyFormat,
                curTexFrame,
                owner,
                false,
                decoded))
        {
            if (owner.restoreMip)
            {
                traceWorldTextureGpu(textureKey, "restoreRawHandoff", static_cast<S32>(width), static_cast<S32>(height));
            }
            return true;
        }
        if (owner.restoreMip)
        {
            WorldTexRegistryLockGuard regLock(st);
            firedodo_d3d12_cutover::endWorldTextureMipRestoreEncodeLocked(owner);
        }
        return false;
    }

    firedodo_d3d12_cutover::EncodedWorldTexturePayload payload;
    if (!firedodo_d3d12_cutover::encodeDirectNativeWorldTexturePayload(
            textureKey,
            width,
            height,
            rawPixels,
            false,
            srcComponents,
            isAlphaOnlyFormat,
            payload,
            isCoarsePreview))
    {
        return false;
    }

    firedodo_d3d12_cutover::PendingWorldTexStagingItem smallStageItem{};
    smallStageItem.payload = std::move(payload);
    smallStageItem.owner = owner;
    smallStageItem.enqueueEpoch = sAsyncWorldTexGlobalEpoch.load(std::memory_order_acquire);
    smallStageItem.previewOnly = isCoarsePreview;
    return firedodo_d3d12_cutover::enqueuePendingWorldTexStaging(std::move(smallStageItem));
}

bool firedodoNotifyWorldTextureRawCreated(
    U64 textureKey,
    U32 width,
    U32 height,
    const std::uint8_t* rawPixels,
    U32 srcComponents,
    bool isAlphaOnlyFormat,
    bool allowNewSlotAllocation) noexcept
{
    U32 unusedTrial = 0xFFFFFFFFu;
    return firedodoNotifyWorldTextureRawCreated(textureKey, width, height, rawPixels, srcComponents,
        isAlphaOnlyFormat, allowNewSlotAllocation, firedodo_d3d12_bc5::RawRole::Unknown, unusedTrial);
}

namespace
{
    FiredodoRenderThread& directNativeRenderThread() noexcept
    {
        static FiredodoRenderThread* const sRenderThread = new FiredodoRenderThread();
        return *sRenderThread;
    }

    bool spansFitDeltaAndTotal(
        const std::vector<::FiredodoRiggedBindCopySpan>& spans,
        std::size_t deltaCount,
        U32 totalCount) noexcept
    {
        for (const auto& sp : spans)
        {
            if (sp.elementCount == 0u) continue;
            if (static_cast<U64>(sp.srcDeltaOffset) + static_cast<U64>(sp.elementCount) >
                    static_cast<U64>(deltaCount) ||
                static_cast<U64>(sp.dstBaseOffset) + static_cast<U64>(sp.elementCount) >
                    static_cast<U64>(totalCount))
            {
                return false;
            }
        }
        return true;
    }

    void restoreUnconsumedCutoverSlotDeltas(
        firedodo_d3d12_cutover::CutoverScenePacketSlot& slot) noexcept
    {
        using namespace firedodo_d3d12_cutover;
        const bool hasStaticDeltas =
            !slot.staticArenaDeltaVertices.empty() ||
            !slot.staticArenaDeltaIndices.empty() ||
            !slot.staticArenaStagedVertSpans.empty() ||
            !slot.staticArenaStagedIdxSpans.empty() ||
            slot.staticArenaForceShrinkOrReset;
        if (hasStaticDeltas)
        {
            try
            {
                auto& st = nativeCutoverState();
                std::lock_guard<std::mutex> stLock(st.mutex);
                if (st.staticArenaGeneration == slot.staticArenaGeneration)
                {
                    auto& spanSt = staticArenaCopySpanState();
                    const bool vertOk = spansFitDeltaAndTotal(
                        slot.staticArenaStagedVertSpans,
                        slot.staticArenaDeltaVertices.size(),
                        slot.staticArenaTotalVerts);
                    const bool idxOk = spansFitDeltaAndTotal(
                        slot.staticArenaStagedIdxSpans,
                        slot.staticArenaDeltaIndices.size(),
                        slot.staticArenaTotalIndices);
                    if (vertOk && !slot.staticArenaDeltaVertices.empty())
                    {
                        if (st.staticArenaDeltaVertices.empty() && spanSt.stagedVertSpans.empty())
                        {
                            st.staticArenaDeltaVertices.swap(slot.staticArenaDeltaVertices);
                            spanSt.stagedVertSpans.swap(slot.staticArenaStagedVertSpans);
                            spanSt.generation = slot.staticArenaGeneration;
                        }
                        else if (spanSt.generation == slot.staticArenaGeneration)
                        {
                            const U32 restoredCount = static_cast<U32>(slot.staticArenaDeltaVertices.size());
                            st.staticArenaDeltaVertices.insert(
                                st.staticArenaDeltaVertices.begin(),
                                slot.staticArenaDeltaVertices.begin(),
                                slot.staticArenaDeltaVertices.end());
                            for (auto& sp : spanSt.stagedVertSpans)
                            {
                                sp.srcDeltaOffset += restoredCount;
                            }
                            if (!slot.staticArenaStagedVertSpans.empty())
                            {
                                spanSt.stagedVertSpans.insert(
                                    spanSt.stagedVertSpans.begin(),
                                    slot.staticArenaStagedVertSpans.begin(),
                                    slot.staticArenaStagedVertSpans.end());
                            }
                        }
                    }
                    if (idxOk && !slot.staticArenaDeltaIndices.empty())
                    {
                        if (st.staticArenaDeltaIndices.empty() && spanSt.stagedIdxSpans.empty())
                        {
                            st.staticArenaDeltaIndices.swap(slot.staticArenaDeltaIndices);
                            spanSt.stagedIdxSpans.swap(slot.staticArenaStagedIdxSpans);
                            spanSt.generation = slot.staticArenaGeneration;
                        }
                        else if (spanSt.generation == slot.staticArenaGeneration)
                        {
                            const U32 restoredCount = static_cast<U32>(slot.staticArenaDeltaIndices.size());
                            st.staticArenaDeltaIndices.insert(
                                st.staticArenaDeltaIndices.begin(),
                                slot.staticArenaDeltaIndices.begin(),
                                slot.staticArenaDeltaIndices.end());
                            for (auto& sp : spanSt.stagedIdxSpans)
                            {
                                sp.srcDeltaOffset += restoredCount;
                            }
                            if (!slot.staticArenaStagedIdxSpans.empty())
                            {
                                spanSt.stagedIdxSpans.insert(
                                    spanSt.stagedIdxSpans.begin(),
                                    slot.staticArenaStagedIdxSpans.begin(),
                                    slot.staticArenaStagedIdxSpans.end());
                            }
                        }
                    }
                    if (slot.staticArenaForceShrinkOrReset)
                    {
                        st.staticArenaForceShrinkOrReset = true;
                    }
                }
            }
            catch (...)
            {
            }
            slot.staticArenaDeltaVertices.clear();
            slot.staticArenaDeltaIndices.clear();
            slot.staticArenaStagedVertSpans.clear();
            slot.staticArenaStagedIdxSpans.clear();
            slot.staticArenaForceShrinkOrReset = false;
        }

        const bool hasRiggedDeltas =
            !slot.riggedDeltaBindVerts.empty() ||
            !slot.riggedDeltaRiggedIndices.empty() ||
            !slot.riggedBindVertSpans.empty() ||
            !slot.riggedIdxSpans.empty();
        if (hasRiggedDeltas)
        {
            try
            {
                auto& ng = nextGenState();
                std::lock_guard<std::mutex> pktLock(ng.packetMutex);
                if (ng.stagedRiggedGen == slot.stagedRiggedGen)
                {
                    const bool vertOk = spansFitDeltaAndTotal(
                        slot.riggedBindVertSpans,
                        slot.riggedDeltaBindVerts.size(),
                        slot.stagedTotalBindVerts);
                    const bool idxOk = spansFitDeltaAndTotal(
                        slot.riggedIdxSpans,
                        slot.riggedDeltaRiggedIndices.size(),
                        slot.stagedTotalRiggedIndices);
                    if (vertOk && idxOk)
                    {
                        if (ng.stagedDeltaBindVerts.empty() && ng.stagedDeltaRiggedIndices.empty() &&
                            ng.stagedBindVertSpans.empty() && ng.stagedRiggedIdxSpans.empty())
                        {
                            ng.stagedDeltaBindVerts.swap(slot.riggedDeltaBindVerts);
                            ng.stagedDeltaRiggedIndices.swap(slot.riggedDeltaRiggedIndices);
                            ng.stagedBindVertSpans.swap(slot.riggedBindVertSpans);
                            ng.stagedRiggedIdxSpans.swap(slot.riggedIdxSpans);
                        }
                        else
                        {
                            if (!slot.riggedDeltaBindVerts.empty())
                            {
                                const U32 restoredVerts = static_cast<U32>(slot.riggedDeltaBindVerts.size());
                                ng.stagedDeltaBindVerts.insert(
                                    ng.stagedDeltaBindVerts.begin(),
                                    slot.riggedDeltaBindVerts.begin(),
                                    slot.riggedDeltaBindVerts.end());
                                ng.stagedLastBatchVertBase += restoredVerts;
                                for (auto& sp : ng.stagedBindVertSpans)
                                {
                                    sp.srcDeltaOffset += restoredVerts;
                                }
                            }
                            if (!slot.riggedBindVertSpans.empty())
                            {
                                ng.stagedBindVertSpans.insert(
                                    ng.stagedBindVertSpans.begin(),
                                    slot.riggedBindVertSpans.begin(),
                                    slot.riggedBindVertSpans.end());
                            }
                            if (!slot.riggedDeltaRiggedIndices.empty())
                            {
                                const U32 restoredIdx = static_cast<U32>(slot.riggedDeltaRiggedIndices.size());
                                ng.stagedDeltaRiggedIndices.insert(
                                    ng.stagedDeltaRiggedIndices.begin(),
                                    slot.riggedDeltaRiggedIndices.begin(),
                                    slot.riggedDeltaRiggedIndices.end());
                                ng.stagedLastBatchIdxBase += restoredIdx;
                                for (auto& sp : ng.stagedRiggedIdxSpans)
                                {
                                    sp.srcDeltaOffset += restoredIdx;
                                }
                            }
                            if (!slot.riggedIdxSpans.empty())
                            {
                                ng.stagedRiggedIdxSpans.insert(
                                    ng.stagedRiggedIdxSpans.begin(),
                                    slot.riggedIdxSpans.begin(),
                                    slot.riggedIdxSpans.end());
                            }
                        }
                    }
                }
            }
            catch (...)
            {
            }
            slot.riggedDeltaBindVerts.clear();
            slot.riggedDeltaRiggedIndices.clear();
            slot.riggedBindVertSpans.clear();
            slot.riggedIdxSpans.clear();
        }
    }

    bool executePacketWithThreadLocalGuard(FiredodoRenderFramePacket& pkt) noexcept
    {
        ScopedActiveRenderPacketGuard guard(&pkt);
        auto fn = reinterpret_cast<bool (*)(FiredodoRenderFramePacket&) noexcept>(
            static_cast<std::uintptr_t>(pkt.userTag));
        const bool ok = fn ? fn(pkt) : false;
        if (pkt.opaqueCutoverPayload != nullptr)
        {
            auto* slot = static_cast<firedodo_d3d12_cutover::CutoverScenePacketSlot*>(
                pkt.opaqueCutoverPayload);
            if (!ok ||
                !slot->staticArenaDeltaVertices.empty() ||
                !slot->staticArenaDeltaIndices.empty() ||
                !slot->riggedDeltaBindVerts.empty() ||
                !slot->riggedDeltaRiggedIndices.empty())
            {
                restoreUnconsumedCutoverSlotDeltas(*slot);
            }
            slot->active = false;
        }
        return ok;
    }

    void sealMainThreadSceneAndUiIntoPacket(
        firedodo_d3d12_cutover::FiredodoD3D12NativeCutoverState& st,
        FiredodoRenderFramePacket& pkt) noexcept
    {
        using namespace firedodo_d3d12_cutover;
        CutoverScenePacketSlot& slot = cutoverScenePacketSlots()[pkt.slotIndex & 1u];
        {
            std::lock_guard<std::mutex> stLock(st.mutex);
            updateMainThreadPickStateFromCutoverLocked(st);

            slot.sceneVertices.swap(st.sceneVertices);
            slot.sceneIndices.swap(st.sceneIndices);
            if (pkt.camera.headlessClient)
            {
                slot.sceneDraws = st.sceneDraws;
                slot.drawPersistentMeta = firedodo_d3d12_gpu_scene::mainThreadStagedDrawPersistentMeta();
            }
            else
            {
                slot.sceneDraws.swap(st.sceneDraws);
                slot.drawPersistentMeta.clear();
                slot.drawPersistentMeta.swap(firedodo_d3d12_gpu_scene::mainThreadStagedDrawPersistentMeta());
            }
            slot.volumeLodFactor = firedodo_d3d12_gpu_scene::mainThreadStagedVolumeLodFactor();
            slot.pickableObjects.swap(st.pickableObjects);
            slot.sceneTextureKeyPacket = st.sceneTextureKeyPacket;
            slot.scenePbrRoleUvPairs.swap(st.scenePbrRoleUvPairs);

            slot.impostorBakeVertices.swap(st.impostorBakeVertices);
            slot.impostorBakeIndices.swap(st.impostorBakeIndices);
            slot.impostorBakeDraws.swap(st.impostorBakeDraws);
            slot.impostorBakeJobs.swap(st.impostorBakeJobs);
            slot.impostorBillboards.swap(st.impostorBillboards);
            slot.proxyMaterialDraws.swap(st.proxyMaterialDraws);
            slot.proxyMaterialDrawsAnyTexMatrix = st.proxyMaterialDrawsAnyTexMatrix;
            st.proxyMaterialDrawsAnyTexMatrix = false;
            firedodo_d3d12_scene::sealAvatarRepresentationFrame(pkt.slotIndex & 1u);

            slot.waterExclusionVertices.swap(st.waterExclusionVertices);
            slot.waterExclusionIndices.swap(st.waterExclusionIndices);
            slot.waterExclusionDraws.swap(st.waterExclusionDraws);

            slot.selectionOutlineVertices.swap(st.selectionOutlineVertices);
            slot.selectionFaceOverlay = st.selectionFaceOverlay;
            slot.selectionOutlines.swap(st.selectionOutlines);
            slot.selectionOutlineMeshVertices.swap(st.selectionOutlineMeshVertices);
            slot.selectionOutlineMeshIndices.swap(st.selectionOutlineMeshIndices);
            slot.selectionOutlineHudVertices.swap(st.selectionOutlineHudVertices);
            slot.selectionOutlineSourceTriangles = st.selectionOutlineSourceTriangles;
            slot.selectionMoveHandleTriangles = st.selectionMoveHandleTriangles;
            slot.selectionRotateHandleTriangles = st.selectionRotateHandleTriangles;
            slot.selectionScaleHandleTriangles = st.selectionScaleHandleTriangles;

            slot.punctualLights.swap(st.punctualLights);
            slot.punctualLightSlotChangedMask = st.punctualLightSlotChangedMask;
            slot.terrainRegions.swap(st.terrainRegions);
            slot.regionWaterEntries.swap(st.regionWaterEntries);
            slot.projectorShadowCount = st.projectorShadowCount;
            slot.projectorShadowSphereCamRel = st.projectorShadowSphereCamRel;
            slot.projectorShadowViewProj = st.projectorShadowViewProj;

            slot.viewMatrix = st.viewMatrix;
            slot.projMatrix = st.projMatrix;
            slot.viewProjMatrix = st.viewProjMatrix;
            slot.invViewProjMatrix = st.invViewProjMatrix;
            slot.jitterPixels = st.jitterPixels;
            slot.cameraOrigin = st.cameraOrigin;
            slot.sunDirection = st.sunDirection;

            slot.eepSkyParams = st.eepSkyParams;
            slot.eepSkyParamsReady = st.eepSkyParamsReady;
            slot.eepSunColorAndIntensity = st.eepSunColorAndIntensity;
            slot.eepAmbientColorAndProbeAmb = st.eepAmbientColorAndProbeAmb;
            slot.eepSkyZenithAndMoon = st.eepSkyZenithAndMoon;
            slot.eepSkyHorizonAndHaze = st.eepSkyHorizonAndHaze;
            slot.eepCloudColorAndDensity = st.eepCloudColorAndDensity;
            slot.eepWaterFogColorAndDensity = st.eepWaterFogColorAndDensity;

            slot.pbrSkyLighting = st.pbrSkyLighting;
            slot.pbrSkyLightingFrame = st.pbrSkyLightingFrame;
            slot.pbrSkyLightingReady = st.pbrSkyLightingReady;
            slot.weatherDaylight = st.weatherDaylight;
            slot.waterHeight = st.waterHeight;
            slot.seaSurface = st.seaSurface;
            slot.cameraInsideWaterExclusion = st.cameraInsideWaterExclusion;
            slot.planarMirrorActive = st.planarMirrorActive;
            slot.planarMirrorViewProj = st.planarMirrorViewProj;
            slot.planarMirrorPlaneWorld = st.planarMirrorPlaneWorld;
            slot.planarMirrorIntensity = st.planarMirrorIntensity;
            slot.csmViewProj = st.csmViewProj;
            slot.csmSplits = st.csmSplits;
            slot.cloudNoiseTexSlot = st.cloudNoiseTexSlot;
            slot.sunTexSlot = st.sunTexSlot;
            slot.moonTexSlot = st.moonTexSlot;
            slot.cloudScrollXY = st.cloudScrollXY;
            slot.cloudScaleCoverageDensity = st.cloudScaleCoverageDensity;
            slot.cloudColorRGB = st.cloudColorRGB;
            slot.moonDirection = st.moonDirection;
            slot.moonPhaseAndBrightness = st.moonPhaseAndBrightness;
            slot.starBrightnessAndTime = st.starBrightnessAndTime;
            slot.sunBillboardUpAndScale = st.sunBillboardUpAndScale;
            slot.moonBillboardUpAndScale = st.moonBillboardUpAndScale;
            slot.timeSeconds = st.timeSeconds;
            slot.frameIndex = st.frameIndex;
            slot.localProbeCount = st.localProbeCount;
            slot.localProbePosAndRadius = st.localProbePosAndRadius;
            slot.localProbeExtentsAndAmbiance = st.localProbeExtentsAndAmbiance;
            slot.localProbeKeys = st.localProbeKeys;
            slot.localProbeInvQuat = st.localProbeInvQuat;
            slot.localProbeSceneRegion = st.localProbeSceneRegion;
            slot.gtaoEnabled = st.gtaoEnabled;
            slot.ssaoFactor = st.ssaoFactor;
            slot.ssaoEffect = st.ssaoEffect;
            slot.gtaoRadiusMeters = st.gtaoRadiusMeters;
            slot.ssaoMaxScale = st.ssaoMaxScale;
            slot.viewportWidth = st.viewportWidth;
            slot.viewportHeight = st.viewportHeight;
            slot.displayAndExposurePolicy = st.displayAndExposurePolicy;
            slot.displayAndExposurePolicyReady = st.displayAndExposurePolicyReady;
            slot.noPost = st.noPost;
            slot.bloomEnabled = st.bloomEnabled;
            slot.bloomIntensity = st.bloomIntensity;
            slot.bloomThreshold = st.bloomThreshold;
            slot.bloomKnee = st.bloomKnee;
            slot.bloomIterations = st.bloomIterations;
            slot.dofEnabled = st.dofEnabled;
            slot.dofFocusDistance = st.dofFocusDistance;
            slot.dofFNumber = st.dofFNumber;
            slot.dofFocalLengthMm = st.dofFocalLengthMm;
            slot.dofMaxCoCPixels = st.dofMaxCoCPixels;
            slot.dofFovRadians = st.dofFovRadians;
            slot.fsaaMode = st.fsaaMode;
            slot.debugAlphaActive = st.debugAlphaActive;

            slot.staticArenaDeltaVertices.clear();
            slot.staticArenaDeltaVertices.swap(st.staticArenaDeltaVertices);
            slot.staticArenaDeltaIndices.clear();
            slot.staticArenaDeltaIndices.swap(st.staticArenaDeltaIndices);
            {
                auto& spanSt = staticArenaCopySpanState();
                slot.staticArenaStagedVertSpans.clear();
                slot.staticArenaStagedVertSpans.swap(spanSt.stagedVertSpans);
                slot.staticArenaStagedIdxSpans.clear();
                slot.staticArenaStagedIdxSpans.swap(spanSt.stagedIdxSpans);
                slot.staticArenaStagedSpanGeneration = spanSt.generation;
            }
            slot.staticArenaGeneration = st.staticArenaGeneration;
            slot.staticArenaTotalVerts = st.staticArenaTotalVerts;
            slot.staticArenaTotalIndices = st.staticArenaTotalIndices;
            slot.staticArenaForceShrinkOrReset = st.staticArenaForceShrinkOrReset;
            st.staticArenaForceShrinkOrReset = false;

            FiredodoD3D12UiBatchRecorder::instance().snapshotInto(slot.uiBatches, slot.uiVertices);
            slot.uiOrthoMatrix = FiredodoD3D12UiBatchRecorder::instance().orthoMatrix();
            slot.active = true;
        }
        {
            auto& ng = nextGenState();
            std::lock_guard<std::mutex> pktLock(ng.packetMutex);
            slot.hasSkinPacket = ng.hasPublishedSkinPacket;
            slot.skinJobs = ng.stagedSkinJobs;
            slot.currBonePaletteFloat4 = ng.stagedCurrBonePaletteFloat4;
            slot.prevBonePaletteFloat4 = ng.stagedPrevBonePaletteFloat4;
            slot.prevDrawWorldMatrices16f = ng.stagedPrevDrawWorldMatrices16f;
            slot.stagedSkinPacketSerial = ng.stagedSkinPacketSerial;
            slot.stagedPrevDrawWorldMatrixCount = ng.stagedPrevDrawWorldMatrixCount;
            slot.stagedRiggedGen = ng.stagedRiggedGen;
            slot.stagedTotalBindVerts = ng.stagedTotalBindVerts;
            slot.stagedTotalRiggedIndices = ng.stagedTotalRiggedIndices;
            slot.stagedTotalSkinnedOutputVerts = ng.stagedTotalSkinnedOutputVerts;
            slot.riggedDeltaBindVerts.clear();
            slot.riggedDeltaBindVerts.swap(ng.stagedDeltaBindVerts);
            slot.riggedDeltaRiggedIndices.clear();
            slot.riggedDeltaRiggedIndices.swap(ng.stagedDeltaRiggedIndices);
            slot.riggedBindVertSpans.clear();
            slot.riggedBindVertSpans.swap(ng.stagedBindVertSpans);
            slot.riggedIdxSpans.clear();
            slot.riggedIdxSpans.swap(ng.stagedRiggedIdxSpans);
            ng.stagedLastBatchVertBase = 0u;
            ng.stagedLastBatchIdxBase = 0u;
            ng.stagedBatchHasDataForTrailingSpans = false;
            ng.stagedPendingSpansForNextPacket = false;
        }
        pkt.opaqueCutoverPayload = &slot;
        pkt.scene.vertexCount = slot.sceneVertices.size();
        pkt.scene.indexCount = slot.sceneIndices.size();
        pkt.scene.drawCount = slot.sceneDraws.size();
        pkt.scene.skinCount = slot.skinJobs.size();

        (void)sealUiEngineFrameToSlotMainThread(&st, pkt);
    }
} // namespace

bool firedodoIsRenderThreadEnabled() noexcept
{
    bool explicitEnv = false;
    const bool envVal = readEnvBoolFlag(
        "FIREDODO_D3D12_RENDER_THREAD",
        true,
        &explicitEnv);
    if (explicitEnv)
    {
        return envVal;
    }
    return !gSavedSettings.controlExists("RenderD3D12RenderThread") ||
           static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12RenderThread"));
}

void firedodoFlushRenderThread() noexcept
{
    directNativeRenderThread().flush();
}

bool firedodoRenderPacketsAreDrained() noexcept
{
    const auto& thread = directNativeRenderThread();
    return thread.completedCount() == thread.submittedCount();
}

void firedodoShutdownRenderThread() noexcept
{
    directNativeRenderThread().shutdown();
}

FiredodoRenderSettingsSnapshot firedodoCaptureRenderSettingsSnapshotMainThread() noexcept
{
    return captureRenderSettingsSnapshotMainThreadImpl();
}

bool firedodoDispatchRenderFrameViaRenderThread(
    const FiredodoRenderSettingsSnapshot& settings,
    const FiredodoCameraAndWindowSnapshot& cameraWin,
    void* bridgeContext,
    bool (*executeFn)(FiredodoRenderFramePacket&) noexcept) noexcept
{
    if (executeFn == nullptr)
    {
        return false;
    }
    auto& st = firedodo_d3d12_cutover::nativeCutoverState();
    auto& rt = directNativeRenderThread();
    if (!firedodoIsRenderThreadEnabled() || rt.isOnRenderThread())
    {
        if (!rt.isOnRenderThread())
        {
            rt.flush();
            {
                std::lock_guard<std::mutex> stLock(st.mutex);
                firedodo_d3d12_cutover::updateMainThreadPickStateFromCutoverLocked(st);
            }
        }
        FiredodoRenderFramePacket syncPkt{};
        syncPkt.settings = settings;
        syncPkt.camera = cameraWin;
        syncPkt.bridgeContext = bridgeContext;
        syncPkt.opaqueCutoverPayload = nullptr;
        syncPkt.userTag = reinterpret_cast<std::uintptr_t>(executeFn);
        syncPkt.synchronousWait = true;
        syncPkt.maintSweepRanOnMainThread = false;
        syncPkt.valid = true;
        return executePacketWithThreadLocalGuard(syncPkt);
    }

    static std::once_flag sExecutorInitOnce;
    std::call_once(sExecutorInitOnce, [&rt]() {
        rt.setExecutor([](FiredodoRenderFramePacket& pkt) -> bool {
            return executePacketWithThreadLocalGuard(pkt);
        });
    });
    if (!rt.ensureStarted())
    {
        return false;
    }
    using Clock = std::chrono::steady_clock;
    const auto waitStart = Clock::now();
    FiredodoRenderFramePacket* const pkt = rt.acquireWriteSlot();
    const auto slotReady = Clock::now();
    if (pkt == nullptr)
    {
        return false;
    }
    pkt->settings = settings;
    pkt->camera = cameraWin;
    pkt->bridgeContext = bridgeContext;
    pkt->userTag = reinterpret_cast<std::uintptr_t>(executeFn);
    pkt->synchronousWait = cameraWin.headlessClient;
    sealMainThreadSceneAndUiIntoPacket(st, *pkt);
    const auto sealed = Clock::now();
    const double uiMaintMs = pkt->mainMaintScanMs;
    const std::uint64_t submittedId = rt.submitWriteSlot(pkt);
    if (submittedId == 0u)
    {
        return false;
    }
    const auto submitted = Clock::now();
    static thread_local Clock::time_point nextReport{};
    if (cameraWin.worldStarted && submitted - waitStart >= std::chrono::milliseconds(50) && submitted >= nextReport)
    {
        nextReport = submitted + std::chrono::seconds(2);
        using Ms = std::chrono::duration<double, std::milli>;
        LL_WARNS("Firedodo") << "[D3D12PresentDispatchSlow] frame=" << cameraWin.viewerFrame
            << " packet=" << submittedId << " queueWaitMs=" << Ms(slotReady - waitStart).count()
            << " sealMs=" << Ms(sealed - slotReady).count() << " uiMaintWithinSealMs=" << uiMaintMs
            << " submitMs=" << Ms(submitted - sealed).count()
            << " synchronous=" << cameraWin.headlessClient << LL_ENDL;
    }
    return cameraWin.headlessClient ? pkt->executionSucceeded : true;
}

bool firedodoBindDirectNativeD3D12Context(
    void* d3d12Device,
    void* d3d12Queue,
    U32 swapChainFormat) noexcept
{
    firedodoFlushRenderThread();
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(renderFrameMutex());
    ID3D12Device* dev = reinterpret_cast<ID3D12Device*>(d3d12Device);
    ID3D12CommandQueue* q = reinterpret_cast<ID3D12CommandQueue*>(d3d12Queue);
    const bool deviceOrQueueChanged = (st.directPresentDevice != dev || st.directPresentQueue != q);
    const bool formatChangedOnly =
        !deviceOrQueueChanged &&
        swapChainFormat != 0u &&
        st.directPresentTargetFormat != 0u &&
        st.directPresentTargetFormat != swapChainFormat;
    if (deviceOrQueueChanged)
    {
        if (!releaseDirectNativePresentTargetLocked(st)) return false;
    }
    else if (formatChangedOnly)
    {
        // Wildfire R159d: Switching swapchain format (SDR R8G8B8A8 <-> HDR10 R10G10B10A2) on the
        // same ID3D12Device/Queue must NOT nuke UI font glyph atlases, world textures, static/rigged
        // arenas, or DXR BLAS caches. Drain the queue and drop only the swapchain-format output
        // targets so DirectNativePresentRecorder::record() cleanly rebuilds display RTs next frame.
        if (!drainDirectNativeQueueLocked(st, "swap-format-change", true)) return false;
        nativeWorldPostEngine().invalidateSceneSrvs();
        if (st.directPresentTargetD3D12)
        {
            st.directPresentTargetD3D12->Release();
            st.directPresentTargetD3D12 = nullptr;
        }
        if (st.directPresentCompositeD3D12)
        {
            st.directPresentCompositeD3D12->Release();
            st.directPresentCompositeD3D12 = nullptr;
        }
    }
    {
        WorldTexRegistryLockGuard regLock(st);
        st.directPresentDevice = dev;
        st.directPresentQueue = q;
    }
    sHasLiveDirectPresentDevice.store(dev != nullptr, std::memory_order_release);
    {
        std::lock_guard<std::mutex> extLock(sExternalDeferredReleaseMutex);
        sNativeDeviceLiveForDeferredRelease.store(dev != nullptr, std::memory_order_release);
    }
    if (swapChainFormat != 0u)
    {
        st.directPresentTargetFormat = swapChainFormat;
    }
    if (dev != nullptr)
    {
        {
            std::lock_guard<std::mutex> qlock(firedodo_d3d12_cutover::sAsyncTexEncodeMutex);
            firedodo_d3d12_cutover::sAsyncTexEncodeStop = false;
        }
        if (tActiveRenderFramePacket == nullptr)
        {
            LLVertexBuffer::setLazyGLBufferMode(true);
            if (!gSavedSettings.controlExists("RenderDynamicExposureEnabled"))
            {
                gSavedSettings.declareBOOL(
                    "RenderDynamicExposureEnabled",
                    true,
                    "Enable dynamic HDR exposure adaptation",
                    LLControlVariable::PERSIST_NONDFT);
            }
        }
    }
    return true;
}

void firedodoBindDirectNativeD3D12UiOverlay(
    void* uiOverlayResourceD3D12,
    bool worldStarted) noexcept
{
    (void)uiOverlayResourceD3D12;
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(renderFrameMutex());
    {
        WorldTexRegistryLockGuard regLock(st);
        st.directPresentWorldStarted = worldStarted;
    }
    if (!worldStarted)
    {
        clearNativeCpuPeakWindowLocked();
        auto& ng = nextGenState();
        ng.renderedWorldTargetsValid = false;
        ng.rrGuideFrameSerial = 0u;
        ng.hasPrevCameraHistory = false;
        {
            std::lock_guard<std::mutex> stLock(st.mutex);
            st.selectionOutlineVertices.clear();
            st.selectionOutlineSourceTriangles = 0u;
            st.selectionFaceOverlay = {};
            st.selectionMoveHandleTriangles = 0u;
            st.selectionRotateHandleTriangles = 0u;
            st.selectionScaleHandleTriangles = 0u;
        }
    }
}

bool firedodoPrepareDirectNativeD3D12SwapChainRecreate() noexcept
{
    firedodoFlushRenderThread();
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(renderFrameMutex());
    if (!st.directPresentDevice || !st.directPresentQueue)
    {
        return true;
    }
    if (!drainDirectNativeQueueLocked(st, "swapchain-recreate", true))
    {
        return false;
    }
    if (sDirectNativeCmdListOpen && st.directPresentCmdList)
    {
        (void)st.directPresentCmdList->Close();
        sDirectNativeCmdListOpen = false;
    }
    // Reset direct/worker command allocators so any internal D3D12 runtime COM references
    // to the old swapchain backbuffers are released before IDXGISwapChain::Release(),
    // while keeping ALL UI font/texture caches, world textures, arenas, PSOs, and DXR caches intact.
    for (U32 i = 0u; i < 3u; ++i)
    {
        st.directPresentSlotFenceValues[i] = 0u;
        if (st.directPresentCmdAlloc[i])
        {
            (void)st.directPresentCmdAlloc[i]->Reset();
        }
        for (U32 wk = 0u; wk < FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists; ++wk)
        {
            if (st.directPresentWorkerCmdAlloc[i][wk])
            {
                (void)st.directPresentWorkerCmdAlloc[i][wk]->Reset();
            }
        }
    }
    return true;
}

bool firedodoReleaseDirectNativeD3D12PresentResources() noexcept
{
    firedodoFlushRenderThread();
    sHasLiveDirectPresentDevice.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> extLock(sExternalDeferredReleaseMutex);
        sNativeDeviceLiveForDeferredRelease.store(false, std::memory_order_release);
    }
    firedodo_d3d12_cutover::stopAndJoinLoginWarmupWorker();
    firedodo_d3d12_cutover::stopAsyncWorldTexEncoders();
    firedodo_d3d12_cutover::FiredodoD3D12DiskBcnCache::instance().shutdown();
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(renderFrameMutex());
    if (!releaseDirectNativePresentTargetLocked(st))
    {
        firedodo_d3d12_cutover::firedodoShutdownDriverPsoLibrary();
        return false;
    }
    {
        WorldTexRegistryLockGuard regLock(st);
        firedodo_d3d12_caps::resetCachedD3D12Caps(st.directPresentDevice);
        st.directPresentDevice = nullptr;
        st.directPresentQueue = nullptr;
    }
    st.directPresentTargetFormat = 0u;
    firedodo_d3d12_cutover::clearWorldTexStagedMirrorAndPendingQueue();
    sActiveWorldRenderWidth.store(0u, std::memory_order_relaxed);
    sActiveWorldRenderHeight.store(0u, std::memory_order_relaxed);
    sActiveOutputWidth.store(0u, std::memory_order_relaxed);
    sActiveOutputHeight.store(0u, std::memory_order_relaxed);
    sLastFrameDlssEvaluated.store(false, std::memory_order_relaxed);
    sLastFrameDirectSwapChainComposite.store(false, std::memory_order_relaxed);
    clearNativeD3D12UiEngineCpuMaps();
    return true;
}

// The picture in its place on the card stays in view until the next one is offered, which is taken even if it is no larger.
static void takeAnyWorldTextureNext(U64 textureKey, bool forLegacyEmissive) noexcept
{
    auto& st = nativeCutoverState();
    {
        WorldTexRegistryLockGuard regLock(st);
        if (forLegacyEmissive) requireWorldBc5TrialColorLocked(st, textureKey);
        U32 slot = kDirectNativeWorldTexSlotCount;
        const auto entry = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(textureKey));
        if (entry != st.directPresentWorldTexKeyToSlotIdx.end() &&
            entry->second < kDirectNativeWorldTexSlotCount &&
            st.directPresentWorldTexKey[entry->second] == textureKey)
        {
            slot = entry->second;
            clearWorldTexSlotDirtyLocked(st, slot);
            std::vector<std::uint8_t>().swap(st.directPresentWorldTexCpuStaging[slot]);
            st.directPresentWorldTexSrcExtent[slot] = 0u;
            st.directPresentWorldTexSrcExtentAtomic[slot].store(0u, std::memory_order_release);
        }
        // What was encoded before this is not taken.
        bumpWorldTexSlotGenerationLocked(st, slot, textureKey);
    }
    firedodo_d3d12_cutover::eraseWorldTexStagedMirrorKey(textureKey);
}

void firedodoFetchWorldTextureAnew(U64 textureKey) noexcept
{
    if (textureKey) takeAnyWorldTextureNext(textureKey, false);
}

bool firedodoRequireLegacyEmissiveDiffuseRgb(U64 textureKey) noexcept
{
    if (!textureKey) return false;
    try
    {
        std::lock_guard<std::mutex> lock(sWorldTexRolesMutex);
        if (!sWorldTexLegacyEmissiveDiffuseKeys.insert(textureKey).second) return false;
    }
    catch (...)
    {
        return false;
    }

    takeAnyWorldTextureNext(textureKey, true);
    return true;
}

bool firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(
    const U8 assetUuidBytes[16],
    U64 textureKey,
    LLViewerFetchedTexture* ownerTex,
    S32 requestedGoalDim,
    bool wantBc5Normal,
    bool* outEnqueuedNewRead)
{
    if (outEnqueuedNewRead) *outEnqueuedNewRead = false;
    if (worldTexRequiresLegacyEmissiveRgb(textureKey)) return false;
    return firedodo_d3d12_cutover::FiredodoD3D12DiskBcnCache::instance().requestWarmLoad(
        assetUuidBytes, textureKey, ownerTex, requestedGoalDim, wantBc5Normal, outEnqueuedNewRead);
}

bool firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(
    const U8 assetUuidBytes[16],
    U64 textureKey,
    LLViewerFetchedTexture* ownerTex,
    S32 requestedGoalDim,
    bool wantBc5Normal)
{
    return firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(
        assetUuidBytes, textureKey, ownerTex, requestedGoalDim, wantBc5Normal, nullptr);
}

U32 firedodoGetD3D12WorldTexPressureMaxDim() noexcept
{
    return firedodo_d3d12_cutover::sWorldTexPressureMaxDimAtomic.load(std::memory_order_relaxed);
}

// Never waits for the list of files, for those whose turn to ask for one has not come. True as well when nobody knows.
bool firedodoMayHaveD3D12WorldBcnDiskCacheFile(
    const U8 assetUuidBytes[16],
    U64 textureKey,
    bool wantBc5Normal) noexcept
{
    return !worldTexRequiresLegacyEmissiveRgb(textureKey) &&
        !firedodo_d3d12_cutover::FiredodoD3D12DiskBcnCache::instance().knownToBeMissing(
            assetUuidBytes, textureKey, wantBc5Normal);
}

bool firedodoShouldHoldD3D12WorldBcnCacheFetch(
    U64 textureKey,
    S32 desiredDiscard,
    S32 fullWidth,
    S32 fullHeight)
{
    if (worldTexRequiresLegacyEmissiveRgb(textureKey)) return false;
    return firedodo_d3d12_cutover::FiredodoD3D12DiskBcnCache::instance().shouldHoldFetch(
        textureKey, desiredDiscard, fullWidth, fullHeight);
}

bool firedodoGetNativeD3D12ActiveRenderSize(
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight,
    std::uint32_t* outOutputWidth,
    std::uint32_t* outOutputHeight) noexcept
{
    const std::uint32_t rw = sActiveWorldRenderWidth.load(std::memory_order_acquire);
    const std::uint32_t rh = sActiveWorldRenderHeight.load(std::memory_order_acquire);
    const std::uint32_t ow = sActiveOutputWidth.load(std::memory_order_acquire);
    const std::uint32_t oh = sActiveOutputHeight.load(std::memory_order_acquire);
    if (outRenderWidth) *outRenderWidth = rw;
    if (outRenderHeight) *outRenderHeight = rh;
    if (outOutputWidth) *outOutputWidth = ow;
    if (outOutputHeight) *outOutputHeight = oh;
    return rw > 0u && rh > 0u && ow > 0u && oh > 0u;
}

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight,
    std::uint8_t* outComponents,
    bool* outIsAlphaMask) noexcept
{
    if (outFullWidth) *outFullWidth = 0u;
    if (outFullHeight) *outFullHeight = 0u;
    if (outLoadedWidth) *outLoadedWidth = 0u;
    if (outLoadedHeight) *outLoadedHeight = 0u;
    if (outComponents) *outComponents = 0u;
    if (outIsAlphaMask) *outIsAlphaMask = false;
    return firedodo_d3d12_cutover::queryDiskBcnWarmCommitInfoWithResidencyInternal(
        assetUuid,
        static_cast<U64>(textureKey),
        outFullWidth,
        outFullHeight,
        outLoadedWidth,
        outLoadedHeight,
        outComponents,
        outIsAlphaMask);
}

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight,
    std::uint8_t* outComponents) noexcept
{
    return firedodoQueryD3D12DiskBcnWarmCommitInfo(
        assetUuid,
        textureKey,
        outFullWidth,
        outFullHeight,
        outLoadedWidth,
        outLoadedHeight,
        outComponents,
        nullptr);
}

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight) noexcept
{
    return firedodoQueryD3D12DiskBcnWarmCommitInfo(
        assetUuid,
        textureKey,
        outFullWidth,
        outFullHeight,
        outLoadedWidth,
        outLoadedHeight,
        nullptr);
}

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight) noexcept
{
    return firedodoQueryD3D12DiskBcnWarmCommitInfo(
        assetUuid,
        0u,
        outFullWidth,
        outFullHeight,
        outLoadedWidth,
        outLoadedHeight);
}

std::uint64_t firedodoExchangeNativeWorldTextureBudgetCapForTest(std::uint64_t bytes) noexcept
{
    return firedodo_d3d12_cutover::exchangeWorldTextureBudgetCapForTest(bytes);
}

std::uint64_t firedodoComputeD3D12WorldTexBudgetForDiagnostics(
    std::uint64_t dxgiBudgetBytes,
    std::uint64_t dxgiUsageBytes,
    std::uint64_t worldResidentBytes,
    std::uint64_t worldBackedDxgiBytes) noexcept
{
    return firedodo_d3d12_cutover::directNativeWorldTexBudgetBytes(
        dxgiBudgetBytes,
        dxgiUsageBytes,
        worldResidentBytes,
        worldBackedDxgiBytes,
        /*ignoreRamPressureForDiag=*/true);
}

void firedodoQueryD3D12WorldTexSlabBudgetDiagnostics(
    std::uint64_t* outCommittedSlabHeapBytes,
    std::uint64_t* outPlacedAllocatedBytes,
    std::uint64_t* outWorldBackedDxgiBytes,
    std::uint32_t* outSlabCount) noexcept
{
    const auto stats = textureSlabAllocator().queryStats();
    if (outCommittedSlabHeapBytes) *outCommittedSlabHeapBytes = stats.totalSlabBytes;
    if (outPlacedAllocatedBytes) *outPlacedAllocatedBytes = stats.usedPlacedBytes;
    if (outWorldBackedDxgiBytes) *outWorldBackedDxgiBytes = stats.worldBackedDxgiBytes;
    if (outSlabCount) *outSlabCount = stats.slabCount;
}

void firedodoTagAsyncWorldTexEncodeAssetMeta(
    U64 textureKey,
    const U8 assetUuidBytes[16],
    U16 fullWidth,
    U16 fullHeight,
    bool isImmutableGridAsset)
{
    firedodo_d3d12_cutover::storeWorldTexAssetMeta(
        textureKey, assetUuidBytes, fullWidth, fullHeight, isImmutableGridAsset);
}

void firedodoPumpDirectNativeD3D12DeferredRetirements() noexcept
{
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(renderFrameMutex());
    if (st.directPresentFence != nullptr)
    {
        const U64 completedFence = st.directPresentFence->GetCompletedValue();
        if (completedFence == UINT64_MAX)
        {
            return;
        }
        retireDirectNativeDeferredResourcesLocked(st, completedFence);
        if (st.directPresentDefaultTexUploadFence != 0u &&
            completedFence >= st.directPresentDefaultTexUploadFence)
        {
            for (auto& up : st.directPresentDefaultTexUpload)
            {
                if (up)
                {
                    up->Release();
                    up = nullptr;
                }
            }
            st.directPresentDefaultTexUploadFence = 0u;
        }
        retireNativeD3D12UiEngineCompletedResources(completedFence);
        if (!sDirectNativeCmdListOpen &&
            !st.directPresentSubmissionUnfenced &&
            completedFence >= st.directPresentFenceValue)
        {
            flushIdleNativeD3D12UiEnginePendingRetires();
            textureSlabAllocator().reapEmptySlabs(1u);
        }
    }
    else if (st.directPresentDevice == nullptr)
    {
        retireNativeD3D12UiEngineCompletedResources(UINT64_MAX);
        flushIdleNativeD3D12UiEnginePendingRetires();
        textureSlabAllocator().reapEmptySlabs(0u);
    }
}

bool firedodoIsNativeD3D12FullCutoverActive() noexcept
{
    if (!LLVertexBuffer::sLazyGLBufferMode)
    {
        LLVertexBuffer::setLazyGLBufferMode(true);
    }
    return true;
}

void firedodoSetSuppressSwapChainPresentForSnapshot(bool suppress) noexcept
{
    sSuppressSwapChainPresentForSnapshot.store(suppress, std::memory_order_release);
}

bool firedodoIsSuppressSwapChainPresentForSnapshot() noexcept
{
    return sSuppressSwapChainPresentForSnapshot.load(std::memory_order_acquire);
}

void firedodoSetSnapshotThumbnailPass(bool thumbnail) noexcept
{
    sSnapshotThumbnailPass.store(thumbnail, std::memory_order_release);
}

bool firedodoIsSnapshotThumbnailPass() noexcept
{
    return sSnapshotThumbnailPass.load(std::memory_order_acquire);
}

ID3D12Resource* firedodoAcquireDirectNativeD3D12PresentTarget(
    U32 width,
    U32 height,
    void* swapChainBackBufferD3D12) noexcept
{
    return firedodoAcquireDirectNativeD3D12PresentTarget(width, height, swapChainBackBufferD3D12, nullptr, nullptr, nullptr);
}

ID3D12Resource* firedodoAcquireDirectNativeD3D12PresentTarget(
    U32 width,
    U32 height,
    void* swapChainBackBufferD3D12,
    U64* outWorldSubmission) noexcept
{
    return firedodoAcquireDirectNativeD3D12PresentTarget(
        width, height, swapChainBackBufferD3D12, outWorldSubmission, nullptr, nullptr);
}

ID3D12Resource* firedodoAcquireDirectNativeD3D12PresentTarget(
    U32 width,
    U32 height,
    void* swapChainBackBufferD3D12,
    U64* outWorldSubmission,
    const FiredodoDxrPrePostDispatch* prePostDxr,
    bool* outPrePostDispatched) noexcept
{
    if (outWorldSubmission) *outWorldSubmission = 0u;
    if (outPrePostDispatched) *outPrePostDispatched = false;
    if (!firedodoIsNativeD3D12FullCutoverActive())
    {
        return nullptr;
    }
    const bool suppressSwapChain = sSuppressSwapChainPresentForSnapshot.load(std::memory_order_acquire);
    if (suppressSwapChain && swapChainBackBufferD3D12 != nullptr)
    {
        nextGenState().wave3cSuppressedSwapChainPresentsTotal.fetch_add(1u, std::memory_order_relaxed);
    }
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(renderFrameMutex());
    const U64 beforeSubmission = st.directPresentFrameSerial;
    if (!ensureAndRenderDirectNativePresentTargetLocked(
            st,
            width,
            height,
            suppressSwapChain ? nullptr : reinterpret_cast<ID3D12Resource*>(swapChainBackBufferD3D12),
            suppressSwapChain,
            prePostDxr,
            outPrePostDispatched))
    {
        return nullptr;
    }
    ID3D12Resource* const presentTarget = st.directPresentCompositeD3D12
        ? st.directPresentCompositeD3D12
        : st.directPresentTargetD3D12;
    if (presentTarget &&
        st.directPresentTargetWidth == width &&
        st.directPresentTargetHeight == height)
    {
        if (outWorldSubmission && swapChainBackBufferD3D12 && !suppressSwapChain && !activeIsSnapshot() && !activeIsCubeSnapshot() &&
            st.directPresentWorldStarted && !activeIsDisconnected() && st.directPresentFrameSerial != beforeSubmission)
        {
            *outWorldSubmission = st.directPresentFrameSerial;
        }
        return presentTarget;
    }
    return nullptr;
}

namespace firedodo_d3d12_cutover
{
    namespace
    {
        std::atomic<U32> sAtomicDirectPresentTargetWidth{0u};
        std::atomic<U32> sAtomicDirectPresentTargetHeight{0u};
    } // namespace

    void firedodoPublishDirectPresentTargetDimsAtomic(U32 width, U32 height) noexcept
    {
        sAtomicDirectPresentTargetWidth.store(width, std::memory_order_release);
        sAtomicDirectPresentTargetHeight.store(height, std::memory_order_release);
    }
} // namespace firedodo_d3d12_cutover

bool firedodoRecordNativeD3D12ShadowPass(
    const float* sunDir3f,
    const float* cameraOrigin3f,
    float nearClip,
    float farClip) noexcept
{
    if (!FiredodoRenderBridge::getInstance().isD3D12SwapChainActive())
    {
        return false;
    }
    FiredodoD3D12ShaderCompiler::instance().warmUpShaderLibraryOnce();
    (void)sunDir3f;
    (void)cameraOrigin3f;
    (void)nearClip;
    (void)farClip;

    auto& st = nativeCutoverState();
    WorldTexRegistryLockGuard regLock(st);
    ++st.shadowPassesRecorded;
    return true;
}

bool firedodoRecordNativeD3D12DeferredLightingAndPostPass(U32 width, U32 height) noexcept
{
    if (!FiredodoRenderBridge::getInstance().isD3D12SwapChainActive())
    {
        return false;
    }
    auto& st = nativeCutoverState();
    // Round 9: Never acquire renderFrameMutex() on the main thread just to update viewport dims;
    // render thread holds renderFrameMutex() across the entire DirectNativePresentRecorder::record()
    // (causing 50-136 ms main-thread stalls under VRAM pressure). st.mutex protects viewportWidth/Height.
    const U32 targetW = firedodo_d3d12_cutover::sAtomicDirectPresentTargetWidth.load(std::memory_order_acquire);
    const U32 targetH = firedodo_d3d12_cutover::sAtomicDirectPresentTargetHeight.load(std::memory_order_acquire);
    WorldTexRegistryLockGuard regLock(st);
    if (width > 0u && height > 0u)
    {
        if (targetW > 0u &&
            width > targetW &&
            width <= targetW + 4u)
        {
            width = targetW;
        }
        if (targetH > 0u &&
            height > targetH &&
            height <= targetH + 4u)
        {
            height = targetH;
        }
        st.viewportWidth = width;
        st.viewportHeight = height;
    }
    else if (st.viewportWidth <= 1u || st.viewportHeight <= 1u)
    {
        st.viewportWidth = (targetW > 0u) ? targetW : 1920u;
        st.viewportHeight = (targetH > 0u) ? targetH : 1080u;
    }
    ++st.deferredLightingPassesRecorded;
    return true;
}

bool firedodoRecordNativeD3D12UiBatch(
    U32 mode,
    U32 count,
    const float* vertices4f,
    const float* texcoords2f,
    const std::uint8_t* colors4u,
    U32 glTexName,
    const float* uiTranslation3f,
    const float* uiScale3f,
    const LLAppliedScissor& scissor,
    bool defaultFramebuffer) noexcept
{
    if (!FiredodoRenderBridge::getInstance().isD3D12SwapChainActive())
    {
        return false;
    }
    // LLRender already baked its UI transform into the queued vertex positions.
    // Current UI state can differ from the state used when those vertices were emitted.
    (void)uiTranslation3f;
    (void)uiScale3f;
    if (scissor.mode == LLAppliedScissor::Mode::Unknown) return false;
    const S32* box = nullptr;
    std::array<U32, 2> sourceExtent{};
    if (scissor.mode == LLAppliedScissor::Mode::Enabled)
    {
        if (!defaultFramebuffer || !gViewerWindow) return false;
        const S32 sourceWidth = gViewerWindow->getWindowWidthRaw();
        const S32 sourceHeight = gViewerWindow->getWindowHeightRaw();
        if (sourceWidth <= 0 || sourceHeight <= 0) return false;
        box = scissor.box.data();
        sourceExtent = {static_cast<U32>(sourceWidth), static_cast<U32>(sourceHeight)};
    }
    return FiredodoD3D12UiBatchRecorder::instance().recordUiBatch(
        mode,
        count,
        vertices4f,
        texcoords2f,
        colors4u,
        glTexName,
        nullptr,
        nullptr,
        box,
        true,
        sourceExtent);
}

bool firedodoTryNativeD3D12PickObject(
    S32 screenX,
    S32 screenY,
    U32& outObjectDrawId,
    float& outNormalizedDepth) noexcept
{
    auto& st = nativeCutoverState();
    {
        WorldTexRegistryLockGuard regLock(st);
        if (st.viewportWidth > 0u && st.viewportHeight > 0u &&
            (!st.pickableObjects.empty() || !st.sceneDraws.empty()))
        {
            return tryPickObjectRayLocked(st, screenX, screenY, outObjectDrawId, outNormalizedDepth);
        }
    }
    auto& mp = firedodo_d3d12_cutover::mainThreadPickState();
    std::lock_guard<std::mutex> pickLock(mp.mutex);
    return firedodo_d3d12_cutover::tryPickObjectRayMainThread(mp, screenX, screenY, outObjectDrawId, outNormalizedDepth);
}

bool firedodoTryNativeD3D12PickObjectUuid(
    S32 screenX,
    S32 screenY,
    bool allowUnselectable,
    LLUUID& outObjectUuid,
    std::uintptr_t* outRegionKey,
    float& outNormalizedDepth) noexcept
{
    auto& st = nativeCutoverState();
    std::uintptr_t regKey = 0u;
    bool hit = false;
    bool triedLive = false;
    {
        WorldTexRegistryLockGuard regLock(st);
        if (st.viewportWidth > 0u && st.viewportHeight > 0u && !st.pickableObjects.empty())
        {
            triedLive = true;
            hit = tryPickObjectUuidRayLocked(
                st, screenX, screenY, allowUnselectable, outObjectUuid, regKey, outNormalizedDepth, nullptr);
        }
    }
    if (!triedLive)
    {
        auto& mp = firedodo_d3d12_cutover::mainThreadPickState();
        std::lock_guard<std::mutex> pickLock(mp.mutex);
        hit = firedodo_d3d12_cutover::tryPickObjectUuidRayMainThread(
            mp, screenX, screenY, allowUnselectable, outObjectUuid, regKey, outNormalizedDepth, nullptr);
    }
    if (outRegionKey)
    {
        *outRegionKey = hit ? regKey : 0u;
    }
    return hit;
}

bool firedodoTryNativeD3D12PickObjectUuid(
    S32 screenX,
    S32 screenY,
    LLUUID& outObjectUuid,
    float& outNormalizedDepth) noexcept
{
    return firedodoTryNativeD3D12PickObjectUuid(
        screenX, screenY, false, outObjectUuid, nullptr, outNormalizedDepth);
}




bool firedodoQueryD3D12AvatarImpostorSlotValid(
    std::uint32_t atlasSlot,
    std::uint32_t expectedEpoch) noexcept
{
    if (atlasSlot >= kFiredodoAvatarImpostorMaxSlots || expectedEpoch == 0u)
    {
        return false;
    }
    return sImpostorSlotValidEpoch[atlasSlot].load(std::memory_order_acquire) == expectedEpoch;
}

bool firedodoQueryD3D12AvatarImpostorSlotState(
    std::uint32_t atlasSlot,
    std::uint32_t* outValidEpoch,
    bool* outBakedIsJellyDoll,
    bool* outBakedHadIncompleteTextures) noexcept
{
    if (outValidEpoch) *outValidEpoch = 0u;
    if (outBakedIsJellyDoll) *outBakedIsJellyDoll = false;
    if (outBakedHadIncompleteTextures) *outBakedHadIncompleteTextures = false;
    if (atlasSlot >= kFiredodoAvatarImpostorMaxSlots)
    {
        return false;
    }
    const std::uint32_t epoch = sImpostorSlotValidEpoch[atlasSlot].load(std::memory_order_acquire);
    if (epoch == 0u)
    {
        return false;
    }
    if (outValidEpoch)
    {
        *outValidEpoch = epoch;
    }
    if (outBakedIsJellyDoll)
    {
        *outBakedIsJellyDoll =
            (sImpostorSlotIsJellyDoll[atlasSlot].load(std::memory_order_relaxed) != 0u);
    }
    if (outBakedHadIncompleteTextures)
    {
        *outBakedHadIncompleteTextures =
            (sImpostorSlotIncompleteTextures[atlasSlot].load(std::memory_order_relaxed) != 0u);
    }
    return true;
}

void firedodoInvalidateD3D12AvatarImpostorSlot(std::uint32_t atlasSlot) noexcept
{
    if (atlasSlot < kFiredodoAvatarImpostorMaxSlots)
    {
        sImpostorSlotValidEpoch[atlasSlot].store(0u, std::memory_order_release);
        sImpostorSlotIsJellyDoll[atlasSlot].store(0u, std::memory_order_relaxed);
        sImpostorSlotIncompleteTextures[atlasSlot].store(0u, std::memory_order_relaxed);
        sImpostorSlotIncompleteMeshesOrSlices[atlasSlot].store(0u, std::memory_order_release);
    }
}

void firedodoQueryWave1ACoreTelemetry(FiredodoWave1ACoreTelemetry* outTelemetry) noexcept
{
    if (!outTelemetry)
    {
        return;
    }
    *outTelemetry = FiredodoWave1ACoreTelemetry{};
    const auto& ng = nextGenState();
    outTelemetry->currentDlssMipBias = ng.activeDlssMipBias.load(std::memory_order_relaxed);
    outTelemetry->samplerHeapTotalDescriptors =
        (ng.bindlessSamplerHeap != nullptr) ? kDirectNativeSamplerHeapTotalDescriptors : 0u;
    outTelemetry->samplerActiveBankIndex = ng.activeSamplerBankIndex.load(std::memory_order_relaxed);
    outTelemetry->samplerActiveBankGpuHandlePtr = ng.activeSamplerBankGpuHandlePtr.load(std::memory_order_relaxed);
    outTelemetry->impostorBakesCompletedTotal = ng.impostorBakesCompletedTotal.load(std::memory_order_relaxed);

    std::uint32_t validSlots = 0u;
    for (std::uint32_t i = 0u; i < kFiredodoAvatarImpostorMaxSlots; ++i)
    {
        if (sImpostorSlotValidEpoch[i].load(std::memory_order_relaxed) != 0u)
        {
            ++validSlots;
        }
    }
    outTelemetry->impostorValidSlotCount = validSlots;
    outTelemetry->impostorBakesLastFrame = ng.impostorBakesLastFrame.load(std::memory_order_relaxed);
    outTelemetry->impostorBillboardsDrawnLastFrame = ng.impostorBillboardsDrawnLastFrame.load(std::memory_order_relaxed);
    outTelemetry->impostorShadowBillboardsDrawnLastFrame =
        ng.impostorShadowBillboardsDrawnLastFrame.load(std::memory_order_relaxed);

    firedodoQueryNativeD3D12UiCacheStats(
        &outTelemetry->uiCachedLayerHits,
        &outTelemetry->uiCachedLayerMisses,
        &outTelemetry->uiCachedLayerBypassed,
        nullptr);

    outTelemetry->worldTexRegistryMutexMaxWaitUs =
        static_cast<double>(sWorldTexRegistryMaxWaitNs.load(std::memory_order_relaxed)) * 0.001;
    outTelemetry->worldTexRegistryMutexLockCount =
        sWorldTexRegistryLockCount.load(std::memory_order_relaxed);
}

ID3D12Resource* firedodoGetCompletedPreWaterHdrForTest(unsigned long long serial) noexcept
{
    const auto& state = nativeCutoverState();
    const auto& ng = nextGenState();
    const U64 completed = state.directPresentFence ? state.directPresentFence->GetCompletedValue() : 0u;
    if (!serial || serial != state.directPresentFrameSerial || !state.directPresentFenceValue ||
        completed == UINT64_MAX || completed < state.directPresentFenceValue ||
        !ng.wave2bWaterPreAlphaCopiesLastFrame.load(std::memory_order_relaxed))
    {
        return nullptr;
    }
    return ng.waterPreAlphaHdrD3D12;
}

ID3D12Resource* firedodoGetHairOrderPreWaterHdrForTest(U64 serial) noexcept
{
    return firedodoGetCompletedPreWaterHdrForTest(serial);
}

U64 firedodoGetHairOrderTwoPassDrawsForTest() noexcept
{
    return sRiggedAlphaTwoPassDraws;
}

void firedodoQueryWave2BCoreTelemetry(FiredodoWave2BCoreTelemetry* outTelemetry) noexcept
{
    if (!outTelemetry)
    {
        return;
    }
    *outTelemetry = FiredodoWave2BCoreTelemetry{};
    const auto& state = nativeCutoverState();
    const auto& ng = nextGenState();
    outTelemetry->punctualLightsUploadedLastFrame =
        ng.wave2bPunctualLightCountLastFrame.load(std::memory_order_relaxed);
    outTelemetry->additiveAlphaDrawsLastFrame =
        ng.wave2bAdditiveAlphaDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->terrainRegionsUploadedLastFrame =
        ng.wave2bTerrainRegionCountLastFrame.load(std::memory_order_relaxed);
    outTelemetry->waterExclusionDrawsLastFrame =
        ng.wave2bWaterExclusionDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->csmActiveCascadeCount =
        ng.wave2bCsmCascadeCountLastFrame.load(std::memory_order_relaxed);
    outTelemetry->csmShadowMapDim =
        (outTelemetry->csmActiveCascadeCount > 0u) ? std::max<U32>(512u, state.directPresentShadowMapDim) : 0u;
    outTelemetry->multiProbesBoundLastFrame =
        ng.wave2bMultiProbeCountLastFrame.load(std::memory_order_relaxed);

    const bool bloomActive = (ng.wave2bBloomActiveLastFrame.load(std::memory_order_relaxed) != 0u);
    outTelemetry->bloomExecutedLastFrame = bloomActive;
    outTelemetry->bloomMipLevelsActive = bloomActive ? 5u : 0u;
    outTelemetry->bloomIntensityAppliedLastFrame =
        ng.wave2bBloomIntensityLastFrame.load(std::memory_order_relaxed);

    outTelemetry->waterPreAlphaCopiedLastFrame =
        (ng.wave2bWaterPreAlphaCopiesLastFrame.load(std::memory_order_relaxed) != 0u);
    outTelemetry->waterDepthSrvBoundLastFrame =
        (ng.wave2bWaterDepthSrvBoundLastFrame.load(std::memory_order_relaxed) != 0u);
    outTelemetry->planarMirrorRenderedLastFrame =
        (ng.wave2bPlanarMirrorRenderedLastFrame.load(std::memory_order_relaxed) != 0u);

    outTelemetry->bloomPassesTotal =
        ng.wave2bBloomPassesTotal.load(std::memory_order_relaxed);
    outTelemetry->planarMirrorPassesTotal =
        ng.wave2bPlanarMirrorPassesTotal.load(std::memory_order_relaxed);
    outTelemetry->waterExclusionPassesTotal =
        ng.wave2bWaterExclusionPassesTotal.load(std::memory_order_relaxed);
}

void firedodoQueryWave3CCoreTelemetry(FiredodoWave3CCoreTelemetry* outTelemetry) noexcept
{
    if (!outTelemetry)
    {
        return;
    }
    *outTelemetry = FiredodoWave3CCoreTelemetry{};
    const auto& ng = nextGenState();
    const bool gtaoActive = (ng.wave3cGtaoActiveLastFrame.load(std::memory_order_relaxed) != 0u);
    outTelemetry->gtaoExecutedLastFrame = gtaoActive;
    outTelemetry->gtaoWidth = gtaoActive ? ng.gtaoWidth : 0u;
    outTelemetry->gtaoHeight = gtaoActive ? ng.gtaoHeight : 0u;
    outTelemetry->gtaoEffectAppliedLastFrame = ng.wave3cGtaoEffectLastFrame.load(std::memory_order_relaxed);

    const bool dofActive = (ng.wave3cDofActiveLastFrame.load(std::memory_order_relaxed) != 0u);
    outTelemetry->dofExecutedLastFrame = dofActive;
    outTelemetry->dofFocusDistanceLastFrame = ng.wave3cDofFocusDistLastFrame.load(std::memory_order_relaxed);
    outTelemetry->dofMaxCoCLastFrame = ng.wave3cDofMaxCoCLastFrame.load(std::memory_order_relaxed);

    const U32 fsaaMode = ng.wave3cFsaaModeLastFrame.load(std::memory_order_relaxed);
    outTelemetry->fsaaExecutedLastFrame = (fsaaMode != 0u);
    outTelemetry->fsaaModeAppliedLastFrame = fsaaMode;
    outTelemetry->noPostBypassedLastFrame =
        (ng.wave3cNoPostActiveLastFrame.load(std::memory_order_relaxed) != 0u);
    outTelemetry->worldDepthResolvedToUiDsvLastFrame =
        (ng.wave3cUiDepthResolvedLastFrame.load(std::memory_order_relaxed) != 0u);

    outTelemetry->riggedSelectionOutlineItemsDrawnLastFrame =
        ng.wave3cRiggedOutlineDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->hudSelectionOutlineItemsDrawnLastFrame =
        ng.wave3cHudOutlineDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->debugAlphaDrawsLastFrame =
        ng.wave3cDebugAlphaDrawsLastFrame.load(std::memory_order_relaxed);

    outTelemetry->rtt3DPreviewDrawsTotal =
        ng.wave3cRtt3DPreviewDrawsTotal.load(std::memory_order_relaxed);
    outTelemetry->rtt3DSkinnedDrawsTotal =
        ng.wave3cRtt3DSkinnedDrawsTotal.load(std::memory_order_relaxed);
    outTelemetry->rtt3DGltfPreviewDrawsTotal =
        ng.wave3cRtt3DGltfPreviewDrawsTotal.load(std::memory_order_relaxed);

    outTelemetry->depthSnapshotsReadbackTotal =
        ng.wave3cDepthSnapshotReadbacksTotal.load(std::memory_order_relaxed);
    outTelemetry->suppressedSwapChainPresentsTotal =
        ng.wave3cSuppressedSwapChainPresentsTotal.load(std::memory_order_relaxed);
    outTelemetry->swapChainPresentCallsDuringSuppressedSnapshot =
        ng.wave3cSwapChainPresentsDuringSuppressedTotal.load(std::memory_order_relaxed);

    outTelemetry->gtaoPassesTotal =
        ng.wave3cGtaoPassesTotal.load(std::memory_order_relaxed);
    outTelemetry->dofPassesTotal =
        ng.wave3cDofPassesTotal.load(std::memory_order_relaxed);
    outTelemetry->fsaaPassesTotal =
        ng.wave3cFxaaSmaaPassesTotal.load(std::memory_order_relaxed);
    outTelemetry->specularAaActiveLastFrame =
        ng.wave3cSpecularAaActiveLastFrame.load(std::memory_order_relaxed) != 0u;
    outTelemetry->clusteredLightsActiveLastFrame =
        ng.wave3cClusteredActiveLastFrame.load(std::memory_order_relaxed) != 0u;
    outTelemetry->clusteredNonEmptyClustersLastFrame =
        ng.wave3cClusterNonEmptyLastFrame.load(std::memory_order_relaxed);
    outTelemetry->clusteredTotalLightRefsLastFrame =
        ng.wave3cClusterTotalRefsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->clusteredMaxLightsPerClusterLastFrame =
        ng.wave3cClusterMaxPerClusterLastFrame.load(std::memory_order_relaxed);
}

void firedodoQueryFas17HotfixTelemetry(FiredodoFas17HotfixTelemetry* outTelemetry) noexcept
{
    if (!outTelemetry)
    {
        return;
    }
    *outTelemetry = FiredodoFas17HotfixTelemetry{};
    const auto& ng = nextGenState();
    outTelemetry->uiReversePainterDemotionsLastFrame =
        ng.uiReversePainterDemotionsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->uiReversePainterDemotionsTotal =
        ng.uiReversePainterDemotionsTotal.load(std::memory_order_relaxed);
    outTelemetry->impostorTileWidth = kFiredodoAvatarImpostorTileWidth;
    outTelemetry->impostorTileHeight = kFiredodoAvatarImpostorTileHeight;
    outTelemetry->impostorAnglesPerSlot = kFiredodoAvatarImpostorAnglesPerSlot;
    outTelemetry->impostorMaxSlots = kFiredodoAvatarImpostorMaxSlots;
    outTelemetry->impostorPerspectiveBakesLastFrame =
        ng.impostorBakesLastFrame.load(std::memory_order_relaxed);
    outTelemetry->impostorPerspectiveBakesTotal =
        ng.impostorBakesCompletedTotal.load(std::memory_order_relaxed);
    outTelemetry->impostorSoftAlphaDrawsBakedLastFrame =
        ng.impostorSoftAlphaDrawsBakedLastFrame.load(std::memory_order_relaxed);
    outTelemetry->impostorSoftAlphaDrawsBakedTotal =
        ng.impostorSoftAlphaDrawsBakedTotal.load(std::memory_order_relaxed);

    std::uint32_t validSlots = 0u;
    std::uint32_t jellySlots = 0u;
    std::uint32_t incompleteSlots = 0u;
    for (std::uint32_t i = 0u; i < kFiredodoAvatarImpostorMaxSlots; ++i)
    {
        if (sImpostorSlotValidEpoch[i].load(std::memory_order_acquire) != 0u)
        {
            ++validSlots;
            if (sImpostorSlotIsJellyDoll[i].load(std::memory_order_relaxed) != 0u)
            {
                ++jellySlots;
            }
            if (sImpostorSlotIncompleteTextures[i].load(std::memory_order_relaxed) != 0u)
            {
                ++incompleteSlots;
            }
        }
    }
    outTelemetry->impostorValidSlotCount = validSlots;
    outTelemetry->impostorJellyDollSlotCount = jellySlots;
    outTelemetry->impostorIncompleteTextureSlotCount = incompleteSlots;
}

void firedodoDrainPendingWorldTexStagingForScene() noexcept
{
    const U32 pendingStagingNow = sPendingWorldTexStagingCount.load(std::memory_order_acquire);
    if (pendingStagingNow == 0u)
    {
        return;
    }
    auto& st = nativeCutoverState();
    static thread_local bool sHasLastDrainCamOrigin = false;
    static thread_local std::array<float, 3> sLastDrainCamOrigin{};
    static thread_local U32 sDrainCamMotionTailFrames = 0u;
    bool drainCamMoving = false;
    if (sHasLastDrainCamOrigin)
    {
        const float cdx = st.cameraOrigin[0] - sLastDrainCamOrigin[0];
        const float cdy = st.cameraOrigin[1] - sLastDrainCamOrigin[1];
        const float cdz = st.cameraOrigin[2] - sLastDrainCamOrigin[2];
        const float moveSq = cdx * cdx + cdy * cdy + cdz * cdz;
        if (!std::isfinite(moveSq) || moveSq > 0.0025f)
        {
            sDrainCamMotionTailFrames = 8u;
            drainCamMoving = true;
        }
        else if (sDrainCamMotionTailFrames > 0u)
        {
            --sDrainCamMotionTailFrames;
            drainCamMoving = true;
        }
    }
    sLastDrainCamOrigin = st.cameraOrigin;
    sHasLastDrainCamOrigin = true;
    const bool stagingBacklog = (pendingStagingNow > 48u);
    if (drainCamMoving && st.directPresentWorldStarted && !gHeadlessClient)
    {
        firedodo_d3d12_cutover::drainPendingWorldTexStagingLocked(
            st,
            stagingBacklog ? 16u : 12u,
            stagingBacklog ? (6ull * 1024ull * 1024ull) : (4ull * 1024ull * 1024ull),
            stagingBacklog ? 0.50 : 0.35,
            false);
        return;
    }
    firedodo_d3d12_cutover::drainPendingWorldTexStagingLocked(
        st,
        stagingBacklog ? 48u : 24u,
        stagingBacklog ? (16ull * 1024ull * 1024ull) : (8ull * 1024ull * 1024ull),
        stagingBacklog ? 1.5 : 0.75,
        false);
}

std::uint64_t firedodoTrimEmptyD3D12TextureSlabs() noexcept
{
    const std::uint64_t reclaimed = textureSlabAllocator().reapEmptySlabs(1u);
    bumpWorldTexResidencyMutationEpoch();
    return reclaimed;
}

bool firedodoDeferReleaseD3D12ObjectOnNativeFence(
    IUnknown* resource,
    std::uint64_t estimatedBytes) noexcept
{
    if (!resource)
    {
        return false;
    }
    using namespace firedodo_d3d12_cutover;
    std::lock_guard<std::mutex> lock(sExternalDeferredReleaseMutex);
    if (!sNativeDeviceLiveForDeferredRelease.load(std::memory_order_acquire))
    {
        return false;
    }
    // Wait +4 frames so all 3 descriptor-ring slices cycle through NULL overwrites + 1 async overlap frame
    // before any retired GPU VA (e.g. NRC/RadCache/ReSTIR on live DXR tier switch) is unmapped.
    const U64 fenceTarget = sLatestKnownFenceTargetAtomic.load(std::memory_order_acquire) + 4u;
    try
    {
        sExternalDeferredReleaseStaging.push_back(
            D3D12DeferredReleaseEntry{resource, fenceTarget, estimatedBytes, 0u});
        sHasExternalDeferredReleases.store(true, std::memory_order_release);
        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(1u, std::memory_order_relaxed);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoIsWorldTexKeyWantedByVisibleAlphaOrMaskNow(std::uint64_t texKey) noexcept
{
    if (texKey == 0u)
    {
        return false;
    }
    const std::uint32_t curFrame = std::max<std::uint32_t>(
        1u, static_cast<std::uint32_t>(LLFrameTimer::getFrameCount()));
    return firedodoIsD3D12TextureWantedByVisibleAlphaOrMask(
        texKey, curFrame, kFiredodoVisibleAlphaMaskDefaultGraceFrames);
}

bool firedodoIsCameraZoomInspectActiveNow() noexcept
{
    return firedodoGetD3D12CameraZoomInspectState(nullptr, nullptr);
}

void firedodoPublishDirectNativeStaticArenaCopySpans(
    std::uint64_t arenaGeneration,
    bool resetGeneration,
    std::size_t baseDeltaVertOffset,
    const void* vertSpansRaw,
    std::size_t vertSpanCount,
    std::size_t baseDeltaIdxOffset,
    const void* idxSpansRaw,
    std::size_t idxSpanCount) noexcept
{
    using namespace firedodo_d3d12_cutover;
    static_assert(sizeof(FiredodoRiggedBindCopySpan) == 12u);
    const auto* vertSpans = static_cast<const FiredodoRiggedBindCopySpan*>(vertSpansRaw);
    const auto* idxSpans = static_cast<const FiredodoRiggedBindCopySpan*>(idxSpansRaw);
    auto& spanSt = staticArenaCopySpanState();
    if (resetGeneration || spanSt.generation != arenaGeneration)
    {
        spanSt.stagedVertSpans.clear();
        spanSt.stagedIdxSpans.clear();
        spanSt.generation = arenaGeneration;
    }
    auto appendShifted = [](
        std::vector<FiredodoRiggedBindCopySpan>& dst,
        std::size_t baseSrcOff,
        const FiredodoRiggedBindCopySpan* src,
        std::size_t cnt) {
        if (!src || cnt == 0u) return;
        dst.reserve(dst.size() + cnt);
        for (std::size_t i = 0u; i < cnt; ++i)
        {
            if (src[i].elementCount == 0u) continue;
            FiredodoRiggedBindCopySpan sp = src[i];
            sp.srcDeltaOffset += static_cast<U32>(baseSrcOff);
            if (!dst.empty())
            {
                auto& prev = dst.back();
                if (prev.dstBaseOffset + prev.elementCount == sp.dstBaseOffset &&
                    prev.srcDeltaOffset + prev.elementCount == sp.srcDeltaOffset)
                {
                    prev.elementCount += sp.elementCount;
                    continue;
                }
            }
            dst.push_back(sp);
        }
    };
    try
    {
        appendShifted(spanSt.stagedVertSpans, baseDeltaVertOffset, vertSpans, vertSpanCount);
        appendShifted(spanSt.stagedIdxSpans, baseDeltaIdxOffset, idxSpans, idxSpanCount);
    }
    catch (...)
    {
    }
}

void firedodoQueryP23CoreDiag(
    std::uint32_t& outRiggedHigh,
    std::uint32_t& outIndirectHigh,
    std::uint32_t& outHeapsHigh,
    std::uint32_t& outWorldSlabsHigh,
    std::uint32_t& outWorldTexGetDesc,
    std::uint32_t& outWorldTexBc5Bitset,
    std::uint32_t& outTexMatSkipped,
    std::uint32_t& outTexMatApplied,
    std::uint32_t& outParallelOpaqueSorts,
    std::uint32_t& outParallelCsmLists) noexcept
{
    using namespace firedodo_d3d12_cutover;
    U32 riggedHigh = 0u;
    U32 indirectHigh = 0u;
    U32 heapsHigh = 0u;
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::mutex> lock(st.mutex);
        auto& ng = nextGenState();

        if (ng.reservedRiggedBindVb.active())
        {
            if (ng.reservedRiggedBindVb.isHighResidencyPinned()) ++riggedHigh;
        }
        else if (isD3D12PageablePinnedHighResidency(ng.riggedBindVertexDefault))
        {
            ++riggedHigh;
        }
        if (ng.reservedRiggedIb.active())
        {
            if (ng.reservedRiggedIb.isHighResidencyPinned()) ++riggedHigh;
        }
        else if (isD3D12PageablePinnedHighResidency(ng.riggedIndexDefault))
        {
            ++riggedHigh;
        }
        if (ng.reservedSkinnedCurrVb.active())
        {
            if (ng.reservedSkinnedCurrVb.isHighResidencyPinned()) ++riggedHigh;
        }
        else if (isD3D12PageablePinnedHighResidency(ng.skinnedCurrVertexDefault))
        {
            ++riggedHigh;
        }
        if (ng.reservedSkinnedPrevPos.active())
        {
            if (ng.reservedSkinnedPrevPos.isHighResidencyPinned()) ++riggedHigh;
        }
        else if (isD3D12PageablePinnedHighResidency(ng.skinnedPrevPosDefault))
        {
            ++riggedHigh;
        }
        if (isD3D12PageablePinnedHighResidency(ng.skinInputDefault))
        {
            ++riggedHigh;
        }

        ID3D12Pageable* const indBufs[11] = {
            ng.gpuDrawPacketDefault,
            ng.gpuCullBoundsDefault,
            ng.gpuSceneDrawPacketsDefault,
            ng.gpuSceneCullBoundsDefault,
            ng.gpuSceneLodTableDefault,
            ng.indirectVisFlagsDefault[0],
            ng.indirectVisFlagsDefault[1],
            ng.indirectGroupCountsDefault,
            ng.indirectGroupOffsetsDefault,
            ng.indirectBucketCountsDefault,
            ng.indirectArgsDefault};
        for (ID3D12Pageable* p : indBufs)
        {
            if (isD3D12PageablePinnedHighResidency(p)) ++indirectHigh;
        }

        ID3D12Pageable* const svHeaps[2] = {
            st.directPresentSrvHeap,
            ng.bindlessSamplerHeap};
        for (ID3D12Pageable* p : svHeaps)
        {
            if (isD3D12PageablePinnedHighResidency(p)) ++heapsHigh;
        }
    }
    outRiggedHigh = riggedHigh;
    outIndirectHigh = indirectHigh;
    outHeapsHigh = heapsHigh;
    outWorldSlabsHigh = textureSlabAllocator().countWorldSlabsPinnedHighResidency();
    outWorldTexGetDesc = sP23CoreDiag.worldTexGetDescCallsLastFrame.load(std::memory_order_relaxed);
    outWorldTexBc5Bitset = sP23CoreDiag.worldTexBc5BitsetActive.load(std::memory_order_relaxed);
    outTexMatSkipped = sP23CoreDiag.texMatScanSkippedLastFrame.load(std::memory_order_relaxed);
    outTexMatApplied = sP23CoreDiag.texMatDrawsAppliedLastFrame.load(std::memory_order_relaxed);
    outParallelOpaqueSorts = sP23CoreDiag.parallelOpaqueChunkSortsLastFrame.load(std::memory_order_relaxed);
    outParallelCsmLists = sP23CoreDiag.parallelCsmWorkerListsLastBake.load(std::memory_order_relaxed);
}

using firedodo_d3d12_cutover::sZeroGlOpenGlPreLoadCount;
using firedodo_d3d12_cutover::sZeroGlOpenGlPreGetProcCount;

extern "C" __declspec(dllexport) void __cdecl firedodoQuerySculptZeroGlDiag(
    void* outBuf,
    std::uint32_t bufBytes) noexcept
{
    if (outBuf == nullptr || bufBytes < sizeof(std::uint32_t))
    {
        return;
    }
    FiredodoSculptZeroGlDiagWire wire{};
    wire.structBytes = static_cast<std::uint32_t>(sizeof(wire));
    wire.delayLoadHookInstalled = (__pfnDliNotifyHook2 == &firedodoDelayLoadNotifyHook) ? 1u : 0u;
    wire.openGlPreLoadCount = sZeroGlOpenGlPreLoadCount.load(std::memory_order_acquire);
    wire.openGlPreGetProcCount = sZeroGlOpenGlPreGetProcCount.load(std::memory_order_acquire);
    wire.nonOpenGlNotificationsIgnored = sZeroGlNonOpenGlNotificationsIgnored.load(std::memory_order_acquire);
    if (sZeroGlFirstProcState.load(std::memory_order_acquire) == 2u)
    {
        std::memcpy(wire.firstOpenGlProcName, sZeroGlFirstOpenGlProcName, sizeof(wire.firstOpenGlProcName));
        wire.firstOpenGlProcName[sizeof(wire.firstOpenGlProcName) - 1u] = '\0';
    }
    const std::size_t copyBytes = std::min<std::size_t>(bufBytes, sizeof(wire));
    std::memcpy(outBuf, &wire, copyBytes);
}

extern "C" __declspec(dllexport) void __cdecl firedodoResetZeroGlDelayLoadDiag() noexcept
{
    sZeroGlOpenGlPreLoadCount.store(0u, std::memory_order_release);
    sZeroGlOpenGlPreGetProcCount.store(0u, std::memory_order_release);
    sZeroGlNonOpenGlNotificationsIgnored.store(0u, std::memory_order_release);
    sZeroGlFirstProcState.store(1u, std::memory_order_acq_rel);
    std::memset(sZeroGlFirstOpenGlProcName, 0, sizeof(sZeroGlFirstOpenGlProcName));
    sZeroGlFirstProcState.store(0u, std::memory_order_release);
}

