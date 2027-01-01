// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_queues_and_bcn_internal.h
 * @brief Command queue sync, async copy/scene compute, GPU-BCn pipeline, and login warmup (M3a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_ui_engine_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace firedodo_d3d12_cutover
{
    inline constexpr U32 kGpuBcnHeapDescsPerSlot = 8u;
    inline constexpr U32 kGpuBcnMaxRawUploadBytesPerSlot = 48u * 1024u * 1024u;
    inline constexpr U32 kGpuBcnMipScratchBytes = 64u * 1024u * 1024u;
    inline constexpr U32 kGpuBcnCompressedBlockBytes = 32u * 1024u * 1024u;
    inline constexpr U32 kGpuBcnReadbackBytesPerSlot = 24u * 1024u * 1024u;
    inline constexpr U32 kGpuBcnMaxTexturesPerFrame = 48u;
    inline constexpr std::size_t kGpuBcnMaxQueuedRawBytes = 128u * 1024u * 1024u;

    struct PendingGpuBcnReadbackMipInfo
    {
        U32 offsetInReadback = 0u;
        U32 rowPitch = 0u;
        U32 tightRowBytes = 0u;
        U32 numRows = 0u;
    };

    struct PendingGpuBcnReadbackItem
    {
        U64 fenceVal = 0u;
        bool usedDirectQueue = false;
        std::array<U8, 16> assetUuid{};
        DXGI_FORMAT chosenFormat = DXGI_FORMAT_UNKNOWN;
        U16 targetW = 0u;
        U16 targetH = 0u;
        U16 cappedSrcExtent = 0u;
        U16 fullWidth = 0u;
        U16 fullHeight = 0u;
        U8 mipCount = 0u;
        U8 metaFlags = 0u;
        U32 unpaddedGpuBytes = 0u;
        U32 tightTotalBytes = 0u;
        U32 readbackEndOffset = 0u;
        std::array<PendingGpuBcnReadbackMipInfo, kDirectNativeWorldTexMipCapacity> mips{};
    };

    inline constexpr U32 kGpuBcnMediaMinExtent = 64u;
    inline constexpr U32 kGpuBcnMediaTrialMaxExtent = 256u;

    struct GpuBcnMediaRefreshTicket
    {
        GpuBcnMediaRefreshTicket(std::shared_ptr<GpuBcnMediaRefreshState> state, U64 key,
            U32 slot, U64 generation, U64 revision, U64 epoch, bool initialUpload = false) noexcept
            : state(std::move(state)), key(key), generation(generation), revision(revision), epoch(epoch), slot(slot),
              initialUpload(initialUpload)
        {}

        ~GpuBcnMediaRefreshTicket() noexcept
        {
            if (state && revision)
            {
                if (initialUpload && !initialSubmitted) state->latestRevision.store(0u, std::memory_order_release);
                U64 owned = revision;
                state->queuedRevision.compare_exchange_strong(owned, 0u, std::memory_order_acq_rel);
            }
        }

        GpuBcnMediaRefreshTicket(const GpuBcnMediaRefreshTicket&) = delete;
        GpuBcnMediaRefreshTicket& operator=(const GpuBcnMediaRefreshTicket&) = delete;

        const std::shared_ptr<GpuBcnMediaRefreshState> state;
        const U64 key;
        const U64 generation;
        const U64 revision;
        const U64 epoch;
        const U32 slot;
        const bool initialUpload;
        bool initialSubmitted = false;
    };

    struct PendingGpuBcnRawJob
    {
        U64 textureKey = 0u;
        LLViewerFetchedTexture* ownerTex = nullptr;
        std::array<U8, 16> assetUuid{};
        bool hasAssetUuid = false;
        U16 fullSrcWidth = 0u;
        U16 fullSrcHeight = 0u;
        std::vector<std::uint8_t> rawPixels;
        U32 srcWidth = 0u;
        U32 srcHeight = 0u;
        U32 srcComponents = 4u;
        U32 targetW = 0u;
        U32 targetH = 0u;
        U32 cappedSrcExtent = 0u;
        U32 mipCount = 1u;
        DXGI_FORMAT chosenFormat = DXGI_FORMAT_BC1_UNORM;
        U32 modeFlags = 0u;
        bool flipY = false;
        bool isAlphaOnlyFormat = false;
        bool hasSemiTransparentPixels = false;
        bool hasAlphaMaskPixels = false;
        bool isFullyTransparentTex = false;
        bool preserveBc7Material = false;
        bool priorityAvatarTex = false;
        U64 enqueueEpoch = 0u;
        U32 preReservedSlotIdx = UINT32_MAX;
        U64 preReservedSlotGen = 0u;
        std::unique_ptr<GpuBcnMediaRefreshTicket> mediaRefresh;
    };

    struct RecordedGpuBcnMediaRefresh
    {
        std::unique_ptr<GpuBcnMediaRefreshTicket> ticket;
        ID3D12Resource* destination = nullptr;
    };

    struct RecordedGpuBcnMediaRefreshes
    {
        std::array<RecordedGpuBcnMediaRefresh, kGpuBcnMaxTexturesPerFrame> entries;
        U32 count = 0u;
    };

    extern std::mutex sPendingGpuBcnMutex;
    extern std::deque<PendingGpuBcnRawJob> sPendingGpuBcnQueue;
    extern std::atomic<std::size_t> sPendingGpuBcnQueuedBytes;
    extern std::atomic<U32> sPendingGpuBcnQueuedCount;
    extern std::array<std::vector<PendingGpuBcnReadbackItem>, 3> sBcnPendingReadbacks;
    inline constexpr std::size_t kRawBufferTrialBytes = 1024u * 1024u;
    inline constexpr std::size_t kRawBufferTrialCount = 8u;
    extern std::size_t sRawBufferTrialFreeCount;
    extern std::atomic<U32> sUnifiedAsyncHeapSwitchCount;

    struct LoginBgWarmupState
    {
        std::mutex mutex;
        std::thread worker;
        std::atomic<bool> stopRequested{false};
        bool started = false;
        bool completed = false;
        ID3D12Device* targetDevice = nullptr;
        ID3D12PipelineState* dlssReactiveCsPso = nullptr;
        ID3D12PipelineState* bcnUnpackMip0Pso = nullptr;
        ID3D12PipelineState* bcnDownsampleMipPso = nullptr;
        ID3D12PipelineState* bcnEncodeBc1Pso = nullptr;
        ID3D12PipelineState* bcnEncodeBc3Pso = nullptr;
        ID3D12PipelineState* bcnEncodeBc5Pso = nullptr;
        ID3D12PipelineState* bcnEncodeBc7Pso = nullptr;
    };

    bool waitForDirectNativeFenceLocked(
        ID3D12Fence* fence,
        HANDLE fenceEvent,
        U64 targetValue,
        const char* phase) noexcept;

    bool drainDirectNativeAsyncCopyQueueLocked(
        FiredodoD3D12NativeCutoverState& st,
        const char* phase,
        bool allowRemovedDevice = false) noexcept;
    void releaseDirectNativeAsyncCopyQueueLocked() noexcept;
    bool ensureDirectNativeAsyncCopyReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept;

    bool gpuBcnEnabled() noexcept;
    bool gpuBcnMediaSourceShape(U32 width, U32 height) noexcept;
    U32 gpuBcnMediaFullMipCount(U32 width, U32 height) noexcept;
    std::shared_ptr<GpuBcnMediaRefreshState> gpuBcnMediaOwnerLocked(
        const FiredodoD3D12NativeCutoverState& st, U64 key) noexcept;
    bool gpuBcnMediaOwnsKeyLocked(const FiredodoD3D12NativeCutoverState& st, U64 key) noexcept;
    bool gpuBcnMediaRefreshOwnsSlotLocked(
        const FiredodoD3D12NativeCutoverState& st,
        const GpuBcnMediaRefreshTicket& ticket) noexcept;
    bool isGpuBcnMediaJobShape(const PendingGpuBcnRawJob& job) noexcept;
    bool gpuBcnMediaHasOwnedLayout(
        const FiredodoD3D12NativeCutoverState& st,
        const GpuBcnMediaRefreshState& owner) noexcept;
    bool canRecordGpuBcnMediaRefreshLocked(
        const FiredodoD3D12NativeCutoverState& st,
        const PendingGpuBcnRawJob& job,
        const GpuBcnMediaRefreshTicket& ticket) noexcept;
    void finishGpuBcnMediaRefreshesLocked(
        FiredodoD3D12NativeCutoverState& st,
        const RecordedGpuBcnMediaRefreshes& recorded,
        U64 fence) noexcept;
    int gpuBcnRawBufferTrialMode() noexcept;
    void trimGpuBcnRawTrialFreeLocked(std::size_t keep) noexcept;
    void serviceGpuBcnRawTrial(bool worldStarted, bool residencyPressure) noexcept;
    bool takeGpuBcnRawTrialBuffer(std::size_t bytes, std::vector<std::uint8_t>& target);
    void releaseGpuBcnRawAfterUpload(PendingGpuBcnRawJob& consumed) noexcept;
    void clearPendingGpuBcnQueue() noexcept;
    bool preClassifyWorldTextureForGpuBcn(
        U64 textureKey,
        LLViewerFetchedTexture* ownerTex,
        const U8* optAssetUuid16,
        U16 fullSrcWidth,
        U16 fullSrcHeight,
        U32 srcWidth,
        U32 srcHeight,
        const std::uint8_t* srcPixels,
        bool flipY,
        U32 srcComponents,
        bool isAlphaOnlyFormat,
        PendingGpuBcnRawJob& outJob) noexcept;
    bool enqueuePendingGpuBcnRawJob(PendingGpuBcnRawJob&& job) noexcept;
    void requeuePendingGpuBcnRawJob(PendingGpuBcnRawJob& job) noexcept;
    std::shared_ptr<GpuBcnMediaRefreshState> bindInitialGpuBcnMediaJobLocked(
        const FiredodoD3D12NativeCutoverState& st,
        U64 key,
        U32 slot,
        U64 revision,
        std::span<const U8> rgba,
        std::size_t maxOwners);
    D3D12_CPU_DESCRIPTOR_HANDLE gpuBcnSvCpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept;
    D3D12_GPU_DESCRIPTOR_HANDLE gpuBcnSvGpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept;
    void writeGpuBcnSlotDescriptorsLocked(
        ID3D12Device* dev, DirectNativeNextGenState& ng, U32 slot) noexcept;
    bool isDirectNativeGpuBcnSlotBusyLocked(
        const DirectNativeNextGenState& ng, U32 slot) noexcept;
    void harvestCompletedGpuBcnReadbacksLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    bool drainDirectNativeGpuBcnQueueLocked(
        FiredodoD3D12NativeCutoverState& st,
        const char* phase,
        bool allowRemovedDevice = false) noexcept;
    void releaseDirectNativeGpuBcnLocked() noexcept;
    // R116 (Punkt 7): Reclaim the 96 MiB GPU BCn scratch buffers when all async slots are idle.
    bool releaseIdleDirectNativeGpuBcnScratchLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 curViewerFrame) noexcept;
    bool ensureDirectNativeGpuBcnPipelineAndBuffersLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        U32 neededRawBytes,
        U32 neededReadbackBytes,
        bool allowBlockingWait = false) noexcept;
    bool ensureDirectNativeGpuBcnComputeQueueReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        bool allowBlockingWait = false) noexcept;
    bool drainDirectNativeSceneComputeQueueLocked(
        FiredodoD3D12NativeCutoverState& st,
        const char* phase,
        bool allowRemovedDevice = false) noexcept;
    void releaseDirectNativeSceneComputeQueueLocked() noexcept;
    bool ensureDirectNativeSceneComputeQueueReadyLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    bool beginDirectNativeSceneComputePreGfxListLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    bool beginDirectNativeSceneComputeEpilogueListLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    bool beginDirectNativeSecondaryDirectListLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        ID3D12CommandAllocator* (&allocs)[3],
        ID3D12GraphicsCommandList*& cmdList,
        bool countHeapSwitch) noexcept;
    bool beginDirectNativeAsyncEpilogueDirectBListLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    bool beginDirectNativeUiOverlapListLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept;
    U32 resolveDesiredDirectNativeShadowMapDim() noexcept;

    LoginBgWarmupState& loginBgWarmupState() noexcept;
    void releaseLoginBgWarmupPsosLocked(LoginBgWarmupState& ws) noexcept;
    void stopAndJoinLoginWarmupWorker() noexcept;
    bool ensureGpuBcnRootSigLocked(ID3D12Device* dev, DirectNativeNextGenState& ng) noexcept;
    void adoptLoginBgWarmupResultsLocked(FiredodoD3D12NativeCutoverState& st) noexcept;
    void warmUpLoginShadersIncrementalLocked(
        FiredodoD3D12NativeCutoverState& st, U32 maxStepsPerFrame) noexcept;
} // namespace firedodo_d3d12_cutover
