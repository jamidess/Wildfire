// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rtx_shared_internal.h
 * @brief Shared bridge/DXR/DLSS state, TLS packet guards, deferred release ring, allocator ring, and barrier helpers (M5).
 */

#pragma once

#include "firedodo_render_bridge_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"
#include "firedodo_native_rtx_budget_probe.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <vector>

extern void firedodoPumpDirectNativeD3D12DeferredRetirements() noexcept;
extern HRESULT firedodoLoadOrCreateComputePso(
    ID3D12Device* dev,
    const wchar_t* name,
    const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
    ID3D12PipelineState** outPso) noexcept;
extern bool firedodoGetNativeD3D12ActiveRenderSize(
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight,
    std::uint32_t* outOutputWidth,
    std::uint32_t* outOutputHeight) noexcept;
extern bool firedodoQueryDirectNativeGBufferAndVelocityResources(
    ID3D12Resource** outDepthResource,
    ID3D12Resource** outMotionVectorsResource,
    ID3D12Resource** outNormalRoughnessResource,
    ID3D12Resource** outSkinnedDefaultVbResource,
    std::uint32_t* outSkinnedVertexCount,
    std::uint32_t* outWidth,
    std::uint32_t* outHeight,
    float* outMotionVecScaleX,
    float* outMotionVecScaleY,
    U64* outWorldSubmission,
    U64* outGuideSubmission) noexcept;
extern bool gDisplaySwapBuffers;
extern bool gHeadlessClient;
extern bool gNonInteractive;
extern bool gDisconnected;
extern bool firedodoIsRenderThreadEnabled() noexcept;
extern void firedodoFlushRenderThread() noexcept;
extern void firedodoShutdownRenderThread() noexcept;
extern FiredodoRenderSettingsSnapshot firedodoCaptureRenderSettingsSnapshotMainThread() noexcept;
extern bool firedodoDispatchRenderFrameViaRenderThread(
    const FiredodoRenderSettingsSnapshot& settings,
    const FiredodoCameraAndWindowSnapshot& cameraWin,
    void* bridgeContext,
    bool (*executeFn)(FiredodoRenderFramePacket&) noexcept) noexcept;

extern bool firedodoQueryDirectNativeDxrIndirectBounceEnabled() noexcept;
extern bool firedodoQueryDirectNativeDxrReflectionsEnabled() noexcept;
extern bool firedodoQueryDirectNativeDxrRestirDiEnabled() noexcept;
extern bool firedodoQueryDirectNativeDxrRestirGiEnabled() noexcept;
extern bool firedodoQueryDirectNativeDxrMultiBounceGiEnabled() noexcept;
extern bool firedodoQueryDirectNativeDxrOpacityMicromapsEnabled() noexcept;
extern void firedodoSetDxrOmmRuntimeTelemetry(bool sm69Active, bool ommEnabled, std::uint32_t ommBlasCount, std::uint64_t ommBytes, bool serSupported, bool serDispatchActive = false) noexcept;
extern void firedodoGetDxrOmmRuntimeTelemetry(bool* outSm69Active, bool* outOmmEnabled, std::uint32_t* outOmmBlasCount, std::uint64_t* outOmmBytes, bool* outSerSupported, bool* outSerDispatchActive = nullptr) noexcept;
extern std::uint32_t firedodoGetActiveDxrQualityTier() noexcept;
extern std::uint32_t firedodoGetActiveDxrSkinnedPartCap() noexcept;
extern void firedodoGetActiveDxrQualitySnapshot(
    std::uint32_t* outTier,
    std::uint32_t* outReason,
    std::uint32_t* outSkinnedCap,
    double* outEmaDxrMs,
    std::uint32_t* outAvatars) noexcept;
