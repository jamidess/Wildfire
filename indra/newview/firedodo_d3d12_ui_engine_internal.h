// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

extern thread_local FiredodoRenderFramePacket* tActiveRenderFramePacket;

    struct UiEngineMemoryAccounting
    {
        U64 texCpuBytes = 0u;
        U64 texGpuPhysicalBytes = 0u;
        U64 rttGpuPhysicalBytes = 0u;
        U64 uploadHeapBytes = 0u;
        U32 texGpuCount = 0u;
        U32 rttGpuCount = 0u;
        U32 uploadBufCount = 0u;
    };

void releaseNativeD3D12UiEngineGpuResources() noexcept;
void clearNativeD3D12UiEngineCpuMaps() noexcept;
void retireNativeD3D12UiEngineCompletedResources(U64 completedFenceVal) noexcept;
void flushIdleNativeD3D12UiEnginePendingRetires() noexcept;
void rollbackUnsubmittedNativeD3D12UiEngineReplay() noexcept;
U32 replayNativeD3D12UiEngineCommandsLocked(
    FiredodoD3D12NativeCutoverState& st,
    ID3D12GraphicsCommandList* cmdList,
    U32 slot,
    U32 mainWidth,
    U32 mainHeight,
    DXGI_FORMAT mainRtvFormat,
    D3D12_CPU_DESCRIPTOR_HANDLE mainRtv,
    D3D12_CPU_DESCRIPTOR_HANDLE mainDsv,
    bool reverseZ,
    bool mainTargetIsPremultUiLayer = false,
    double* outMaintScanMs = nullptr) noexcept;
void commitNativeD3D12UiEngineSubmissionFence(U64 signalFenceVal) noexcept;
bool sealUiEngineFrameToSlotMainThread(
    FiredodoD3D12NativeCutoverState* optCutoverSt,
    FiredodoRenderFramePacket& pkt) noexcept;
UiEngineMemoryAccounting queryNativeD3D12UiEngineMemoryAccounting() noexcept;
void drainResidentWorldMediaPaints() noexcept;
bool firedodoIsResidentWorldMediaPending() noexcept;

namespace firedodo_d3d12_cutover
{
    struct GpuBcnMediaRefreshState
    {
        // One authorization per backing incarnation. Zero latest revokes it.
        std::atomic<U64> latestRevision{0u};
        std::atomic<U64> queuedRevision{0u};
        // Both fields are accessed under the world registry mutex.
        U64 submittedRevision = 0u;
        U64 submittedFence = 0u;
        U64 generation = 0u;
        U64 epoch = 0u;
        U32 slot = kDirectNativeWorldTexSlotCount;
        U32 width = 0u;
        U32 height = 0u;
        U32 mipCount = 0u;

        U32 extent() const noexcept { return std::max(width, height); }
    };

    std::recursive_mutex& firedodoUiCoreRenderFrameMutex() noexcept;
    bool firedodoUiCoreIsDirectNativeCmdListOpen() noexcept;
    bool firedodoUiCoreIsDeviceRemoved(ID3D12Device* device, ID3D12Fence* fence) noexcept;
    bool firedodoUiCoreDrainQueueLocked(FiredodoD3D12NativeCutoverState& st, const char* reason) noexcept;
    bool firedodoUiCoreWaitForFenceLocked(
        ID3D12Fence* fence,
        HANDLE eventHandle,
        U64 targetValue,
        const char* reason) noexcept;
    void firedodoUiCoreRetireDeferredResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 completedFence) noexcept;
    U64 firedodoUiCoreLoadWorldTexSlotGeneration(U32 slot) noexcept;
    bool firedodoUiCoreAllocateSlabTexture2D(
        ID3D12Device* dev,
        const D3D12_RESOURCE_DESC& td,
        D3D12_RESOURCE_STATES initialState,
        ID3D12Resource*& outRes,
        U64& outAllocBytes) noexcept;
    void firedodoUiCoreReapEmptyTextureSlabs(U32 keepWarmEmptySlabs) noexcept;
    void firedodoUiCoreLockWorldTexRegistry(FiredodoD3D12NativeCutoverState& st) noexcept;
    void firedodoUiCoreUnlockWorldTexRegistry(FiredodoD3D12NativeCutoverState& st) noexcept;
    bool firedodoUiCoreRequireWorldTextureFullChannelsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 wi) noexcept;
    void firedodoUiCoreRequireWorldBc5TrialColorLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 key) noexcept;
    bool firedodoUiCoreWorldMediaOwnsSlot(
        const FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept;
    U32 firedodoUiCoreActiveViewerFrameCount32() noexcept;
    U64 firedodoUiCoreActiveViewerFrameCount64() noexcept;
    D3D12_CPU_DESCRIPTOR_HANDLE firedodoUiCoreUnifiedSvCpuHandle(
        ID3D12DescriptorHeap* heap,
        U32 descSize,
        U32 slot,
        U32 base,
        U32 idx) noexcept;
    D3D12_GPU_DESCRIPTOR_HANDLE firedodoUiCoreUnifiedSvGpuHandle(
        ID3D12DescriptorHeap* heap,
        U32 descSize,
        U32 slot,
        U32 base,
        U32 idx) noexcept;
    void firedodoUiCoreSetReversePainterDemotions(U32 count, bool addToTotal) noexcept;
    void firedodoUiCoreSetRtt3DPreviewDraws(
        U32 replayed3D,
        U32 replayedSkinned,
        U32 replayedGltf) noexcept;
    void firedodoUiCoreMarkUiDepthClearedBeforeHud() noexcept;
    bool firedodoUiCoreIsGpuBcnMediaEnabled() noexcept;
    bool firedodoUiCoreIsGpuBcnMediaSourceShape(U32 width, U32 height) noexcept;
    bool firedodoUiCoreEncodeWorldMediaPayload(
        U64 key,
        U32 width,
        U32 height,
        const U8* rgba,
        EncodedWorldTexturePayload& outPayload) noexcept;
    bool firedodoUiCoreCommitWorldMediaPayloadLocked(
        FiredodoD3D12NativeCutoverState& st,
        EncodedWorldTexturePayload& payload,
        U32& outSrvSlot) noexcept;
    std::shared_ptr<GpuBcnMediaRefreshState> firedodoUiCoreBindInitialGpuBcnMediaJobLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 key,
        U32 slot,
        U64 revision,
        const std::vector<U8>& cpuBytes,
        std::size_t maxSlots) noexcept;
    std::shared_ptr<GpuBcnMediaRefreshState> firedodoUiCoreGetGpuBcnMediaOwnerLocked(
        const FiredodoD3D12NativeCutoverState& st,
        U64 key) noexcept;
    std::shared_ptr<void> firedodoUiCorePreClassifyGpuBcnMediaJob(
        U64 key,
        U32 width,
        U32 height,
        const U8* rgba) noexcept;
    bool firedodoUiCoreTryQueueGpuBcnMediaRefreshLocked(
        FiredodoD3D12NativeCutoverState& st,
        const std::shared_ptr<void>& preparedJob,
        const std::shared_ptr<GpuBcnMediaRefreshState>& owner,
        U64 key,
        U32 slot,
        U64 slotGeneration,
        U64 revision) noexcept;
} // namespace firedodo_d3d12_cutover