extern ID3D12Resource* firedodoGetLastDxrRestirDiResource() noexcept;
extern ID3D12Resource* firedodoGetLastDxrDiffuseGiResource() noexcept;
extern void firedodoSetCurrentFrameDlssRrEvalDecision(bool willEvaluate) noexcept;
extern bool firedodoQueryCurrentFrameDlssRrEvalDecision() noexcept;
extern void firedodoSetCurrentFrameSkipHandDenoiseForRr(bool skipHandDenoise) noexcept;
extern bool firedodoQueryCurrentFrameSkipHandDenoiseForRr() noexcept;
extern void firedodoSetCurrentFrameRestirTemporalDenoiseActive(bool active) noexcept;
extern bool firedodoQueryCurrentFrameRestirTemporalDenoiseActive() noexcept;
extern void firedodoSetCurrentFramePtReplaceIndirectActive(bool active) noexcept;
extern bool firedodoQueryCurrentFramePtReplaceIndirectActive() noexcept;
extern void firedodoSetCurrentFrameIndirectSplitValid(bool active) noexcept;
extern bool firedodoQueryCurrentFrameIndirectSplitValid() noexcept;
extern void firedodoSetCurrentFrameWaterRtHalfValid(bool active) noexcept;
extern bool firedodoQueryCurrentFrameWaterRtHalfValid() noexcept;
extern bool firedodoIsDxrRestirDiReadyForFrame(std::uint32_t renderWidth, std::uint32_t renderHeight) noexcept;
extern bool firedodoWasLastDxrRestirGiDispatched() noexcept;
extern void firedodoResetDxrRestirHistoryForSnapshot() noexcept;
extern void firedodoPublishDxrActivePunctualLightCount(std::uint32_t activeCount) noexcept;
extern std::uint32_t firedodoQueryDxrActivePunctualLightCount() noexcept;
extern void firedodoPublishDxrLightSlotSpan(std::uint32_t slotSpan) noexcept;
extern std::uint32_t firedodoQueryDxrLightSlotSpan() noexcept;
extern void firedodoPublishDxrOmmCoverageCounts(std::uint32_t hasOmm, std::uint32_t eligible) noexcept;
extern void firedodoQueryDxrOmmCoverageCounts(std::uint32_t* outHasOmm, std::uint32_t* outEligible) noexcept;
extern std::uint64_t firedodoQueryWorldTexHeapSlotOmmVersion(std::uint32_t srvSlot) noexcept;
extern void firedodoQueryDirectNativeDxrSunRadianceRgb(float outRgb[3]) noexcept;
extern float firedodoQueryDirectNativeDxrProbeAmbScale() noexcept;
extern void firedodoQueryDirectNativeDxrSkinLook(float outSkinLook[4]) noexcept;
extern std::uint32_t firedodoQueryDirectNativeDxrLookFlagsBits() noexcept;
extern void firedodoQueryDirectNativeDxrHitLight(float outHitLight[4]) noexcept;
extern void firedodoQueryDirectNativeDxrSkyAmbient(float outSkyAmbAndMode[4], float outSkyTintAndValid[4]) noexcept;
extern void firedodoQueryDirectNativeDxrSkyDome(
    float outZenithAndOvercast[4],
    float outHorizonAndHaze[4],
    float outCloudColorAndCov[4],
    float outOvercastDaylightAndScale[4],
    float outCloudScrollScaleAndSunUp[4]) noexcept;
extern void firedodoQueryDirectNativeDxrWaterParams(float outWaterParams[4], float outWaterFogColor[4]) noexcept;
extern U32 firedodoQueryDirectNativeDxrDrawTexMatrixCount() noexcept;

namespace firedodo_streamline
{
    extern bool applyReflexModeWithFrameLimit(int mode, std::uint32_t frameLimitUs) noexcept;
    extern bool isDlssSrInRetryCooldown() noexcept;
    extern bool isDlssRrInRetryCooldown() noexcept;
    extern bool hasDlssRrPendingRetryReady() noexcept;
    extern bool isDlssRrPermanentlyFailed() noexcept;
    extern void resetDlssSrFault() noexcept;
    extern void resetDlssRrFault() noexcept;
}
namespace firedodo_d3d12_rtx
{
    bool shouldRecoverDlssFaultOnEnable(bool dlssEnabledNow, bool hasActiveFault, bool deviceHealthy) noexcept;
}
extern bool firedodoIsStagedDlssRrRuntimeAvailable() noexcept;
extern bool firedodoQueryDirectNativeRrGuideResourcesV1(
    ID3D12Resource** outDiffuse,
    ID3D12Resource** outSpecular,
    ID3D12Resource** outNormals,
    std::uint32_t* outRenderW,
    std::uint32_t* outRenderH,
    ID3D12Resource** outHitDistance = nullptr) noexcept;
extern bool firedodoQueryDirectNativeDxrSkinnedPartsV1(
    ID3D12CommandQueue* consumerQueue,
    std::vector<FiredodoDxrStaticPartV1>* outParts,
    std::vector<std::uint64_t>* outSliceKeys,
    std::vector<std::uint64_t>* outPoseHashes,
    uint64_t* outSceneSerial,
    uint64_t* outWorldFence,
    ID3D12Resource** outSkinnedVbResource,
    ID3D12Resource** outRiggedIbResource,
    std::vector<FiredodoGpuInstanceMetaV1>* outProxySubMeta = nullptr,
    std::vector<std::array<float, 4>>* outProxySubExtras = nullptr,
    ID3D12Resource** outDynamicVbResource = nullptr,
    ID3D12Resource** outDynamicIbResource = nullptr) noexcept;
extern bool firedodoQueryDirectNativeDxrStaticSnapshotMetaV1(
    ID3D12CommandQueue* consumerQueue,
    std::uint64_t* outSnapshotEpoch,
    std::size_t* outPartCount,
    std::uint64_t* outSceneSerial,
    std::uint64_t* outWorldFence,
    ID3D12Resource** outStaticVbResource,
    ID3D12Resource** outStaticIbResource) noexcept;
extern std::uint64_t firedodoQueryDirectNativeStaticArenaGeneration() noexcept;
extern std::uint64_t firedodoQueryDirectNativeStaticArenaRecycleEpoch() noexcept;

void firedodoSetAsyncDxrDeferWaitForDirectOverlap(bool defer) noexcept;
bool firedodoHasPendingAsyncDxrCompute() noexcept;
bool firedodoFinishPendingAsyncDxrComputeOnDirectQueue() noexcept;
void firedodoDiscardPendingAsyncDxrComputeOnDeviceLost() noexcept;
std::uint32_t firedodoQueryLastDxrBlasCompactedCount() noexcept;
std::uint64_t firedodoQueryDxrGpuVramBytes() noexcept;
std::uint64_t firedodoQueryBridgeDeferredReleaseBytes() noexcept;
std::uint64_t firedodoQueryDxrReservedVramForResumeBytes() noexcept;
bool firedodoIsUrgentSlabReclaimRequested() noexcept;
std::uint32_t firedodoQueryDxrResumeWarmupStage() noexcept;
void firedodoSetDxrTeleportBlasBurstActive(bool active) noexcept;
bool firedodoQueryDxrTeleportBlasBurstActive() noexcept;

namespace firedodo_dxr_blas_budget
{
    struct ColdStaticBlasBudget
    {
        std::uint32_t maxBuilds = 32u;
        std::uint32_t maxNearBuilds = 48u;
        std::uint32_t maxTris = 220000u;
        std::uint32_t maxNearTris = 320000u;
        std::int64_t  budgetUs = 2200;
        std::int64_t  nearBudgetUs = 3200;
    };

    inline constexpr ColdStaticBlasBudget computeColdStaticBlasBudget(
        std::uint32_t resumeWarmupStage,
        bool isBlasCamMoving,
        bool teleportBurstActive,
        bool vramSoftPressure) noexcept
    {
        // Priority 1: Post-VRAM-pause recovery throttling (NEVER overridden by teleport burst).
        if (resumeWarmupStage >= 3u)
        {
            return { 8u, 12u, 60000u, 100000u, 1000, 1500 };
        }
        if (resumeWarmupStage >= 1u)
        {
            return {
                16u,
                24u,
                isBlasCamMoving ? 100000u : 220000u,
                isBlasCamMoving ? 180000u : 320000u,
                isBlasCamMoving ? 1200 : 2200,
                isBlasCamMoving ? 2200 : 3200
            };
        }
        // Priority 2: Short post-teleport arrival burst when VRAM is healthy (PT Phase 3.3).
        if (teleportBurstActive && !vramSoftPressure)
        {
            return { 128u, 192u, 320000u, 480000u, 3200, 4500 };
        }
        // Priority 3: Normal steady-state walking/flying vs stationary stutter guards.
        if (isBlasCamMoving)
        {
            return { 16u, 24u, 100000u, 180000u, 1200, 2200 };
        }
        return { 32u, 48u, 220000u, 320000u, 2200, 3200 };
    }
} // namespace firedodo_dxr_blas_budget
std::uint64_t firedodoEstimateDxrDenoiseTargetBytes(
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    bool restirEnabled) noexcept;
extern std::uint64_t firedodoQueryWorldSlabSlackBytes() noexcept;
std::uint64_t firedodoQueryNgxDlssGpuVramBytes() noexcept;
std::uint64_t firedodoQuerySwapChainGpuVramBytes() noexcept;
bool firedodoIsNativeRtxBudgetSuppressed() noexcept;
bool firedodoIsNativePtVramSoftPressure() noexcept;
extern std::int32_t firedodoGetActiveDxrQualityUserMode() noexcept;

namespace firedodo_d3d12_rtx
{
    extern thread_local const FiredodoRenderFramePacket* tActiveBridgeRenderPacket;
    extern thread_local const FiredodoRenderFramePacket* tActiveWorkerPresentPkt;

struct ScopedBridgeRenderPacketGuard
{
    const FiredodoRenderFramePacket* prev = nullptr;
    explicit ScopedBridgeRenderPacketGuard(const FiredodoRenderFramePacket* next) noexcept
        : prev(tActiveBridgeRenderPacket)
    {
        tActiveBridgeRenderPacket = next;
    }
    ~ScopedBridgeRenderPacketGuard() noexcept
    {
        tActiveBridgeRenderPacket = prev;
    }
};

    extern std::atomic<bool> sNativeRtxBudgetSuppressedFlag;
    extern std::atomic<bool> sNativePtVramSoftPressureFlag;

    firedodo_gpu::NativeRtxBudgetProbe* currentNativeRtxBudgetProbe() noexcept;

    extern HANDLE sSwapChainFrameLatencyWaitableObject;
    extern bool sSwapChainLatencyTicketAcquired;
    extern U64 sWaitedSwapChainTicketFrame;

    void closeSwapChainFrameLatencyWaitableObject() noexcept;
    void waitForSwapChainFrameLatencyTicket(
        bool swapChainActive,
        void* swapChainPtr,
        U32 swapChainWidth,
        U32 swapChainHeight,
        U64 frameId,
        bool skipIfAlreadyWaitedThisFrame,
        const FiredodoRenderFramePacket* activePacket = nullptr) noexcept;

struct AsyncDxrComputeState
{
    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* allocators[3] = { nullptr, nullptr, nullptr };
    ID3D12GraphicsCommandList4* cmdList4 = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = nullptr;
    UINT64 fenceValue = 0u;
    UINT64 slotFenceValues[3] = { 0u, 0u, 0u };
    ID3D12Device5* boundDevice = nullptr;
    bool initFailed = false;
    bool cmdListOpen = false;

    bool ensureReady(ID3D12Device5* dev5, U32 slot) noexcept
    {
        if (!dev5 || slot >= 3u)
        {
            return false;
        }
        if (boundDevice && boundDevice != dev5)
        {
            drainAndRelease(true);
        }
        if (initFailed)
        {
            return false;
        }
        if (!queue)
        {
            D3D12_COMMAND_QUEUE_DESC qDesc = {};
            qDesc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
            qDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
            qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
            qDesc.NodeMask = 0u;
            if (FAILED(dev5->CreateCommandQueue(
                    &qDesc, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&queue))) ||
                !queue)
            {
                drainAndRelease(false);
                initFailed = true;
                return false;
            }
            (void)queue->SetName(L"Firedodo_DxrAsyncComputeQueue");
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!allocators[i])
            {
                if (FAILED(dev5->CreateCommandAllocator(
                        D3D12_COMMAND_LIST_TYPE_COMPUTE,
                        __uuidof(ID3D12CommandAllocator),
                        reinterpret_cast<void**>(&allocators[i]))) ||
                    !allocators[i])
                {
                    drainAndRelease(false);
                    initFailed = true;
                    return false;
                }
            }
        }
        if (!cmdList4)
        {
            if (FAILED(dev5->CreateCommandList(
                    0u, D3D12_COMMAND_LIST_TYPE_COMPUTE, allocators[0], nullptr,
                    __uuidof(ID3D12GraphicsCommandList4), reinterpret_cast<void**>(&cmdList4))) ||
                !cmdList4)
            {
                drainAndRelease(false);
                initFailed = true;
                return false;
            }
            (void)cmdList4->Close();
            cmdListOpen = false;
        }
        if (!fence)
        {
            if (FAILED(dev5->CreateFence(
                    0u, D3D12_FENCE_FLAG_NONE,
                    __uuidof(ID3D12Fence), reinterpret_cast<void**>(&fence))) ||
                !fence)
            {
                drainAndRelease(false);
                initFailed = true;
                return false;
            }
            (void)fence->SetName(L"Firedodo_DxrAsyncComputeFence");
            fenceValue = 0u;
        }
        if (!fenceEvent)
        {
            fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!fenceEvent)
            {
                drainAndRelease(false);
                initFailed = true;
                return false;
            }
        }
        if (cmdListOpen)
        {
            (void)cmdList4->Close();
            cmdListOpen = false;
        }
        const UINT64 slotFence = slotFenceValues[slot];
        if (slotFence > 0u)
        {
            const UINT64 completed = fence->GetCompletedValue();
            if (completed == UINT64_MAX)
            {
                return false;
            }
            if (completed < slotFence)
            {
                if (FAILED(fence->SetEventOnCompletion(slotFence, fenceEvent)))
                {
                    return false;
                }
                WaitForSingleObject(fenceEvent, 5000u);
                const UINT64 afterWait = fence->GetCompletedValue();
                if (afterWait == UINT64_MAX || afterWait < slotFence)
                {
                    return false;
                }
            }
        }
        if (FAILED(allocators[slot]->Reset()))
        {
            return false;
        }
        boundDevice = dev5;
        return true;
    }

    void drainAndRelease(bool syncDrain) noexcept
    {
        if (cmdList4 && cmdListOpen)
        {
            (void)cmdList4->Close();
            cmdListOpen = false;
        }
        if (syncDrain && queue && fence && fenceEvent)
        {
            U64 tmpFence = static_cast<U64>(fenceValue);
            (void)firedodo_d3d12_cutover::drainNativeD3D12Queue(
                boundDevice,
                queue,
                fence,
                fenceEvent,
                tmpFence,
                "async-dxr-compute-drain",
                true);
            fenceValue = static_cast<UINT64>(tmpFence);
        }
        if (cmdList4)
        {
            cmdList4->Release();
            cmdList4 = nullptr;
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            slotFenceValues[i] = 0u;
            if (allocators[i])
            {
                allocators[i]->Release();
                allocators[i] = nullptr;
            }
        }
        if (queue)
        {
            queue->Release();
            queue = nullptr;
        }
        if (fence)
        {
            fence->Release();
            fence = nullptr;
        }
        if (fenceEvent)
        {
            CloseHandle(fenceEvent);
            fenceEvent = nullptr;
        }
        fenceValue = 0u;
        boundDevice = nullptr;
        initFailed = false;
        cmdListOpen = false;
    }
};

    extern AsyncDxrComputeState sAsyncDxrCompute;

    bool waitBridgeD3D12QueueForRelease(
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        const char* reason) noexcept;

    std::uint64_t estimateD3D12FormatBytesPerPixel(DXGI_FORMAT fmt) noexcept;
    std::uint64_t estimateD3D12ResourceBytes(ID3D12Resource* res, std::uint64_t fallbackBytes) noexcept;

struct BridgeDeferredReleaseEntry
{
    IUnknown* obj = nullptr;
    U64 mainFence = 0u;
    U64 presentFence = 0u;
    U64 asyncDxrFence = 0u;
    std::uint64_t estimatedBytes = 0u;
};

    extern bool sForceBridgeSyncDrain;

struct ScopedForceBridgeSyncDrain
{
    bool prev = false;
    explicit ScopedForceBridgeSyncDrain(bool enable = true) noexcept
        : prev(sForceBridgeSyncDrain)
    {
        if (enable)
        {
            sForceBridgeSyncDrain = true;
        }
    }
    ~ScopedForceBridgeSyncDrain() noexcept
    {
        sForceBridgeSyncDrain = prev;
    }
};

    void pumpBridgeDeferredReleases(void* mainFencePtr, void* presentFencePtr) noexcept;
    void flushBridgeDeferredReleasesAssumedDrained() noexcept;
    bool enqueueBridgeDeferredRelease(
        IUnknown* obj,
        std::uint64_t estimatedBytes,
        void* devicePtr,
        void* mainFencePtr,
        U64 mainFenceValue,
        U64 presentFenceValue) noexcept;
    bool deferReleaseD3D12ObjectWithTelemetry(IUnknown* obj, std::uint64_t estimatedBytes) noexcept;
    bool retireD3D12ResourceFenceDeferredOrDrain(
        ID3D12Resource*& ioRes,
        std::uint64_t estimatedBytes,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        const char* reason) noexcept;
    bool retireVoidD3D12ResourceFenceDeferredOrDrain(
        void*& ioResPtr,
        std::uint64_t estimatedBytes,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        const char* reason) noexcept;
    void flushDeferredNgxFeatureReleasesAssumedDrained() noexcept;
    bool retireNgxFeatureVoidFenceDeferredOrDrain(
        void*& ioFeatureHandle,
        PFN_NVSDK_NGX_D3D12_ReleaseFeature releaseFn,
        std::uint64_t estimatedBytes,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        const char* reason,
        bool* outCleanupFailed = nullptr) noexcept;
    template <typename THandlePtr>
    inline bool retireNgxFeatureFenceDeferredOrDrain(
        THandlePtr& ioFeatureHandle,
        PFN_NVSDK_NGX_D3D12_ReleaseFeature releaseFn,
        std::uint64_t estimatedBytes,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        const char* reason,
        bool* outCleanupFailed = nullptr) noexcept
    {
        void* raw = reinterpret_cast<void*>(ioFeatureHandle);
        const bool ok = retireNgxFeatureVoidFenceDeferredOrDrain(
            raw, releaseFn, estimatedBytes,
            devicePtr, queuePtr,
            mainFencePtr, mainFenceEvent, mainFenceValue,
            presentFencePtr, presentFenceEvent, presentFenceValue,
            presentCount, reason, outCleanupFailed);
        ioFeatureHandle = reinterpret_cast<THandlePtr>(raw);
        return ok;
    }

struct RtxPresentFrameAllocatorState
{
    bool scopeActive = false;
    ID3D12CommandAllocator* reusableClosedAlloc = nullptr;
    bool usedAux = false;
    S32 slotIdx = 0;
};

    extern RtxPresentFrameAllocatorState sRtxPresentFrameAlloc;

struct ScopedRtxPresentFrameAllocator
{
    ScopedRtxPresentFrameAllocator() noexcept
    {
        sRtxPresentFrameAlloc.scopeActive = true;
        sRtxPresentFrameAlloc.reusableClosedAlloc = nullptr;
        sRtxPresentFrameAlloc.usedAux = false;
        sRtxPresentFrameAlloc.slotIdx = 0;
    }
    ~ScopedRtxPresentFrameAllocator() noexcept
    {
        sRtxPresentFrameAlloc = RtxPresentFrameAllocatorState{};
    }
};

    extern bool sDxrAuxAllocatorBloated[kD3D12AuxAllocatorRingSize];

    bool hasAnyBloatedDxrAuxAllocator() noexcept;
    void shrinkRetiredBloatedDxrAuxAllocators(void* devicePtr, void* fencePtr) noexcept;
    ID3D12CommandAllocator* acquireRtxPresentFrameCommandAllocator(
        void* allocators[3],
        S32& frameSlot,
        void* fencePtr,
        void* fenceEvent,
        bool& outUsedAux,
        S32& outSlotIdx,
        bool& outReusedExisting,
        const firedodo_d3d12_cutover::NativeSceneCpuProbe* cpuProbe = nullptr) noexcept;
    void publishClosedRtxPresentFrameCommandAllocator(
        ID3D12CommandAllocator* alloc,
        bool usedAux,
        S32 slotIdx) noexcept;
    bool recordRtxPresentFrameCommandAllocatorFence(
        bool usedAux,
        S32 slotIdx,
        void* queuePtr,
        void* fencePtr,
        U64& fenceValue) noexcept;

constexpr D3D12_RESOURCE_STATES kNativeCutoverDepthSteadyState =
    D3D12_RESOURCE_STATE_DEPTH_WRITE;
constexpr D3D12_RESOURCE_STATES kNativeCutoverSrvSteadyState =
    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr UINT64 kNativeSkinnedVertexStrideBytes = 36ULL;
constexpr UINT64 kNativeStaticSceneVertexStrideBytes = 36ULL;

struct NativeCutoverGBufferAndVelocitySnapshot
{
    ID3D12Resource* depthRes = nullptr;
    ID3D12Resource* motionVectorsRes = nullptr;
    ID3D12Resource* normalRoughnessRes = nullptr;
    ID3D12Resource* skinnedVbRes = nullptr;
    std::uint32_t skinnedVertexCount = 0u;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    float mvScaleX = 1.0f;
    float mvScaleY = 1.0f;
    U64 worldSubmission = 0u;
    U64 guideSubmission = 0u;
    bool valid = false;
};

    NativeCutoverGBufferAndVelocitySnapshot queryActiveNativeCutoverGBufferAndVelocity() noexcept;
    void appendUniqueTransitionBarrier(
        D3D12_RESOURCE_BARRIER* barriers,
        UINT& count,
        UINT capacity,
        ID3D12Resource* resource,
        D3D12_RESOURCE_STATES stateBefore,
        D3D12_RESOURCE_STATES stateAfter) noexcept;
    void emitReverseTransitionBarriers(
        ID3D12GraphicsCommandList* cmdList,
        const D3D12_RESOURCE_BARRIER* preBarriers,
        UINT count) noexcept;

struct NativeRtxBudgetHysteresisState
{
    std::chrono::steady_clock::time_point suppressedAt{};
    std::chrono::steady_clock::time_point lastEnteredAt{};
    std::chrono::steady_clock::time_point healthyHeadroomSince{};
    std::chrono::steady_clock::time_point userEnableGraceUntil{};
    std::chrono::steady_clock::time_point focusRestoreGraceUntil{};
    std::chrono::steady_clock::time_point backgroundFocusVramPauseHoldUntil{};
    std::atomic<UINT64> retiredCacheBytes{0u};
    std::atomic<UINT64> peakDxrFootprintBytes{0u};
    std::atomic<UINT64> reservedVramForResumeBytes{0u};
    std::atomic<U32> resumeWarmupFramesRemaining{0u};
    U32 suppressedFrames = 0u;
    U32 recentFlapCount = 0u;
    U32 prePauseSlabReclaimFrames = 0u;
    bool holdCooldownActive = false;
    bool lastUserDxrEnabled = false;
    bool wasUnfocusedLastFrame = false;
    bool backgroundFocusVramPaused = false;
    std::atomic<bool> cachesRetiredInEpisode{false};
    std::atomic<bool> urgentSlabReclaimRequested{false};

    void recordRetiredBytes(UINT64 bytes) noexcept
    {
        UINT64 prev = retiredCacheBytes.load(std::memory_order_relaxed);
        while (bytes > prev &&
               !retiredCacheBytes.compare_exchange_weak(
                   prev, bytes, std::memory_order_acq_rel, std::memory_order_relaxed))
        {
        }
        cachesRetiredInEpisode.store(true, std::memory_order_release);
    }

    void recordPeakFootprint(UINT64 bytes) noexcept
    {
        UINT64 prev = peakDxrFootprintBytes.load(std::memory_order_relaxed);
        while (bytes > prev &&
               !peakDxrFootprintBytes.compare_exchange_weak(
                   prev, bytes, std::memory_order_acq_rel, std::memory_order_relaxed))
        {
        }
    }

    void reset() noexcept
    {
        suppressedAt = {};
        lastEnteredAt = {};
        healthyHeadroomSince = {};
        userEnableGraceUntil = {};
        focusRestoreGraceUntil = {};
        backgroundFocusVramPauseHoldUntil = {};
        retiredCacheBytes.store(0u, std::memory_order_relaxed);
        peakDxrFootprintBytes.store(0u, std::memory_order_relaxed);
        reservedVramForResumeBytes.store(0u, std::memory_order_relaxed);
        resumeWarmupFramesRemaining.store(0u, std::memory_order_relaxed);
        suppressedFrames = 0u;
        recentFlapCount = 0u;
        prePauseSlabReclaimFrames = 0u;
        holdCooldownActive = false;
        lastUserDxrEnabled = false;
        wasUnfocusedLastFrame = false;
        backgroundFocusVramPaused = false;
        cachesRetiredInEpisode.store(false, std::memory_order_release);
        urgentSlabReclaimRequested.store(false, std::memory_order_release);
    }
};

    extern NativeRtxBudgetHysteresisState sNativeRtxBudgetHysteresis;
    extern std::atomic<bool> sAllowDxrCacheRetireWhileSuppressed;
    void resetNativeRtxBudgetHysteresis() noexcept;
} // namespace firedodo_d3d12_rtx

extern ID3D12Resource* firedodoGetPrevFrameDxrShadowMaskResource() noexcept;
extern void firedodoInvalidatePrevFrameDxrShadowMaskResource() noexcept;
extern void firedodoPublishPrevFrameDxrShadowMaskResource(ID3D12Resource* mask) noexcept;
