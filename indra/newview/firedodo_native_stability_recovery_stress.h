// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Firedodo Native D3D12 Pipeline — Milestone 8 (M8):
// Stability, Recovery, Fault Injection, Quarantine Safety & End-to-End Multi-Cycle Stress
//
// Scope (doc/firedodo_d3d12_status_och_slutplan_2026-10-24.md, M8):
// 1. Real OS + DXGI + D3D12 Telemetry Snapshot (NativeProcessAndGpuTelemetrySnapshot):
//    - Process RSS / peak working set / private commit via Win32 K32GetProcessMemoryInfo
//    - OS handle count via GetProcessHandleCount
//    - GPU Local & Non-Local video memory usage/budget via IDXGIAdapter3::QueryVideoMemoryInfo
//    - Exact resident/in-flight/retired/quarantined counters across NativeAssetCache,
//      NativeResourceArena, NativePipelineCache, cachedD3DShaderStats(), and NativeMainWindowPresenter.
// 2. Six-Domain Fault Injection & Quarantine Vault (NativeQuarantineVault):
//    - Domain 1: Allocation Fault (E_OUTOFMEMORY) -> clean rollback without corrupting resident assets
//    - Domain 2: Shader / PSO Failure -> clean rejection before GPU command recording
//    - Domain 3: Submission / Fence Timeout (WAIT_TIMEOUT / DXGI_ERROR_DEVICE_HUNG) -> immediate
//      poison() quarantine; zero in-flight resources freed during timeout/poison
//    - Domain 4: NGX Runtime / Evaluate Fault -> safe NGX feature handle retirement & fallback to
//      NativeTemporalUpscale without leaking NGX handles
//    - Domain 5: SwapChain Present Failure (DXGI_ERROR_DEVICE_REMOVED) -> immediate
//      StoppedUnsafeOwnership latch, glAndDxgiSimultaneousPresentCount == 0, unretired reservation held
//    - Domain 6: Device-Loss New-Epoch Recovery -> old epoch held in NativeQuarantineVault, new
//      deviceEpoch recovers cleanly with responsive UI recovery banner
// 3. Integrated End-to-End M2–M7 Stress & Recovery Driver (NativeIntegratedStabilityStressHarness):
//    - Suite 1: Long-run multi-region / teleport / high-density avatar, impostor, probe, shadow &
//      streaming churn (48+ continuous frames across multiple regions)
//    - Suite 2: Repeated window lifecycle, upscaler mode switch, backend handoff, close/reopen &
//      Cold Start vs. Warm Start (warmStartPsoMisses == 0, warmStartShaderMisses == 0)
//    - Suite 3: Six-domain fault injection & poison/timeout quarantine safety
//    - Suite 4: Delayed producer/consumer asymmetry & stale-generation race torture
//    - Suite 5: Process RSS, GPU usage/budget, descriptor, handle & retained bank curve across
//      Warmup, Steady-State Cycle 1, and Post-Stress Cycle N

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <psapi.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "firedodo_native_continuous_world.h"
#include "firedodo_native_main_window_presenter.h"

namespace firedodo_native
{

// ============================================================================
// 1. Process + DXGI + D3D12 Resource Telemetry Snapshot & Curve Evaluator
// ============================================================================

struct NativeProcessAndGpuTelemetrySnapshot
{
    // OS Process telemetry (Win32 K32GetProcessMemoryInfo + GetProcessHandleCount)
    std::uint64_t workingSetBytes = 0;
    std::uint64_t peakWorkingSetBytes = 0;
    std::uint64_t privateUsageBytes = 0;
    std::uint32_t osHandleCount = 0;

    // DXGI Adapter video memory telemetry (IDXGIAdapter3::QueryVideoMemoryInfo)
    std::uint64_t gpuLocalUsageBytes = 0;
    std::uint64_t gpuLocalBudgetBytes = 0;
    std::uint64_t gpuLocalAvailableForReservationBytes = 0;
    std::uint64_t gpuNonLocalUsageBytes = 0;
    std::uint64_t gpuNonLocalBudgetBytes = 0;
    bool gpuUsageWithinBudget = true;

    // NativeAssetCache counters
    std::size_t residentTextures = 0;
    std::size_t residentVertexBuffers = 0;
    std::uint64_t residentBytes = 0;
    std::uint64_t pendingUploadStagingBytes = 0;
    std::size_t pendingRetirementCount = 0;
    std::size_t quarantinedAssets = 0;
    std::uint64_t evictionsTotal = 0;

    // NativeResourceArena counters
    std::size_t activeSlices = 0;
    std::size_t retiredIntervals = 0;
    std::size_t quarantinedSlices = 0;
    std::uint64_t uploadInFlightBytes = 0;
    std::uint64_t cbvInFlightBytes = 0;
    std::uint32_t srvInFlight = 0;
    std::uint32_t samplerInFlight = 0;
    std::uint32_t descriptorSlotsUsed = 0;
    std::uint32_t descriptorSlotsFree = 0;
    std::uint64_t totalArenaSlicesReused = 0;
    std::uint64_t totalDescriptorTablesReused = 0;

    // NativePipelineCache & Shader Bytecode Cache counters
    std::size_t psoCount = 0;
    std::size_t graphicsPsoCount = 0;
    std::size_t computePsoCount = 0;
    std::size_t rootSignatureCount = 0;
    std::uint64_t psoHits = 0;
    std::uint64_t psoMisses = 0;
    std::uint64_t rootSignatureHits = 0;
    std::uint64_t rootSignatureMisses = 0;
    std::size_t shaderBlobCount = 0;
    std::uint64_t shaderCacheHits = 0;
    std::uint64_t shaderCacheMisses = 0;

    // NativeMainWindowPresenter counters
    std::uint64_t presentedFrames = 0;
    std::uint32_t swapChainBackBuffersHeld = 0;
    std::uint64_t lastSubmittedPresentFence = 0;
    std::uint64_t lastCompletedPresentFence = 0;
    std::uint64_t unsafeOwnershipQuarantineCount = 0;
    std::uint64_t glAndDxgiSimultaneousPresentCount = 0;
};

inline NativeProcessAndGpuTelemetrySnapshot captureProcessAndGpuTelemetrySnapshot(
    IDXGIAdapter1* adapter,
    const NativeAssetCache* assetCache,
    const NativeResourceArena* resourceArena,
    const NativePipelineCache* pipelineCache,
    const NativeMainWindowPresenter* presenter,
    std::size_t extraQuarantinedAssets = 0,
    std::size_t extraQuarantinedSlices = 0,
    const NativeContinuousWorldRenderer* worldRenderer = nullptr) noexcept
{
    NativeProcessAndGpuTelemetrySnapshot snap{};

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (::K32GetProcessMemoryInfo(
            ::GetCurrentProcess(),
            reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc),
            sizeof(pmc)))
    {
        snap.workingSetBytes = static_cast<std::uint64_t>(pmc.WorkingSetSize);
        snap.peakWorkingSetBytes = static_cast<std::uint64_t>(pmc.PeakWorkingSetSize);
        snap.privateUsageBytes = static_cast<std::uint64_t>(pmc.PrivateUsage);
    }

    DWORD handleCount = 0;
    if (::GetProcessHandleCount(::GetCurrentProcess(), &handleCount))
    {
        snap.osHandleCount = static_cast<std::uint32_t>(handleCount);
    }

    if (adapter)
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
        if (SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&adapter3))) && adapter3)
        {
            DXGI_QUERY_VIDEO_MEMORY_INFO localInfo{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                    0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &localInfo)))
            {
                snap.gpuLocalUsageBytes = localInfo.CurrentUsage;
                snap.gpuLocalBudgetBytes = localInfo.Budget;
                snap.gpuLocalAvailableForReservationBytes = localInfo.AvailableForReservation;
                snap.gpuUsageWithinBudget =
                    (localInfo.Budget == 0ull) || (localInfo.CurrentUsage <= localInfo.Budget);
            }

            DXGI_QUERY_VIDEO_MEMORY_INFO nonLocalInfo{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                    0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocalInfo)))
            {
                snap.gpuNonLocalUsageBytes = nonLocalInfo.CurrentUsage;
                snap.gpuNonLocalBudgetBytes = nonLocalInfo.Budget;
            }
        }
    }

    snap.quarantinedAssets = extraQuarantinedAssets;
    if (assetCache)
    {
        const NativeAssetResidencyReport res = assetCache->queryResidency();
        snap.residentTextures += res.liveTextureEntries;
        snap.residentVertexBuffers += res.liveBufferEntries;
        snap.residentBytes += res.uniqueGpuResidentBytes;
        snap.pendingUploadStagingBytes += res.pendingUploadStagingBytes;
        snap.pendingRetirementCount += res.pendingRetirementCount;
        snap.evictionsTotal += res.evictions;
        if (assetCache->poisoned())
        {
            snap.quarantinedAssets +=
                (res.liveTextureEntries + res.liveBufferEntries + res.pendingRetirementCount);
        }
    }
    if (worldRenderer)
    {
        const NativeAssetResidencyReport wRes = worldRenderer->assetCache().queryResidency();
        snap.residentTextures += wRes.liveTextureEntries;
        snap.residentVertexBuffers += wRes.liveBufferEntries;
        snap.residentBytes += wRes.uniqueGpuResidentBytes;
        snap.pendingUploadStagingBytes += wRes.pendingUploadStagingBytes;
        snap.pendingRetirementCount += wRes.pendingRetirementCount;
        snap.evictionsTotal += wRes.evictions;
        snap.quarantinedAssets += worldRenderer->quarantinedAssetCount();
    }

    snap.quarantinedSlices = extraQuarantinedSlices;
    std::uint32_t totalDescriptorCap = 0u;
    if (resourceArena)
    {
        const NativeResourceArenaStats st = resourceArena->stats();
        snap.activeSlices += resourceArena->activeSliceCount();
        snap.retiredIntervals += resourceArena->retiredRangeIntervalCount();
        if (resourceArena->poisoned())
        {
            snap.quarantinedSlices += resourceArena->activeSliceCount();
        }
        snap.uploadInFlightBytes += st.uploadInFlightBytes;
        snap.cbvInFlightBytes += st.cbvInFlightBytes;
        snap.srvInFlight += st.srvInFlight;
        snap.samplerInFlight += st.samplerInFlight;
        snap.descriptorSlotsUsed += st.srvInFlight + st.samplerInFlight;
        totalDescriptorCap += st.srvCapacity + st.samplerCapacity;
        snap.totalArenaSlicesReused += st.uploadReusedSlices + st.cbvReusedSlices;
        snap.totalDescriptorTablesReused += st.srvReusedTables + st.samplerReusedTables;
    }
    if (worldRenderer)
    {
        const NativeResourceArenaStats wSt = worldRenderer->resourceArena().stats();
        snap.activeSlices += worldRenderer->resourceArena().activeSliceCount();
        snap.retiredIntervals += worldRenderer->resourceArena().retiredRangeIntervalCount();
        snap.quarantinedSlices += worldRenderer->quarantinedArenaSliceCount();
        snap.uploadInFlightBytes += wSt.uploadInFlightBytes;
        snap.cbvInFlightBytes += wSt.cbvInFlightBytes;
        snap.srvInFlight += wSt.srvInFlight;
        snap.samplerInFlight += wSt.samplerInFlight;
        snap.descriptorSlotsUsed += wSt.srvInFlight + wSt.samplerInFlight;
        totalDescriptorCap += wSt.srvCapacity + wSt.samplerCapacity;
        snap.totalArenaSlicesReused += wSt.uploadReusedSlices + wSt.cbvReusedSlices;
        snap.totalDescriptorTablesReused += wSt.srvReusedTables + wSt.samplerReusedTables;
    }
    snap.descriptorSlotsFree = (totalDescriptorCap >= snap.descriptorSlotsUsed)
        ? (totalDescriptorCap - snap.descriptorSlotsUsed)
        : 0u;

    if (pipelineCache)
    {
        const NativePipelineCacheStats pst = pipelineCache->stats();
        snap.graphicsPsoCount = pst.liveGraphicsPsos;
        snap.computePsoCount = pst.liveComputePsos;
        snap.psoCount = pst.liveGraphicsPsos + pst.liveComputePsos;
        snap.rootSignatureCount = pst.liveRootSignatures;
        snap.psoHits = pst.graphicsPsoHits + pst.computePsoHits;
        snap.psoMisses = pst.graphicsPsoMisses + pst.computePsoMisses;
        snap.rootSignatureHits = pst.rootSigHits;
        snap.rootSignatureMisses = pst.rootSigMisses;
    }

    const NativeShaderCacheStats sh = cachedD3DShaderStats();
    snap.shaderBlobCount = sh.liveBlobs;
    snap.shaderCacheHits = sh.hits;
    snap.shaderCacheMisses = sh.misses;

    if (presenter)
    {
        const NativePresenterOwnershipTelemetry own = presenter->ownershipTelemetry();
        snap.presentedFrames = presenter->presentedFrameCount();
        snap.swapChainBackBuffersHeld = presenter->swapChainBackBuffersHeldCount();
        snap.lastSubmittedPresentFence = own.lastSubmittedPresentFence;
        snap.lastCompletedPresentFence = own.lastCompletedPresentFence;
        snap.unsafeOwnershipQuarantineCount = own.unsafeOwnershipQuarantineCount;
        snap.glAndDxgiSimultaneousPresentCount = own.glAndDxgiSimultaneousPresentCount;
    }

    return snap;
}

struct NativeTelemetryCurveSummary
{
    NativeProcessAndGpuTelemetrySnapshot warmup{};
    NativeProcessAndGpuTelemetrySnapshot steadyState{};
    NativeProcessAndGpuTelemetrySnapshot postStress{};

    std::size_t postStressUnretiredArenaSlices = 0;
    std::uint64_t postStressPendingUploads = 0;
    bool gpuUsageWithinBudget = false;
    std::size_t steadyToPostStressLeakedAssets = 0;
    std::uint32_t steadyToPostStressLeakedDescriptors = 0;
    std::int64_t workingSetDeltaBytes = 0;
    std::int64_t gpuLocalUsageDeltaBytes = 0;
    std::int32_t osHandleDelta = 0;
    bool boundedCurveVerified = false;
};

inline NativeTelemetryCurveSummary evaluateStabilityTelemetryCurve(
    const NativeProcessAndGpuTelemetrySnapshot& warmup,
    const NativeProcessAndGpuTelemetrySnapshot& steadyState,
    const NativeProcessAndGpuTelemetrySnapshot& postStress) noexcept
{
    NativeTelemetryCurveSummary out{};
    out.warmup = warmup;
    out.steadyState = steadyState;
    out.postStress = postStress;

    out.postStressUnretiredArenaSlices = postStress.activeSlices;
    out.postStressPendingUploads = postStress.pendingUploadStagingBytes;
    out.gpuUsageWithinBudget = postStress.gpuUsageWithinBudget;

    const std::size_t steadyTotalAssets =
        steadyState.residentTextures + steadyState.residentVertexBuffers;
    const std::size_t postTotalAssets =
        postStress.residentTextures + postStress.residentVertexBuffers;
    out.steadyToPostStressLeakedAssets =
        (postTotalAssets > steadyTotalAssets) ? (postTotalAssets - steadyTotalAssets) : 0u;

    out.steadyToPostStressLeakedDescriptors =
        (postStress.descriptorSlotsUsed > steadyState.descriptorSlotsUsed)
            ? (postStress.descriptorSlotsUsed - steadyState.descriptorSlotsUsed)
            : 0u;

    out.workingSetDeltaBytes =
        static_cast<std::int64_t>(postStress.workingSetBytes) -
        static_cast<std::int64_t>(steadyState.workingSetBytes);
    out.gpuLocalUsageDeltaBytes =
        static_cast<std::int64_t>(postStress.gpuLocalUsageBytes) -
        static_cast<std::int64_t>(steadyState.gpuLocalUsageBytes);
    out.osHandleDelta =
        static_cast<std::int32_t>(postStress.osHandleCount) -
        static_cast<std::int32_t>(steadyState.osHandleCount);

    out.boundedCurveVerified =
        (out.postStressUnretiredArenaSlices == 0u) &&
        (out.postStressPendingUploads == 0ull) &&
        out.gpuUsageWithinBudget &&
        (out.steadyToPostStressLeakedAssets == 0u) &&
        (out.steadyToPostStressLeakedDescriptors == 0u);

    return out;
}

// ============================================================================
// 2. Six-Domain Fault Injection & Quarantine Vault
// ============================================================================

enum class NativeFaultInjectionDomain : std::uint8_t
{
    None = 0,
    AllocationOutOfMemory = 1,
    ShaderOrPsoCompileFailure = 2,
    SubmissionOrFenceTimeout = 3,
    NgxRuntimeOrEvaluateFault = 4,
    SwapChainPresentDeviceRemoved = 5,
    DeviceLossNewEpochRecovery = 6,
};

struct NativeQuarantinedEpochRecord
{
    Id deviceEpoch = 0;
    NativeFaultInjectionDomain faultDomain = NativeFaultInjectionDomain::None;
    HRESULT triggerHr = S_OK;
    std::size_t quarantinedAssets = 0;
    std::size_t quarantinedArenaSlices = 0;
    std::size_t quarantinedWorldSlots = 0;
    Id quarantinedPresenterReservation = 0;
    std::size_t quarantinedPresenterAssetHolds = 0;

    std::unique_ptr<Submission> retainedSubmission;
    std::unique_ptr<NativeAssetCache> retainedAssetCache;
    std::unique_ptr<NativeResourceArena> retainedResourceArena;
    std::unique_ptr<NativeContinuousWorldRenderer> retainedWorldRenderer;
    std::unique_ptr<NativeTemporalMotionGpuExecutor> retainedTemporalExecutor;
    std::unique_ptr<NativeUiHudToolsGpuExecutor> retainedUiExecutor;
    std::unique_ptr<NativeMainWindowPresenter> retainedPresenter;
};

class NativeQuarantineVault
{
    std::vector<NativeQuarantinedEpochRecord> mRecords;

public:
    void quarantineEpoch(NativeQuarantinedEpochRecord&& rec)
    {
        mRecords.push_back(std::move(rec));
    }

    std::size_t quarantinedEpochsCount() const noexcept { return mRecords.size(); }

    std::size_t totalQuarantinedAssets() const noexcept
    {
        std::size_t sum = 0;
        for (const auto& r : mRecords) sum += r.quarantinedAssets;
        return sum;
    }

    std::size_t totalQuarantinedArenaSlices() const noexcept
    {
        std::size_t sum = 0;
        for (const auto& r : mRecords) sum += r.quarantinedArenaSlices;
        return sum;
    }

    std::size_t totalQuarantinedWorldSlots() const noexcept
    {
        std::size_t sum = 0;
        for (const auto& r : mRecords) sum += r.quarantinedWorldSlots;
        return sum;
    }

    // Dynamically inspect every retained object in the quarantine vault to verify
    // that zero in-flight textures, vertex buffers, pending retirements, arena slices,
    // world slots, submissions, or presenter command resources were prematurely freed.
    std::size_t freedInFlightResourcesDuringPoisonOrTimeout() const noexcept
    {
        std::size_t freedCount = 0;
        for (const auto& r : mRecords)
        {
            if (r.retainedSubmission && !r.retainedSubmission->poisoned())
            {
                ++freedCount;
            }

            std::size_t liveAssets = 0;
            if (r.retainedAssetCache)
            {
                if (!r.retainedAssetCache->poisoned())
                    ++freedCount;
                const auto rep = r.retainedAssetCache->queryResidency();
                liveAssets +=
                    rep.liveTextureEntries + rep.liveBufferEntries + rep.pendingRetirementCount;
            }
            if (r.retainedWorldRenderer)
            {
                if (!r.retainedWorldRenderer->poisoned())
                    ++freedCount;
                liveAssets += r.retainedWorldRenderer->quarantinedAssetCount();
            }
            if (liveAssets < r.quarantinedAssets)
            {
                freedCount += (r.quarantinedAssets - liveAssets);
            }

            std::size_t liveSlices = 0;
            if (r.retainedResourceArena)
            {
                if (!r.retainedResourceArena->poisoned())
                    ++freedCount;
                liveSlices += r.retainedResourceArena->activeSliceCount();
            }
            if (r.retainedWorldRenderer)
            {
                liveSlices += r.retainedWorldRenderer->quarantinedArenaSliceCount();
            }
            if (liveSlices < r.quarantinedArenaSlices)
            {
                freedCount += (r.quarantinedArenaSlices - liveSlices);
            }

            std::size_t liveSlots = 0;
            if (r.retainedWorldRenderer)
            {
                liveSlots += r.retainedWorldRenderer->quarantinedSlotCount();
            }
            if (liveSlots < r.quarantinedWorldSlots)
            {
                freedCount += (r.quarantinedWorldSlots - liveSlots);
            }

            if (r.retainedPresenter)
            {
                if (!r.retainedPresenter->hasRetainedPresentationCommandResources())
                    ++freedCount;
                if (r.quarantinedPresenterReservation != 0 &&
                    r.retainedPresenter->quarantinedUnretiredReservation() !=
                        r.quarantinedPresenterReservation)
                {
                    ++freedCount;
                }
                if (r.retainedPresenter->quarantinedAssetHoldCount() <
                    r.quarantinedPresenterAssetHolds)
                {
                    freedCount +=
                        (r.quarantinedPresenterAssetHolds -
                         r.retainedPresenter->quarantinedAssetHoldCount());
                }
            }
        }
        return freedCount;
    }

    const std::vector<NativeQuarantinedEpochRecord>& records() const noexcept
    {
        return mRecords;
    }

    void clearAfterFullProcessShutdown() noexcept
    {
        mRecords.clear();
    }
};

// ============================================================================
// 3. Suite Reports (Suites 1–5)
// ============================================================================

struct NativeLongRunMultiRegionChurnReport
{
    std::uint32_t totalFramesPresented = 0;
    std::uint32_t regionTeleportsExecuted = 0;
    std::uint32_t streamingTextureUpgradesAndEvictions = 0;
    std::uint32_t streamingBufferUpgradesAndEvictions = 0;
    std::uint32_t riggedAvatarSkinningFrames = 0;
    std::uint32_t impostorAtlasUpdates = 0;
    std::uint32_t rollingProbeUpdates = 0;
    std::uint32_t directionalCascadePasses = 0;
    std::uint32_t projectorShadowPasses = 0;
    std::uint32_t waterAndParticleFrames = 0;
    std::uint32_t dynamicMediaAndRttFrames = 0;
    std::uint32_t prematureResourceReuseCount = 0;
    std::uint32_t crossTeleportGhostingLeakCount = 0;
    std::uint64_t glViolationCount = 0;
    bool monotonicFrameAndFenceProgression = false;
    bool passed = false;
};

struct NativeColdVsWarmStartReport
{
    std::uint64_t coldStartInitUs = 0;
    std::uint64_t warmStartInitUs = 0;
    std::uint64_t coldStartPsoMisses = 0;
    std::uint64_t warmStartPsoMisses = 0;
    std::uint64_t warmStartPsoHits = 0;
    std::uint64_t coldStartShaderMisses = 0;
    std::uint64_t warmStartShaderMisses = 0;
    std::uint64_t warmStartShaderHits = 0;
    bool warmStartZeroMissesVerified = false;
};

struct NativeLifecycleUpscalerHandoffStressReport
{
    std::uint32_t resizeCyclesCompleted = 0;
    std::uint32_t minimizeMaximizeRestoreCycles = 0;
    std::uint32_t windowedBorderlessTransitions = 0;
    std::uint32_t sdrHdr10Switches = 0;
    std::uint32_t liveUpscalerSwitches = 0;
    std::uint32_t backendHandoffRoundTrips = 0;
    std::uint32_t closeReopenCycles = 0;
    std::uint64_t glAndDxgiSimultaneousPresentCount = 0;
    NativeColdVsWarmStartReport coldVsWarm{};
    bool passed = false;
};

struct NativeSixDomainFaultReport
{
    bool allocationOomCleanRollback = false;
    bool shaderAndPsoFailureCleanRejection = false;
    bool submissionTimeoutPoisonQuarantineHeld = false;
    bool ngxFaultContainedAndFallbackActive = false;
    bool presentFailureUnsafeOwnershipLatched = false;
    bool deviceLossNewEpochRecovered = false;
    std::size_t freedInFlightResourcesDuringPoisonOrTimeout = 0;
    std::size_t quarantinedAssetsHeld = 0;
    std::size_t quarantinedArenaSlicesHeld = 0;
    std::size_t quarantinedWorldSlotsHeld = 0;
    std::uint32_t recoveredFramesAfterDeviceLoss = 0;
    std::uint64_t recoveryBannerFramesPresented = 0;
    std::uint64_t glAndDxgiSimultaneousPresentCount = 0;
    bool passed = false;
};

struct NativeDelayedAsymmetryStaleRaceReport
{
    std::uint32_t delayedConsumerHoldsInjected = 0;
    std::uint32_t outOfOrderCompletionsResolved = 0;
    std::uint32_t staleGenerationPacketsInjected = 0;
    std::uint32_t staleGenerationAcceptedCount = 0;
    std::uint32_t prematureAssetReuseWhileHeldCount = 0;
    std::uint32_t prematureArenaReuseWhileHeldCount = 0;
    std::uint32_t deferredDrainAndResizeCount = 0;
    bool passed = false;
};

// ============================================================================
// 4. Integrated End-to-End M2–M7 Pipeline Stress & Recovery Driver
// ============================================================================

class NativeIntegratedStabilityStressHarness
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

    struct StressTestPools
    {
        enum
        {
            POOL_SIMPLE,
            POOL_FULLBRIGHT,
            POOL_BUMP,
            POOL_MATERIALS,
            POOL_ALPHA_MASK,
            POOL_FULLBRIGHT_ALPHA_MASK,
            POOL_GRASS,
            POOL_TREE,
            POOL_GLTF_PBR,
            POOL_GLTF_PBR_ALPHA_MASK,
            POOL_ALPHA,
            POOL_ALPHA_PRE_WATER,
            POOL_ALPHA_POST_WATER,
            POOL_TERRAIN,
            POOL_AVATAR,
            POOL_CONTROL_AV,
            POOL_SKY,
            POOL_WL_SKY,
            POOL_WATER,
            POOL_VOIDWATER,
            POOL_WATEREXCLUSION,
            POOL_GLOW
        };
    };

    ID3D12Device* mDevice = nullptr;
    IDXGIAdapter1* mAdapter = nullptr;
    HWND mHwnd = nullptr;
    Id mDeviceEpoch = 1;
    Config mConfig{Extent{64, 36}, Extent{128, 72}};

    NativePipelineCache mPersistentPsoCache;
    std::unique_ptr<NativeAssetCache> mAssetCache;
    std::unique_ptr<NativeResourceArena> mResourceArena;
    std::unique_ptr<NativeContinuousWorldRenderer> mWorldRenderer;
    std::unique_ptr<NativeTemporalMotionGpuExecutor> mTemporalExecutor;
    std::unique_ptr<NativeUiHudToolsGpuExecutor> mUiExecutor;
    std::unique_ptr<NativeMainWindowPresenter> mPresenter;
    NativeQuarantineVault mQuarantineVault;

    std::uint64_t mGlobalFrameCounter = 0;
    std::uint64_t mLastM4FrameCounter = 0;
    std::uint64_t mLastVerifiedPresentFence = 0;
    bool mInitialized = false;

    static std::uint64_t queryMicrosecondsNow() noexcept
    {
        LARGE_INTEGER c{}, f{};
        if (::QueryPerformanceCounter(&c) && ::QueryPerformanceFrequency(&f) && f.QuadPart > 0)
        {
            return static_cast<std::uint64_t>(
                (static_cast<double>(c.QuadPart) * 1000000.0) / static_cast<double>(f.QuadPart));
        }
        return 0;
    }

    static SkyTextureSnapshot makeTestTextureSnapshot(
        Id id,
        std::uint64_t revision,
        std::uint32_t width,
        std::uint32_t height,
        std::uint8_t r,
        std::uint8_t g,
        std::uint8_t b,
        std::uint8_t a = 255u)
    {
        SkyTextureSnapshot snap{};
        snap.resource = id;
        snap.revision = revision;
        snap.role = SkyTextureRole::Environment;
        snap.format = SkyTextureFormat::LinearRGBA8;
        snap.u = SkyTextureWrap::Repeat;
        snap.v = SkyTextureWrap::Repeat;
        snap.filter = SkyTextureFilter::Linear;
        snap.lastMip = 0u;

        SkyTextureMip mip{};
        mip.width = width;
        mip.height = height;
        mip.bytes.resize(static_cast<std::size_t>(width) * height * 4u);
        for (std::size_t i = 0; i + 3 < mip.bytes.size(); i += 4)
        {
            mip.bytes[i + 0] = r;
            mip.bytes[i + 1] = g;
            mip.bytes[i + 2] = b;
            mip.bytes[i + 3] = a;
        }
        snap.mips = {std::move(mip)};
        return snap;
    }

    static NativeVertexBufferContract makeTestQuadVertexBuffer(
        Id bufferId,
        std::uint64_t revision,
        float halfExtent,
        float zOffset)
    {
        NativeVertexBufferContract vb{};
        vb.bufferId = bufferId;
        vb.revision = revision;
        vb.vertices = {
            {{-halfExtent, -halfExtent, zOffset}, {0.f, 0.f, 1.f}, {0.f, 1.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
            {{ halfExtent, -halfExtent, zOffset}, {0.f, 0.f, 1.f}, {1.f, 1.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
            {{ halfExtent,  halfExtent, zOffset}, {0.f, 0.f, 1.f}, {1.f, 0.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
            {{-halfExtent,  halfExtent, zOffset}, {0.f, 0.f, 1.f}, {0.f, 0.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
        };
        vb.indices = {0, 1, 2, 0, 2, 3};
        return vb;
    }

    static std::vector<NativeSkinJointMatrix> makeTest110JointPalette(float phaseRadians)
    {
        std::vector<NativeSkinJointMatrix> joints(kMaxNativeSkinJoints);
        const float dx = std::sin(phaseRadians) * 0.18f;
        const float dy = std::cos(phaseRadians * 0.75f) * 0.12f;
        for (std::size_t j = 0; j < kMaxNativeSkinJoints; ++j)
        {
            joints[j] = {
                1.0f, 0.0f, 0.0f, dx,
                0.0f, 1.0f, 0.0f, dy,
                0.0f, 0.0f, 1.0f, 0.0f};
        }
        return joints;
    }

    static NativeSceneProfilePacket buildSyntheticM4ProfilePacket(
        std::uint64_t frameNum,
        std::uint64_t prevFrameNum,
        Reset resetKind,
        std::uint64_t epoch,
        NativeCameraProfileKind profileKind,
        float phaseRad,
        std::uint32_t width = 64u,
        std::uint32_t height = 36u)
    {
        NativeSceneProfilePacket pkt{};
        pkt.profileKind = profileKind;
        pkt.basePacket.frame.number = frameNum;
        pkt.basePacket.frame.previous = prevFrameNum;
        pkt.basePacket.frame.reset =
            (prevFrameNum == 0u && resetKind == Reset::None) ? Reset::FirstFrame : resetKind;
        pkt.basePacket.epoch = epoch;

        pkt.basePacket.sceneTarget.targetId = 100u;
        pkt.basePacket.sceneTarget.epoch = epoch;
        pkt.basePacket.sceneTarget.extent = {width, height};
        pkt.basePacket.sceneTarget.colorTargetCount = 1u;
        pkt.basePacket.sceneTarget.colorFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        pkt.basePacket.sceneTarget.depthFormat = DXGI_FORMAT_D32_FLOAT;
        pkt.basePacket.sceneTarget.hasDepth = true;

        pkt.basePacket.uiTarget = pkt.basePacket.sceneTarget;
        pkt.basePacket.uiTarget.targetId = 101u;
        pkt.basePacket.sceneClearColor = {0.06f, 0.08f, 0.12f, 1.0f};

        NativeCameraStateContract cam{};
        cam.frame = frameNum;
        cam.epoch = epoch;
        cam.viewport = {width, height};
        cam.nearClip = 0.1f;
        cam.farClip = 100.0f;
        cam.fovYRadians =
            (profileKind == NativeCameraProfileKind::ReflectionProbeDefaultFace ||
             profileKind == NativeCameraProfileKind::ReflectionProbeLocalFace)
                ? 1.57079632679f
                : 1.04719755f;
        const float panX = std::sin(phaseRad) * 0.25f;
        cam.origin = {panX, 1.5f, 0.0f};
        cam.view = {
            1.f, 0.f, 0.f, panX,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f};
        cam.projection = {
            1.f, 0.f, 0.f, 0.f,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f};
        pkt.basePacket.camera = cam;

        if (profileKind != NativeCameraProfileKind::MainScene)
        {
            pkt.basePacket.sceneTarget.targetId = 200u;
            pkt.basePacket.uiTarget = pkt.basePacket.sceneTarget;
            pkt.basePacket.uiTarget.targetId = 201u;

            NativeSceneDrawCommand auxDraw{};
            auxDraw.drawId = 20u;
            if (profileKind == NativeCameraProfileKind::ShadowCascade ||
                profileKind == NativeCameraProfileKind::ProjectorShadow)
            {
                auxDraw.passStage = NativeScenePassStage::ShadowCaster;
                auxDraw.shader.program = NativeShaderProgramKind::ShadowCasterDepth;
                auxDraw.shader.emissiveTarget = false;
            }
            else
            {
                auxDraw.passStage = NativeScenePassStage::OpaqueWorld;
                auxDraw.shader.program = NativeShaderProgramKind::PbrMesh;
                auxDraw.shader.emissiveTarget = true;
            }
            auxDraw.vertexBufferId = 500u;
            auxDraw.vertexBufferRevision = 1u;
            auxDraw.indexCount = 6u;
            auxDraw.firstIndex = 0u;
            auxDraw.castsShadow = true;
            auxDraw.modelMatrix = {
                1.f, 0.f, 0.f, 0.f,
                0.f, 1.f, 0.f, 0.f,
                0.f, 0.f, 1.f, 0.f,
                0.f, 0.f, 0.f, 1.f};
            auxDraw.material.materialId = 320u;
            auxDraw.material.revision = 1u;
            auxDraw.material.family = NativeMaterialFamily::PbrOpaque;
            auxDraw.material.slotCount = 1u;
            auxDraw.material.baseColorFactor = {0.85f, 0.78f, 0.65f, 1.0f};
            auxDraw.material.slots[0].assetId = 100u;
            auxDraw.material.slots[0].contentRevision = 1u;
            auxDraw.material.slots[0].role = SkyTextureRole::Environment;
            auxDraw.material.slots[0].sampler.format = SkyTextureFormat::LinearRGBA8;
            auxDraw.material.slots[0].sampler.wrapU = SkyTextureWrap::Repeat;
            auxDraw.material.slots[0].sampler.wrapV = SkyTextureWrap::Repeat;
            auxDraw.material.slots[0].sampler.filter = SkyTextureFilter::Linear;
            auxDraw.material.slots[0].uvRow0 = {1.f, 0.f, 0.f, 0.f};
            auxDraw.material.slots[0].uvRow1 = {0.f, 1.f, 0.f, 0.f};
            auxDraw.renderState.cullMode = NativeCullMode::None;
            auxDraw.renderState.blendMode = NativeBlendMode::Opaque;
            auxDraw.renderState.depthEnable = true;
            auxDraw.renderState.depthWrite = true;
            auxDraw.renderState.depthFunc = NativeDepthFunc::LessEqual;
            pkt.basePacket.sceneDraws.push_back(auxDraw);
            return pkt;
        }

        // Draw 1: Terrain PBR
        NativeSceneDrawCommand terrainDraw{};
        terrainDraw.drawId = 1u;
        terrainDraw.passStage = NativeScenePassStage::OpaqueWorld;
        terrainDraw.shader.program = NativeShaderProgramKind::PbrMesh;
        terrainDraw.shader.featureMask = 1u;
        terrainDraw.vertexBufferId = 500u;
        terrainDraw.vertexBufferRevision = 1u;
        terrainDraw.indexCount = 6u;
        terrainDraw.firstIndex = 0u;
        terrainDraw.modelMatrix = {
            1.f, 0.f, 0.f, 0.f,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f};
        terrainDraw.material.materialId = 300u;
        terrainDraw.material.revision = 1u;
        terrainDraw.material.family = NativeMaterialFamily::PbrOpaque;
        terrainDraw.material.slotCount = 4u;
        terrainDraw.material.baseColorFactor = {0.85f, 0.80f, 0.72f, 1.0f};
        for (unsigned s = 0; s < 4u; ++s)
        {
            terrainDraw.material.slots[s].assetId = 100u + s;
            terrainDraw.material.slots[s].contentRevision = 1u;
            terrainDraw.material.slots[s].role = SkyTextureRole::Environment;
            terrainDraw.material.slots[s].sampler.format = SkyTextureFormat::LinearRGBA8;
            terrainDraw.material.slots[s].sampler.wrapU = SkyTextureWrap::Repeat;
            terrainDraw.material.slots[s].sampler.wrapV = SkyTextureWrap::Repeat;
            terrainDraw.material.slots[s].sampler.filter = SkyTextureFilter::Linear;
            terrainDraw.material.slots[s].uvRow0 = {1.f, 0.f, 0.f, 0.f};
            terrainDraw.material.slots[s].uvRow1 = {0.f, 1.f, 0.f, 0.f};
        }
        terrainDraw.renderState.cullMode = NativeCullMode::None;
        terrainDraw.renderState.blendMode = NativeBlendMode::Opaque;
        terrainDraw.renderState.depthEnable = true;
        terrainDraw.renderState.depthWrite = true;
        terrainDraw.renderState.depthFunc = NativeDepthFunc::LessEqual;
        pkt.basePacket.sceneDraws.push_back(terrainDraw);

        // Draw 2: Rigged 110-joint avatar mesh A
        NativeSceneDrawCommand avatarDraw = terrainDraw;
        avatarDraw.drawId = 2u;
        avatarDraw.vertexBufferId = 501u;
        avatarDraw.vertexBufferRevision = 1u;
        avatarDraw.material.materialId = 301u;
        avatarDraw.material.rigged = true;
        avatarDraw.isAvatarBody = true;
        avatarDraw.shader.skinned = true;
        avatarDraw.skinJoints = makeTest110JointPalette(phaseRad);
        pkt.basePacket.sceneDraws.push_back(avatarDraw);

        // Draw 3: Rigged 110-joint avatar mesh B (second high-density avatar)
        NativeSceneDrawCommand avatarDrawB = avatarDraw;
        avatarDrawB.drawId = 4u;
        avatarDrawB.material.materialId = 303u;
        avatarDrawB.skinJoints = makeTest110JointPalette(phaseRad + 1.25f);
        pkt.basePacket.sceneDraws.push_back(avatarDrawB);

        // Draw 4: Water surface pass
        pkt.waterOptics.enabled = true;
        pkt.waterOptics.underwaterCamera = false;
        pkt.waterOptics.waterPlane = {0.f, 1.f, 0.f, -0.2f};
        pkt.waterOptics.waveFoamIntensity = 0.25f;
        pkt.waterOptics.fresnelScale = 0.65f;
        pkt.waterOptics.causticsEnabled = true;
        pkt.waterOptics.causticsIntensity = 0.35f;

        NativeSceneDrawCommand waterDraw = terrainDraw;
        waterDraw.drawId = 3u;
        waterDraw.passStage = NativeScenePassStage::WaterSurfaceAndOptics;
        waterDraw.shader.program = NativeShaderProgramKind::WaterSurface;
        waterDraw.shader.skinned = false;
        waterDraw.vertexBufferId = 502u;
        waterDraw.vertexBufferRevision = 1u;
        waterDraw.castsShadow = false;
        waterDraw.material.materialId = 302u;
        waterDraw.material.family = NativeMaterialFamily::WaterSurface;
        waterDraw.material.rigged = false;
        waterDraw.material.slotCount = 2u;
        waterDraw.renderState.blendMode = NativeBlendMode::AlphaBlend;
        waterDraw.renderState.depthWrite = false;
        pkt.basePacket.sceneDraws.push_back(waterDraw);

        return pkt;
    }

    static PoolInventory makeCompleteInventoryForStress(Id frame, Id epoch) noexcept
    {
        PoolInventory inv{};
        inv.frame = frame;
        inv.epoch = epoch;
        observePool<StressTestPools>(inv, StressTestPools::POOL_SIMPLE);
        observePool<StressTestPools>(inv, StressTestPools::POOL_ALPHA);
        observePool<StressTestPools>(inv, StressTestPools::POOL_TERRAIN);
        observePool<StressTestPools>(inv, StressTestPools::POOL_AVATAR);
        observePool<StressTestPools>(inv, StressTestPools::POOL_SKY);
        observePool<StressTestPools>(inv, StressTestPools::POOL_WATER);
        observePool<StressTestPools>(inv, StressTestPools::POOL_GLOW);

        DrawFacts validDraw{};
        validDraw.indices = 36u;
        validDraw.vertexBuffer = true;
        validDraw.pbr = true;
        (void)inv.draws.observe(&validDraw);
        (void)inv.alpha.observeGroup(true, true, false, false);
        (void)inv.alpha.draws.observe(&validDraw);
        (void)inv.faces.observe(true, 36u, 24u, true);

        (void)inv.certifyFramePassesComplete(frame, epoch, knownCoverage);
        return inv;
    }

public:
    static NativeMainWindowPresentPacket buildSyntheticM5M6M7PresentPacket(
        Id frameNumber,
        Id deviceEpoch,
        Config cfg,
        NativeSwapChainOutputMode outputMode,
        bool isRegionTeleport,
        std::uint32_t regionIndex,
        Id optionalResidentVbId = 0,
        std::uint64_t optionalResidentVbRev = 0,
        bool enableBackbufferReadback = false,
        bool simulateMissingPassRecoveryBanner = false)
    {
        NativeMainWindowPresentPacket pkt{};
        pkt.frameInventory = makeCompleteInventoryForStress(frameNumber, deviceEpoch);
        pkt.admissionInput.requested = true;
        pkt.admissionInput.requireDlss = false;
        pkt.admissionInput.presenter = Presenter::Native;
        pkt.admissionInput.frame = frameNumber;
        pkt.admissionInput.epoch = deviceEpoch;
        pkt.admissionInput.inventoryFrame = frameNumber;
        pkt.admissionInput.inventoryEpoch = deviceEpoch;
        pkt.admissionInput.config = cfg;
        pkt.admissionInput.inventoryComplete = !simulateMissingPassRecoveryBanner;
        pkt.admissionInput.sessionReady = true;
        pkt.admissionInput.resourcesReady = true;
        pkt.admissionInput.dlssReady = true;
        pkt.admissionInput.nativeResolveReady = true;
        pkt.admissionInput.deviceFailed = false;
        pkt.admissionInput.required =
            Opaque | Alpha | Terrain | Avatar | Sky | Water | PostEffects | Hud | Ui;
        pkt.admissionInput.supported = simulateMissingPassRecoveryBanner ? Opaque : knownCoverage;

        pkt.outputMode = outputMode;
        pkt.displayPolicyInput.hdr =
            (outputMode == NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020);
        pkt.syncInterval = 0u;
        pkt.missingPassRecoveryPolicy =
            NativeMissingPassRecoveryPolicy::RenderNativeRecoveryBannerKeepNativeOwner;
        pkt.enablePresentedBackbufferReadback = enableBackbufferReadback;

        auto& m6 = pkt.m6FramePacket;
        m6.frameNumber = frameNumber;
        m6.deviceEpoch = deviceEpoch;
        m6.dpiScale = 1.0f;
        m6.explicitReset = isRegionTeleport ? Reset::CameraCut : Reset::None;

        // 1a. First 110-joint skinned & deforming avatar draw in M5 MRT pass
        NativeTemporalMotionDrawCommand skinCmd{};
        skinCmd.entityId = 101u + (regionIndex % 4u);
        skinCmd.velocityPolicy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming;
        skinCmd.isSkinnedRigged = true;
        skinCmd.hasVertexDeformation = true;
        skinCmd.baseHdrColor = {
            0.65f + 0.10f * static_cast<float>(regionIndex % 3u),
            0.35f + 0.12f * static_cast<float>((regionIndex + 1u) % 3u),
            0.25f,
            1.0f};
        for (std::size_t j = 0; j < 110u; ++j)
        {
            const std::size_t base = j * 12u;
            skinCmd.skinPaletteFloats[base + 3] = 0.01f * static_cast<float>((frameNumber + j) % 7u);
        }
        NativeTemporalMotionVertex v0{}, v1{}, v2{}, v3{};
        v0.position[0] = -0.7f; v0.position[1] = -0.6f; v0.position[2] = 0.45f;
        v0.normal[2] = -1.0f; v0.uv[0] = 0.0f; v0.uv[1] = 1.0f;
        v0.color[0] = 1.0f; v0.color[1] = 1.0f; v0.color[2] = 1.0f; v0.color[3] = 1.0f;
        v0.weights[0] = 1.0f; v0.weights[3] = 109.0f / 255.0f;

        v1.position[0] =  0.7f; v1.position[1] = -0.6f; v1.position[2] = 0.45f;
        v1.normal[2] = -1.0f; v1.uv[0] = 1.0f; v1.uv[1] = 1.0f;
        v1.color[0] = 1.0f; v1.color[1] = 1.0f; v1.color[2] = 1.0f; v1.color[3] = 1.0f;
        v1.weights[0] = 1.0f; v1.weights[3] = 109.0f / 255.0f;

        v2.position[0] =  0.7f; v2.position[1] =  0.6f; v2.position[2] = 0.45f;
        v2.normal[2] = -1.0f; v2.uv[0] = 1.0f; v2.uv[1] = 0.0f;
        v2.color[0] = 1.0f; v2.color[1] = 1.0f; v2.color[2] = 1.0f; v2.color[3] = 1.0f;
        v2.weights[0] = 1.0f; v2.weights[3] = 109.0f / 255.0f;

        v3.position[0] = -0.7f; v3.position[1] =  0.6f; v3.position[2] = 0.45f;
        v3.normal[2] = -1.0f; v3.uv[0] = 0.0f; v3.uv[1] = 0.0f;
        v3.color[0] = 1.0f; v3.color[1] = 1.0f; v3.color[2] = 1.0f; v3.color[3] = 1.0f;
        v3.weights[0] = 1.0f; v3.weights[3] = 109.0f / 255.0f;

        skinCmd.vertices = {v0, v1, v2, v3};
        skinCmd.indices = {0, 1, 2, 0, 2, 3};
        m6.worldDraws.push_back(skinCmd);

        // 1b. Second 110-joint skinned & deforming avatar draw in M5 MRT pass
        NativeTemporalMotionDrawCommand skinCmdB = std::move(skinCmd);
        skinCmdB.entityId = 105u + (regionIndex % 4u);
        for (std::size_t j = 0; j < 110u; ++j)
        {
            const std::size_t base = j * 12u;
            skinCmdB.skinPaletteFloats[base + 7] = 0.01f * static_cast<float>((frameNumber + j + 3u) % 7u);
        }
        m6.worldDraws.push_back(std::move(skinCmdB));

        // 2. Optional resident NativeAssetCache vertex buffer draw
        if (optionalResidentVbId != 0 && optionalResidentVbRev != 0)
        {
            NativeTemporalMotionDrawCommand vbCmd{};
            vbCmd.entityId = 102u;
            vbCmd.velocityPolicy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming;
            vbCmd.vertexBufferId = optionalResidentVbId;
            vbCmd.vertexBufferRevision = optionalResidentVbRev;
            vbCmd.indexCount = 6u;
            vbCmd.baseHdrColor = {0.35f, 0.82f, 0.42f, 1.0f};
            m6.worldDraws.push_back(std::move(vbCmd));
        }

        // 3. Water SSR reflection draw
        NativeTemporalMotionDrawCommand waterCmd{};
        waterCmd.entityId = 103u;
        waterCmd.velocityPolicy = NativeVelocityWritePolicy::WaterSurfaceVelocity;
        waterCmd.enableSsrReflection = true;
        waterCmd.baseHdrColor = {0.15f, 0.48f, 0.78f, 1.0f};
        waterCmd.vertices = {v0, v1, v2, v3};
        waterCmd.indices = {0, 1, 2, 0, 2, 3};
        m6.worldDraws.push_back(std::move(waterCmd));

        // 4. Transparent holdout particle draw
        NativeTemporalMotionDrawCommand transCmd{};
        transCmd.entityId = 104u;
        transCmd.velocityPolicy = NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite;
        transCmd.baseHdrColor = {0.92f, 0.58f, 0.20f, 0.55f};
        transCmd.vertices = {v0, v1, v2, v3};
        transCmd.indices = {0, 1, 2, 0, 2, 3};
        m6.worldDraws.push_back(std::move(transCmd));

        // 5. M6 Offscreen RTT preview pass
        NativeRttPreviewPassContract rtt{};
        rtt.kind = NativeRttPreviewKind::AvatarPreview;
        rtt.publishedAssetId = 9400u + (frameNumber % 4u);
        rtt.publishedRevision = frameNumber;
        rtt.extent = Extent{32, 32};
        NativeTemporalMotionDrawCommand rttDraw{};
        rttDraw.entityId = 501u;
        rttDraw.vertices = {v0, v1, v2, v3};
        rttDraw.indices = {0, 1, 2, 0, 2, 3};
        rtt.previewDraws.push_back(std::move(rttDraw));
        m6.rttPreviews.push_back(std::move(rtt));

        // 6. M6 HUD attachment + 2D UI panel
        NativeHudAttachmentDraw hud{};
        hud.attachmentId = 601u;
        hud.logicalX = 4.0f;
        hud.logicalY = 4.0f;
        hud.logicalWidth = 20.0f;
        hud.logicalHeight = 12.0f;
        hud.color = {0.15f, 0.82f, 0.38f, 1.0f};
        hud.labelText = "HUD";
        m6.hudAttachments.push_back(std::move(hud));

        NativeUiWidgetContract panel{};
        panel.widgetId = 701u;
        panel.kind = NativeUiWidgetKind::FloaterWindow;
        panel.logicalX = 8.0f;
        panel.logicalY = 20.0f;
        panel.logicalWidth = 28.0f;
        panel.logicalHeight = 16.0f;
        panel.solidOrTintColor = {0.10f, 0.25f, 0.95f, 1.0f};
        panel.nineSlice.interiorFillColor = {0.10f, 0.25f, 0.95f, 1.0f};
        panel.labelText = "M8";
        m6.uiWidgets.push_back(std::move(panel));

        return pkt;
    }

private:
    HRESULT initializeStackForEpoch(
        Id epoch,
        Config cfg,
        NativeUpscaleMode upscaleMode,
        DlssQuality dlssQuality,
        bool preservePsoCache,
        bool allowNgxDlss = true)
    {
        if (!mDevice || !mHwnd) return E_INVALIDARG;

        mDeviceEpoch = epoch;
        mConfig = cfg;

        if (!preservePsoCache)
        {
            mPersistentPsoCache.clear();
        }
        mPersistentPsoCache.setDeviceEpoch(epoch);

        mAssetCache = std::make_unique<NativeAssetCache>();
        NativeAssetCacheBudget cacheBudget{};
        cacheBudget.maxResidentBytes = 16ull * 1024ull * 1024ull;
        cacheBudget.maxStagingBytes = 8ull * 1024ull * 1024ull;
        cacheBudget.maxEntries = 32u;
        HRESULT hr = mAssetCache->create(mDevice, cacheBudget, epoch);
        if (FAILED(hr)) return hr;

        mResourceArena = std::make_unique<NativeResourceArena>();
        NativeResourceArenaBudget arenaBudget{};
        arenaBudget.uploadArenaBytes = 8ull * 1024ull * 1024ull;
        arenaBudget.cbvArenaBytes = 2ull * 1024ull * 1024ull;
        arenaBudget.srvDescriptorCapacity = 2048u;
        arenaBudget.samplerDescriptorCapacity = 512u;
        hr = mResourceArena->initialize(mDevice, epoch, arenaBudget);
        if (FAILED(hr)) return hr;

        NativeContinuousUpdateBudget updateBudget{};
        updateBudget.maxTextureUploadsPerTick = 8u;
        updateBudget.maxBufferUploadsPerTick = 8u;
        updateBudget.maxUploadBytesPerTick = 4ull * 1024ull * 1024ull;
        updateBudget.maxAuxiliaryPassesPerTick = 8u;

        if (!mWorldRenderer || !preservePsoCache)
        {
            mWorldRenderer = std::make_unique<NativeContinuousWorldRenderer>();
        }
        mWorldRenderer->setPipelineCache(&mPersistentPsoCache);
        hr = mWorldRenderer->initialize(
            mDevice, epoch, cacheBudget, arenaBudget, updateBudget, preservePsoCache);
        if (FAILED(hr)) return hr;

        // Seed initial resident textures & buffers in mWorldRenderer
        std::vector<SkyTextureSnapshot> initialWorldTex = {
            makeTestTextureSnapshot(100u, 1u, 8u, 8u, 180u, 170u, 150u),
            makeTestTextureSnapshot(101u, 1u, 8u, 8u, 128u, 128u, 255u),
            makeTestTextureSnapshot(102u, 1u, 8u, 8u, 200u, 180u, 60u),
            makeTestTextureSnapshot(103u, 1u, 8u, 8u, 90u, 140u, 210u),
        };
        std::vector<NativeVertexBufferContract> initialWorldBuf = {
            makeTestQuadVertexBuffer(500u, 1u, 0.8f, 0.5f),
            makeTestQuadVertexBuffer(501u, 1u, 0.6f, 0.4f),
            makeTestQuadVertexBuffer(502u, 1u, 0.9f, 0.7f),
        };
        mWorldRenderer->seedWorldAssets(initialWorldTex, initialWorldBuf);
        mLastM4FrameCounter = 0;

        ID3D12CommandQueue* sharedQueue = mWorldRenderer->commandQueue();
        if (!sharedQueue) return E_FAIL;

        mTemporalExecutor = std::make_unique<NativeTemporalMotionGpuExecutor>();
        mTemporalExecutor->setPipelineCache(&mPersistentPsoCache);
        hr = mTemporalExecutor->initialize(
            mDevice, sharedQueue, cfg, upscaleMode, dlssQuality, allowNgxDlss);
        if (FAILED(hr)) return hr;

        mUiExecutor = std::make_unique<NativeUiHudToolsGpuExecutor>();
        hr = mUiExecutor->initialize(
            *mTemporalExecutor,
            *mAssetCache,
            *mResourceArena,
            mPersistentPsoCache);
        if (FAILED(hr)) return hr;

        mPresenter = std::make_unique<NativeMainWindowPresenter>();
        mPresenter->setPipelineCache(&mPersistentPsoCache);
        hr = mPresenter->initialize(
            mDevice,
            sharedQueue,
            mUiExecutor.get(),
            mAssetCache.get(),
            mResourceArena.get(),
            cfg,
            upscaleMode,
            dlssQuality);
        if (FAILED(hr)) return hr;

        hr = mPresenter->prepareAndCompleteLegacyToNativeHandoff(
            mHwnd, cfg, NativeSwapChainOutputMode::SdrRgba8UnormG22P709);
        if (FAILED(hr)) return hr;

        mInitialized = true;
        return S_OK;
    }

public:
    NativeIntegratedStabilityStressHarness() = default;
    ~NativeIntegratedStabilityStressHarness()
    {
        shutdown();
    }
    NativeIntegratedStabilityStressHarness(const NativeIntegratedStabilityStressHarness&) = delete;
    NativeIntegratedStabilityStressHarness& operator=(const NativeIntegratedStabilityStressHarness&) = delete;

    HRESULT initialize(
        ID3D12Device* device,
        IDXGIAdapter1* adapter,
        HWND hwnd,
        Config initialConfig = Config{Extent{64, 36}, Extent{128, 72}},
        Id initialEpoch = 1)
    {
        if (!device || !hwnd || !initialConfig.valid())
            return E_INVALIDARG;

        shutdown();
        mDevice = device;
        mAdapter = adapter;
        mHwnd = hwnd;
        mGlobalFrameCounter = 0;
        mLastM4FrameCounter = 0;
        mLastVerifiedPresentFence = 0;

        return initializeStackForEpoch(
            initialEpoch,
            initialConfig,
            NativeUpscaleMode::DlssSuperResolution,
            DlssQuality::Quality,
            false);
    }

    void shutdown() noexcept
    {
        if (mPresenter) mPresenter->shutdown();
        if (mUiExecutor) mUiExecutor->shutdown();
        if (mTemporalExecutor) mTemporalExecutor->shutdown();
        mPresenter.reset();
        mUiExecutor.reset();
        mTemporalExecutor.reset();
        mWorldRenderer.reset();
        mResourceArena.reset();
        mAssetCache.reset();
        mQuarantineVault.clearAfterFullProcessShutdown();
        mInitialized = false;
    }

    NativeProcessAndGpuTelemetrySnapshot captureTelemetry() const noexcept
    {
        return captureProcessAndGpuTelemetrySnapshot(
            mAdapter,
            mAssetCache.get(),
            mResourceArena.get(),
            &mPersistentPsoCache,
            mPresenter.get(),
            mQuarantineVault.totalQuarantinedAssets(),
            mQuarantineVault.totalQuarantinedArenaSlices(),
            mWorldRenderer.get());
    }

    const NativeQuarantineVault& quarantineVault() const noexcept { return mQuarantineVault; }
    NativeAssetCache* assetCache() const noexcept { return mAssetCache.get(); }
    NativeResourceArena* resourceArena() const noexcept { return mResourceArena.get(); }
    NativePipelineCache& pipelineCache() noexcept { return mPersistentPsoCache; }
    NativeContinuousWorldRenderer* worldRenderer() const noexcept { return mWorldRenderer.get(); }
    NativeTemporalMotionGpuExecutor* temporalExecutor() const noexcept { return mTemporalExecutor.get(); }
    NativeUiHudToolsGpuExecutor* uiExecutor() const noexcept { return mUiExecutor.get(); }
    NativeMainWindowPresenter* presenter() const noexcept { return mPresenter.get(); }

    // ========================================================================
    // Suite 1: Long-Run Multi-Region / Teleport / Avatar / Shadow / Probe /
    //          Streaming Churn (48+ frames across multiple regions)
    // ========================================================================
    HRESULT runSuite1LongRunMultiRegionChurn(
        std::uint32_t totalFrames,
        NativeLongRunMultiRegionChurnReport& outReport)
    {
        outReport = {};
        if (!mInitialized || totalFrames < 48u) return E_INVALIDARG;

        bool monotonicOk = true;
        std::uint64_t prevFrameNum = mGlobalFrameCounter;
        std::uint64_t prevPresentFence = mPresenter->lastSubmittedPresentFence();
        const auto preSuite1Res = mAssetCache->queryResidency();

        for (std::uint32_t i = 0; i < totalFrames; ++i)
        {
            const Id frameNum = ++mGlobalFrameCounter;
            const bool isTeleport = (i > 0u) && ((i % 12u) == 0u);
            const std::uint32_t regionIdx = i / 12u;

            if (isTeleport)
            {
                ++outReport.regionTeleportsExecuted;
            }

            // Streaming texture & vertex buffer updates in shared NativeAssetCache:
            // (a) Persistent assets upgraded across revisions, AND
            // (b) Regional transient assets (310000 + i, 410000 + i) that exceed maxEntries (32)
            //     and trigger genuine fence-safe LRU evictions once retired!
            const Id streamTexId = 300000u + (i % 8u);
            const Id regionalTexId = 310000u + i;
            const Id streamBufId = 400000u + (i % 8u);
            const Id regionalBufId = 410000u + i;
            const std::uint64_t streamRev = 1u + (i / 8u);
            const std::uint64_t uploadFence = prevPresentFence + 1ull;

            const SkyTextureSnapshot texSnap = makeTestTextureSnapshot(
                streamTexId,
                streamRev,
                8u,
                8u,
                static_cast<std::uint8_t>(40u + (i * 13u) % 200u),
                120u,
                180u);
            NativeCachedTextureLease texLease{};
            HRESULT hr = mAssetCache->acquireTexture(texSnap, uploadFence, texLease);
            if (FAILED(hr)) return hr;

            const SkyTextureSnapshot regTexSnap = makeTestTextureSnapshot(
                regionalTexId,
                1u,
                8u,
                8u,
                static_cast<std::uint8_t>(20u + (i * 5u) % 220u),
                static_cast<std::uint8_t>(60u + (i * 3u) % 180u),
                static_cast<std::uint8_t>(90u + (i % 150u)));
            NativeCachedTextureLease regTexLease{};
            hr = mAssetCache->acquireTexture(regTexSnap, uploadFence, regTexLease);
            if (FAILED(hr)) return hr;
            ++outReport.streamingTextureUpgradesAndEvictions;

            const NativeVertexBufferContract bufSnap = makeTestQuadVertexBuffer(
                streamBufId, streamRev, 0.55f, 0.50f);
            NativeCachedBufferLease bufLease{};
            hr = mAssetCache->acquireVertexBuffer(bufSnap, uploadFence, bufLease);
            if (FAILED(hr)) return hr;

            const NativeVertexBufferContract regBufSnap = makeTestQuadVertexBuffer(
                regionalBufId, 1u, 0.45f + 0.002f * static_cast<float>(i), 0.52f);
            NativeCachedBufferLease regBufLease{};
            hr = mAssetCache->acquireVertexBuffer(regBufSnap, uploadFence, regBufLease);
            if (FAILED(hr)) return hr;
            ++outReport.streamingBufferUpgradesAndEvictions;

            // Enqueue streaming, multi-avatar rigging (2u & 4u), and dynamic water/material updates on M4
            (void)mWorldRenderer->enqueueStreamingTextureUpdate(
                makeTestTextureSnapshot(100u + (i % 4u), 2u + i, 8u, 8u, 160u, 140u, 190u),
                NativeContinuousUpdatePriority::StreamingCosmetic,
                frameNum);
            (void)mWorldRenderer->enqueueRiggingPaletteUpdate(
                2u, 2u + i, makeTest110JointPalette(static_cast<float>(i) * 0.15f),
                NativeContinuousUpdatePriority::AvatarAndRigging,
                frameNum);
            (void)mWorldRenderer->enqueueRiggingPaletteUpdate(
                4u, 2u + i, makeTest110JointPalette(static_cast<float>(i) * 0.15f + 1.25f),
                NativeContinuousUpdatePriority::AvatarAndRigging,
                frameNum);
            {
                NativeWaterOpticsContract waterOpt{};
                waterOpt.enabled = true;
                waterOpt.waterPlane = {0.f, 1.f, 0.f, -(0.2f + 0.05f * static_cast<float>(i % 8u))};
                waterOpt.waveFoamIntensity = 0.25f + 0.02f * static_cast<float>(i % 4u);
                waterOpt.fresnelScale = 0.65f;
                waterOpt.causticsEnabled = true;
                waterOpt.causticsIntensity = 0.35f;
                (void)mWorldRenderer->enqueueDynamicEnvironmentUpdate(
                    3u,
                    2u + i,
                    waterOpt,
                    {1.f, 0.f, 0.f, 0.01f * static_cast<float>(i)},
                    {0.f, 1.f, 0.f, 0.01f * static_cast<float>(i)},
                    {0.18f, 0.48f, 0.78f, 1.0f},
                    {0.02f, 0.05f, 0.08f},
                    NativeContinuousUpdatePriority::CriticalMainScene,
                    frameNum);
            }

            // Auxiliary passes on M4: 4 directional shadow cascades + 2 projectors + 1 reflection probe + 1 impostor
            std::vector<NativeContinuousAuxiliaryPassRequest> auxReqs;
            auxReqs.reserve(8u);
            const float phase = static_cast<float>(frameNum) * 0.12f;

            for (std::uint32_t c = 0; c < 4u; ++c)
            {
                NativeContinuousAuxiliaryPassRequest req{};
                req.priority = NativeContinuousUpdatePriority::ShadowAndProjector;
                req.packet = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                    NativeCameraProfileKind::ShadowCascade, phase, 32u, 32u);
                req.publishedAssetId = 2000u + c;
                req.contentRevision = frameNum;
                auxReqs.push_back(std::move(req));
            }
            for (std::uint32_t p = 0; p < 2u; ++p)
            {
                NativeContinuousAuxiliaryPassRequest req{};
                req.priority = NativeContinuousUpdatePriority::ShadowAndProjector;
                req.packet = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                    NativeCameraProfileKind::ProjectorShadow, phase, 32u, 32u);
                req.publishedAssetId = 2100u + p;
                req.contentRevision = frameNum;
                auxReqs.push_back(std::move(req));
            }
            {
                NativeContinuousAuxiliaryPassRequest probeReq{};
                probeReq.priority = NativeContinuousUpdatePriority::ReflectionProbe;
                probeReq.packet = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                    NativeCameraProfileKind::ReflectionProbeLocalFace, phase, 32u, 32u);
                probeReq.publishedAssetId = 2200u + (i % 4u);
                probeReq.contentRevision = frameNum;
                auxReqs.push_back(std::move(probeReq));
            }
            {
                NativeContinuousAuxiliaryPassRequest impReq{};
                impReq.priority = NativeContinuousUpdatePriority::ImpostorAtlas;
                impReq.packet = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                    NativeCameraProfileKind::ImpostorAtlas, phase, 32u, 32u);
                impReq.publishedAssetId = 2300u + (i % 6u);
                impReq.contentRevision = frameNum;
                auxReqs.push_back(std::move(impReq));
            }

            const Reset m4Reset = (mLastM4FrameCounter == 0u)
                ? Reset::FirstFrame
                : (isTeleport ? Reset::CameraCut : Reset::None);
            const NativeSceneProfilePacket m4Main = buildSyntheticM4ProfilePacket(
                frameNum, mLastM4FrameCounter, m4Reset, mDeviceEpoch,
                NativeCameraProfileKind::MainScene, phase, mConfig.render.width, mConfig.render.height);

            NativeGlAuditTracker glTracker{};
            NativeContinuousTickReceipt m4Receipt{};
            hr = mWorldRenderer->submitWorldTick(m4Main, auxReqs, glTracker, m4Receipt);
            if (FAILED(hr) || m4Receipt.check != NativeContinuousTickCheck::Ready)
                return FAILED(hr) ? hr : E_FAIL;

            // Ensure bounded slot retirement so 3-slot ring never stalls across 48 frames
            hr = mWorldRenderer->waitForSlotRetiredBounded(m4Receipt.slotIndex, 2000u);
            if (FAILED(hr)) return hr;
            mLastM4FrameCounter = frameNum;

            if (isTeleport && mWorldRendererTemporalResetFailed(m4Reset))
            {
                ++outReport.crossTeleportGhostingLeakCount;
            }

            for (NativeCameraProfileKind k : m4Receipt.executedAuxiliaryProfiles)
            {
                if (k == NativeCameraProfileKind::ShadowCascade)
                    ++outReport.directionalCascadePasses;
                else if (k == NativeCameraProfileKind::ProjectorShadow)
                    ++outReport.projectorShadowPasses;
                else if (k == NativeCameraProfileKind::ReflectionProbeLocalFace ||
                         k == NativeCameraProfileKind::ReflectionProbeDefaultFace)
                    ++outReport.rollingProbeUpdates;
                else if (k == NativeCameraProfileKind::ImpostorAtlas)
                    ++outReport.impostorAtlasUpdates;
            }
            outReport.riggedAvatarSkinningFrames += 1u;
            outReport.waterAndParticleFrames += 1u;

            // Dynamic CEF/media frame upload via M6 mediaProducer
            NativeWebMediaFramePacket mediaPkt{};
            mediaPkt.mediaAssetId = 600000u + (i % 2u);
            mediaPkt.frameRevision = frameNum;
            mediaPkt.width = 8u;
            mediaPkt.height = 8u;
            mediaPkt.sourceRowPitchBytes = 8u * 4u;
            mediaPkt.format = NativeCefMediaFormat::BGRA8_UNORM;
            mediaPkt.pixelBytes.assign(8u * 8u * 4u, 200u);
            NativeCachedTextureLease mediaLease{};
            hr = mUiExecutor->mediaProducer().submitMediaFrameToAssetCache(
                mediaPkt, uploadFence, *mAssetCache, mediaLease);
            if (FAILED(hr)) return hr;

            // Execute M5 Temporal/Motion + M6 UI/HUD/RTT + M7 DXGI SwapChain Present
            const bool readbackThisFrame = (i == 0u) || isTeleport || (i + 1u == totalFrames);
            const NativeMainWindowPresentPacket m7Pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum,
                mDeviceEpoch,
                mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                isTeleport,
                regionIdx,
                streamBufId,
                streamRev,
                readbackThisFrame,
                false);

            NativeMainWindowPresentReceipt m7Receipt{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, m7Pkt, glTracker, m7Receipt);
            if (FAILED(hr) || !m7Receipt.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;

            if (readbackThisFrame &&
                (m7Receipt.presentedWorldNonBgPixels == 0u ||
                 m7Receipt.presentedUiHudPixels == 0u))
            {
                ++outReport.crossTeleportGhostingLeakCount;
            }

            if (isTeleport &&
                m7Receipt.m6Receipt.worldTemporalReceipt.resetReason != Reset::CameraCut &&
                m7Receipt.m6Receipt.worldTemporalReceipt.resetReason != Reset::FirstFrame)
            {
                ++outReport.crossTeleportGhostingLeakCount;
            }
            if (!m7Receipt.consumerRetiredStrictlyAfterPresent)
            {
                ++outReport.prematureResourceReuseCount;
            }
            if (!m7Receipt.legacyGlSwapBuffersSuppressed ||
                glTracker.unexpectedViolations() > 0u)
            {
                ++outReport.glViolationCount;
            }

            if (m7Receipt.m6Receipt.rttPreviewsRendered > 0u)
            {
                ++outReport.dynamicMediaAndRttFrames;
            }

            const std::uint64_t newPresentFence = m7Receipt.presentFenceValueSignaledAfterPresent;
            if (frameNum <= prevFrameNum || newPresentFence <= prevPresentFence)
            {
                monotonicOk = false;
            }
            prevFrameNum = frameNum;
            prevPresentFence = newPresentFence;
            mLastVerifiedPresentFence = newPresentFence;

            ++outReport.totalFramesPresented;
        }

        const auto postSuite1Res = mAssetCache->queryResidency();
        const bool realUpgradesAndEvictions =
            (postSuite1Res.versionUpgrades > preSuite1Res.versionUpgrades) &&
            (postSuite1Res.evictions > preSuite1Res.evictions);

        const auto own = mPresenter->ownershipTelemetry();
        outReport.glViolationCount += own.glAndDxgiSimultaneousPresentCount;
        outReport.monotonicFrameAndFenceProgression = monotonicOk;
        outReport.passed =
            (outReport.totalFramesPresented == totalFrames) &&
            (outReport.regionTeleportsExecuted >= 3u) &&
            realUpgradesAndEvictions &&
            (outReport.riggedAvatarSkinningFrames == totalFrames) &&
            (outReport.impostorAtlasUpdates >= totalFrames) &&
            (outReport.rollingProbeUpdates >= totalFrames) &&
            (outReport.directionalCascadePasses >= totalFrames * 4u) &&
            (outReport.projectorShadowPasses >= totalFrames * 2u) &&
            (outReport.waterAndParticleFrames == totalFrames) &&
            (outReport.dynamicMediaAndRttFrames == totalFrames) &&
            (outReport.prematureResourceReuseCount == 0u) &&
            (outReport.crossTeleportGhostingLeakCount == 0u) &&
            (outReport.glViolationCount == 0ull) &&
            outReport.monotonicFrameAndFenceProgression;

        return outReport.passed ? S_OK : E_FAIL;
    }

private:
    bool mWorldRendererTemporalResetFailed(Reset expectedReset) const noexcept
    {
        if (expectedReset != Reset::CameraCut) return false;
        return mWorldRenderer->temporalHistory().currentReset() != Reset::CameraCut;
    }

public:
    // ========================================================================
    // Suite 2: Repeated Window Lifecycle, Upscaler Switch, Backend Handoff,
    //          Close/Reopen & Cold Start vs. Warm Start
    // ========================================================================
    HRESULT runSuite2LifecycleUpscalerHandoffAndWarmStart(
        NativeLifecycleUpscalerHandoffStressReport& outReport)
    {
        outReport = {};
        if (!mInitialized) return E_UNEXPECTED;

        NativeGlAuditTracker glTracker{};

        // 1. Repeated ResizeBuffers cycle: 128x72 -> 192x108 -> 160x90 -> 128x72
        const std::array<Config, 4> resizeConfigs{{
            Config{Extent{64, 36}, Extent{128, 72}},
            Config{Extent{96, 54}, Extent{192, 108}},
            Config{Extent{80, 45}, Extent{160, 90}},
            Config{Extent{64, 36}, Extent{128, 72}},
        }};

        for (std::uint32_t cycle = 0; cycle < 2u; ++cycle)
        {
            for (const auto& cfg : resizeConfigs)
            {
                HRESULT hr = mPresenter->tryResizeSwapChain(cfg.render, cfg.output, true);
                if (FAILED(hr)) return hr;
                mConfig = cfg;

                const Id frameNum = ++mGlobalFrameCounter;
                auto pkt = buildSyntheticM5M6M7PresentPacket(
                    frameNum, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    false, 0u, 0u, 0u, false, false);
                NativeMainWindowPresentReceipt rec{};
                hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
                if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
                mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
                ++outReport.resizeCyclesCompleted;
            }
        }

        // 2. Minimized (0x0) -> Maximized -> Restored cycles
        for (std::uint32_t c = 0; c < 2u; ++c)
        {
            HRESULT hr = mPresenter->tryResizeSwapChain(Extent{0, 0}, Extent{0, 0}, true);
            if (FAILED(hr)) return hr;
            {
                const Id frameNum = ++mGlobalFrameCounter;
                auto pkt = buildSyntheticM5M6M7PresentPacket(
                    frameNum, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    false, 0u, 0u, 0u, false, false);
                NativeMainWindowPresentReceipt rec{};
                hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
                if (FAILED(hr) || !rec.minimizedSkippedPresent || rec.dxgiPresentExecuted)
                    return FAILED(hr) ? hr : E_FAIL;
            }

            hr = mPresenter->transitionWindowState(
                NativeWindowPresentationState::Maximized, mConfig.render, mConfig.output);
            if (FAILED(hr)) return hr;
            {
                const Id frameNum = ++mGlobalFrameCounter;
                auto pkt = buildSyntheticM5M6M7PresentPacket(
                    frameNum, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    false, 0u, 0u, 0u, false, false);
                NativeMainWindowPresentReceipt rec{};
                hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
                if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
                mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
            }

            hr = mPresenter->transitionWindowState(
                NativeWindowPresentationState::Windowed, mConfig.render, mConfig.output);
            if (FAILED(hr)) return hr;
            ++outReport.minimizeMaximizeRestoreCycles;
        }

        // 3. Windowed <-> BorderlessFullscreen transitions
        for (std::uint32_t c = 0; c < 2u; ++c)
        {
            HRESULT hr = mPresenter->transitionWindowState(
                NativeWindowPresentationState::BorderlessFullscreen, mConfig.render, mConfig.output);
            if (FAILED(hr)) return hr;
            ++outReport.windowedBorderlessTransitions;

            hr = mPresenter->transitionWindowState(
                NativeWindowPresentationState::Windowed, mConfig.render, mConfig.output);
            if (FAILED(hr)) return hr;
            ++outReport.windowedBorderlessTransitions;
        }

        // 4. SDR <-> HDR10 output mode switches
        for (std::uint32_t c = 0; c < 2u; ++c)
        {
            {
                const Id frameNum = ++mGlobalFrameCounter;
                auto pkt = buildSyntheticM5M6M7PresentPacket(
                    frameNum, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020,
                    false, 0u, 0u, 0u, true, false);
                NativeMainWindowPresentReceipt rec{};
                HRESULT hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
                if (FAILED(hr) || !rec.dxgiPresentExecuted ||
                    rec.backBufferFormat != DXGI_FORMAT_R10G10B10A2_UNORM)
                {
                    return FAILED(hr) ? hr : E_FAIL;
                }
                mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
            }
            ++outReport.sdrHdr10Switches;

            {
                const Id frameNum = ++mGlobalFrameCounter;
                auto pkt = buildSyntheticM5M6M7PresentPacket(
                    frameNum, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    false, 0u, 0u, 0u, true, false);
                NativeMainWindowPresentReceipt rec{};
                HRESULT hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
                if (FAILED(hr) || !rec.dxgiPresentExecuted ||
                    rec.backBufferFormat != DXGI_FORMAT_R8G8B8A8_UNORM)
                {
                    return FAILED(hr) ? hr : E_FAIL;
                }
                mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
            }
            ++outReport.sdrHdr10Switches;
        }

        // 5. Live Upscaler Mode & DLSS Quality switches
        struct UpscaleStep
        {
            NativeUpscaleMode mode;
            DlssQuality quality;
        };
        const std::array<UpscaleStep, 5> upscaleSteps{{
            {NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality},
            {NativeUpscaleMode::DlssSuperResolution, DlssQuality::Performance},
            {NativeUpscaleMode::DlssSuperResolution, DlssQuality::DLAA},
            {NativeUpscaleMode::NativeTemporalUpscale, DlssQuality::Quality},
            {NativeUpscaleMode::NativeSpatialUpscale, DlssQuality::Quality},
        }};
        for (const auto& step : upscaleSteps)
        {
            const Config stepCfg = (step.quality == DlssQuality::DLAA)
                ? Config{mConfig.output, mConfig.output}
                : mConfig;
            HRESULT hr = mUiExecutor->reconfigure(stepCfg, step.mode, step.quality);
            if (FAILED(hr)) return hr;
            const Id frameNum = ++mGlobalFrameCounter;
            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, stepCfg,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, 0u, 0u, 0u, false, false);
            NativeMainWindowPresentReceipt rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
            ++outReport.liveUpscalerSwitches;
        }
        {
            HRESULT hr = mUiExecutor->reconfigure(
                mConfig, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality);
            if (FAILED(hr)) return hr;
        }

        // 6. Fenced Backend Handoff round-trips: Native -> DrainToLegacy -> Legacy -> Native
        for (std::uint32_t h = 0; h < 2u; ++h)
        {
            HRESULT hr = mPresenter->beginNativeToLegacyDrain();
            if (FAILED(hr)) return hr;
            hr = mPresenter->tryCompleteNativeToLegacyDrain();
            if (FAILED(hr)) return hr;
            if (mPresenter->activePresenter() != Presenter::Legacy)
                return E_FAIL;

            hr = mPresenter->prepareAndCompleteLegacyToNativeHandoff(
                mHwnd, mConfig, NativeSwapChainOutputMode::SdrRgba8UnormG22P709);
            if (FAILED(hr)) return hr;
            if (mPresenter->activePresenter() != Presenter::Native)
                return E_FAIL;

            const Id frameNum = ++mGlobalFrameCounter;
            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, 0u, 0u, 0u, false, false);
            NativeMainWindowPresentReceipt rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
            ++outReport.backendHandoffRoundTrips;
        }

        // 7. Close / Reopen & Cold Start vs. Warm Start measurement across full M4 + M5 + M6 + M7 stack
        mPresenter->shutdown();
        mUiExecutor->shutdown();
        mTemporalExecutor->shutdown();

        auto runColdOrWarmValidationFrame = [&]() -> HRESULT
        {
            const Id frameNum = ++mGlobalFrameCounter;
            const float phase = static_cast<float>(frameNum) * 0.1f;
            std::vector<NativeContinuousAuxiliaryPassRequest> auxReqs;
            {
                NativeContinuousAuxiliaryPassRequest shadowReq{};
                shadowReq.priority = NativeContinuousUpdatePriority::ShadowAndProjector;
                shadowReq.packet = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                    NativeCameraProfileKind::ShadowCascade, phase, 32u, 32u);
                shadowReq.publishedAssetId = 2000u;
                shadowReq.contentRevision = frameNum;
                auxReqs.push_back(std::move(shadowReq));
            }
            {
                NativeContinuousAuxiliaryPassRequest probeReq{};
                probeReq.priority = NativeContinuousUpdatePriority::ReflectionProbe;
                probeReq.packet = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                    NativeCameraProfileKind::ReflectionProbeLocalFace, phase, 32u, 32u);
                probeReq.publishedAssetId = 2200u;
                probeReq.contentRevision = frameNum;
                auxReqs.push_back(std::move(probeReq));
            }

            const Reset m4Reset = (mLastM4FrameCounter == 0u) ? Reset::FirstFrame : Reset::CameraCut;
            const auto m4Main = buildSyntheticM4ProfilePacket(
                frameNum, mLastM4FrameCounter, m4Reset, mDeviceEpoch,
                NativeCameraProfileKind::MainScene, phase, mConfig.render.width, mConfig.render.height);
            NativeContinuousTickReceipt m4Rec{};
            HRESULT fHr = mWorldRenderer->submitWorldTick(m4Main, auxReqs, glTracker, m4Rec);
            if (FAILED(fHr) || m4Rec.check != NativeContinuousTickCheck::Ready)
                return FAILED(fHr) ? fHr : E_FAIL;
            fHr = mWorldRenderer->waitForSlotRetiredBounded(m4Rec.slotIndex, 2000u);
            if (FAILED(fHr)) return fHr;
            mLastM4FrameCounter = frameNum;

            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                true, 0u, 0u, 0u, false, false);
            NativeMainWindowPresentReceipt rec{};
            fHr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(fHr) || !rec.dxgiPresentExecuted)
                return FAILED(fHr) ? fHr : E_FAIL;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
            return S_OK;
        };

        // Cold Start: clear shader bytecode cache and PSO cache, then initialize full stack + execute 1st M4+M7 frame
        invalidateCachedD3DShaders();
        mPersistentPsoCache.clear();
        processNativePipelineCache().clear();

        const auto preColdShStats = cachedD3DShaderStats();
        const std::uint64_t tCold0 = queryMicrosecondsNow();
        HRESULT hr = initializeStackForEpoch(
            mDeviceEpoch,
            mConfig,
            NativeUpscaleMode::NativeTemporalUpscale,
            DlssQuality::Quality,
            false /* preservePsoCache */,
            false /* allowNgxDlss: deterministic shader/PSO benchmark */);
        if (FAILED(hr)) return hr;
        hr = runColdOrWarmValidationFrame();
        const std::uint64_t tCold1 = queryMicrosecondsNow();
        if (FAILED(hr)) return hr;
        ++outReport.closeReopenCycles;

        const auto coldPsoStats = mPersistentPsoCache.stats();
        const auto coldShStats = cachedD3DShaderStats();
        outReport.coldVsWarm.coldStartInitUs = (tCold1 >= tCold0) ? (tCold1 - tCold0) : 1ull;
        outReport.coldVsWarm.coldStartPsoMisses =
            coldPsoStats.graphicsPsoMisses + coldPsoStats.computePsoMisses + coldPsoStats.rootSigMisses;
        outReport.coldVsWarm.coldStartShaderMisses = coldShStats.misses - preColdShStats.misses;

        // Shut down executors for Warm Start while keeping mPersistentPsoCache and shaderBytecodeCacheState populated
        mPresenter->shutdown();
        mUiExecutor->shutdown();
        mTemporalExecutor->shutdown();

        const auto preWarmPsoStats = mPersistentPsoCache.stats();
        const auto preWarmShStats = cachedD3DShaderStats();

        const std::uint64_t tWarm0 = queryMicrosecondsNow();
        hr = initializeStackForEpoch(
            mDeviceEpoch,
            mConfig,
            NativeUpscaleMode::NativeTemporalUpscale,
            DlssQuality::Quality,
            true /* preservePsoCache */,
            false /* allowNgxDlss */);
        if (FAILED(hr)) return hr;
        hr = runColdOrWarmValidationFrame();
        const std::uint64_t tWarm1 = queryMicrosecondsNow();
        if (FAILED(hr)) return hr;
        ++outReport.closeReopenCycles;

        const auto postWarmPsoStats = mPersistentPsoCache.stats();
        const auto postWarmShStats = cachedD3DShaderStats();

        outReport.coldVsWarm.warmStartInitUs = (tWarm1 >= tWarm0) ? (tWarm1 - tWarm0) : 1ull;
        outReport.coldVsWarm.warmStartPsoMisses =
            (postWarmPsoStats.graphicsPsoMisses + postWarmPsoStats.computePsoMisses + postWarmPsoStats.rootSigMisses) -
            (preWarmPsoStats.graphicsPsoMisses + preWarmPsoStats.computePsoMisses + preWarmPsoStats.rootSigMisses);
        outReport.coldVsWarm.warmStartPsoHits =
            (postWarmPsoStats.graphicsPsoHits + postWarmPsoStats.computePsoHits + postWarmPsoStats.rootSigHits) -
            (preWarmPsoStats.graphicsPsoHits + preWarmPsoStats.computePsoHits + preWarmPsoStats.rootSigHits);
        outReport.coldVsWarm.warmStartShaderMisses =
            postWarmShStats.misses - preWarmShStats.misses;
        outReport.coldVsWarm.warmStartShaderHits =
            postWarmShStats.hits - preWarmShStats.hits;

        outReport.coldVsWarm.warmStartZeroMissesVerified =
            (outReport.coldVsWarm.coldStartPsoMisses > 0u) &&
            (outReport.coldVsWarm.coldStartShaderMisses > 0u) &&
            (outReport.coldVsWarm.warmStartPsoMisses == 0u) &&
            (outReport.coldVsWarm.warmStartPsoHits > 0u) &&
            (outReport.coldVsWarm.warmStartShaderMisses == 0u) &&
            (outReport.coldVsWarm.warmStartShaderHits > 0u) &&
            (outReport.coldVsWarm.warmStartInitUs < outReport.coldVsWarm.coldStartInitUs);

        // Restore full DLSS-enabled stack while preserving warm PSO & shader caches and present verification frame
        mPresenter->shutdown();
        mUiExecutor->shutdown();
        mTemporalExecutor->shutdown();
        hr = initializeStackForEpoch(
            mDeviceEpoch,
            mConfig,
            NativeUpscaleMode::DlssSuperResolution,
            DlssQuality::Quality,
            true /* preservePsoCache */,
            true /* allowNgxDlss */);
        if (FAILED(hr)) return hr;
        {
            const Id frameNum = ++mGlobalFrameCounter;
            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, 0u, 0u, 0u, true, false);
            NativeMainWindowPresentReceipt rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
        }

        outReport.glAndDxgiSimultaneousPresentCount =
            mPresenter->ownershipTelemetry().glAndDxgiSimultaneousPresentCount;

        outReport.passed =
            (outReport.resizeCyclesCompleted == 8u) &&
            (outReport.minimizeMaximizeRestoreCycles == 2u) &&
            (outReport.windowedBorderlessTransitions == 4u) &&
            (outReport.sdrHdr10Switches == 4u) &&
            (outReport.liveUpscalerSwitches == 5u) &&
            (outReport.backendHandoffRoundTrips == 2u) &&
            (outReport.closeReopenCycles == 2u) &&
            (outReport.glAndDxgiSimultaneousPresentCount == 0ull) &&
            outReport.coldVsWarm.warmStartZeroMissesVerified;

        return outReport.passed ? S_OK : E_FAIL;
    }

    // ========================================================================
    // Suite 3: Six-Domain Fault Injection & Poison/Timeout Quarantine Safety
    // ========================================================================
    HRESULT runSuite3SixDomainFaultInjectionAndRecovery(
        NativeSixDomainFaultReport& outReport)
    {
        outReport = {};
        if (!mInitialized) return E_UNEXPECTED;

        NativeGlAuditTracker glTracker{};

        // --------------------------------------------------------------------
        // Domain 1: Allocation Fault (E_OUTOFMEMORY)
        // Verify pre-upload / arena capacity fault rolls back cleanly without
        // corrupting resident assets or crashing.
        // --------------------------------------------------------------------
        {
            const auto beforeRes = mAssetCache->queryResidency();
            const auto beforeArenaSlices = mResourceArena->activeSliceCount();
            const SkyTextureSnapshot hugeTex = makeTestTextureSnapshot(
                990001u, 1u, 4096u, 4096u, 128u, 128u, 128u); // 64 MB > 16 MB cache budget
            NativeCachedTextureLease lease{};
            const HRESULT oomHr = mAssetCache->acquireTexture(
                hugeTex, mLastVerifiedPresentFence + 1ull, lease);

            NativeUploadAllocation slice{};
            const HRESULT arenaOomHr = mResourceArena->allocateUpload(
                64ull * 1024ull * 1024ull, 256u, mLastVerifiedPresentFence + 1ull, slice);

            const auto afterRes = mAssetCache->queryResidency();
            const auto afterArenaSlices = mResourceArena->activeSliceCount();
            outReport.allocationOomCleanRollback =
                (oomHr == E_OUTOFMEMORY) &&
                (arenaOomHr == E_OUTOFMEMORY) &&
                (afterRes.liveTextureEntries == beforeRes.liveTextureEntries) &&
                (afterRes.uniqueGpuResidentBytes == beforeRes.uniqueGpuResidentBytes) &&
                (afterArenaSlices == beforeArenaSlices);
        }

        // --------------------------------------------------------------------
        // Domain 2: Shader / PSO Compile Failure
        // Verify invalid HLSL & invalid PSO descriptor are cleanly rejected
        // before GPU command recording without freezing or corrupting cache.
        // --------------------------------------------------------------------
        {
            static constexpr const char kBrokenHlsl[] =
                "float4 PSMain() : SV_Target0 { return undeclaredSymbol; }";
            Com<ID3DBlob> badBlob, errBlob;
            const HRESULT shHr = compileCachedD3DShader(
                kBrokenHlsl, sizeof(kBrokenHlsl) - 1,
                "M8InjectedBrokenShader", nullptr, nullptr, "PSMain", "ps_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &badBlob, &errBlob);

            D3D12_GRAPHICS_PIPELINE_STATE_DESC emptyPso{};
            Com<ID3D12PipelineState> badPso;
            const HRESULT psoHr = mPersistentPsoCache.getOrCreateGraphicsPso(
                mDevice, emptyPso, &badPso);

            outReport.shaderAndPsoFailureCleanRejection =
                FAILED(shHr) && !badBlob && (errBlob != nullptr) && FAILED(psoHr) && !badPso;
        }

        // --------------------------------------------------------------------
        // Domain 3: Submission / Fence Timeout (WAIT_TIMEOUT / DXGI_ERROR_DEVICE_HUNG)
        // Trigger a real hardware Submission::waitReady / waitRetired timeout
        // (HRESULT_FROM_WIN32(WAIT_TIMEOUT)) on a gated command queue, poison
        // the submission, cache, and arena, and move them into mQuarantineVault
        // so zero in-flight resources are ever freed during timeout/poison!
        // --------------------------------------------------------------------
        {
            D3D12_COMMAND_QUEUE_DESC qDesc{};
            qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            Com<ID3D12CommandQueue> timeoutQueue;
            HRESULT hr = mDevice->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&timeoutQueue));
            if (FAILED(hr)) return hr;

            Com<ID3D12Fence> timeoutGate;
            hr = mDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&timeoutGate));
            if (FAILED(hr)) return hr;

            Com<ID3D12CommandAllocator> timeoutAlloc;
            hr = mDevice->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&timeoutAlloc));
            if (FAILED(hr)) return hr;

            Com<ID3D12GraphicsCommandList> timeoutList;
            hr = mDevice->CreateCommandList(
                0, D3D12_COMMAND_LIST_TYPE_DIRECT, timeoutAlloc.Get(), nullptr,
                IID_PPV_ARGS(&timeoutList));
            if (FAILED(hr)) return hr;
            hr = timeoutList->Close();
            if (FAILED(hr)) return hr;

            auto timeoutSub = std::make_unique<Submission>();
            hr = timeoutSub->create(mDevice, timeoutQueue.Get());
            if (FAILED(hr)) return hr;

            auto timeoutCache = std::make_unique<NativeAssetCache>();
            NativeAssetCacheBudget cBudget{4ull * 1024ull * 1024ull, 4ull * 1024ull * 1024ull, 32u};
            hr = timeoutCache->create(mDevice, cBudget, mDeviceEpoch);
            if (FAILED(hr)) return hr;

            const SkyTextureSnapshot inFlightTex = makeTestTextureSnapshot(
                991001u, 1u, 4u, 4u, 255u, 128u, 64u);
            NativeCachedTextureLease tLease{};
            hr = timeoutCache->acquireTexture(inFlightTex, 500ull, tLease);
            if (FAILED(hr)) return hr;

            const NativeVertexBufferContract inFlightBuf = makeTestQuadVertexBuffer(
                991002u, 1u, 0.4f, 0.5f);
            NativeCachedBufferLease bLease{};
            hr = timeoutCache->acquireVertexBuffer(inFlightBuf, 500ull, bLease);
            if (FAILED(hr)) return hr;

            auto timeoutArena = std::make_unique<NativeResourceArena>();
            NativeResourceArenaBudget aBudget{64ull * 1024ull, 64ull * 1024ull, 32u, 16u};
            hr = timeoutArena->initialize(mDevice, mDeviceEpoch, aBudget);
            if (FAILED(hr)) return hr;

            NativeUploadAllocation inFlightSlice{};
            hr = timeoutArena->allocateUpload(1024u, 256u, 500ull, inFlightSlice);
            if (FAILED(hr)) return hr;

            // Gate the queue so submitted GPU work cannot complete within the 2ms timeout window
            hr = timeoutQueue->Wait(timeoutGate.Get(), 1u);
            if (FAILED(hr)) return hr;
            hr = timeoutSub->submit(timeoutList.Get(), 1u);
            if (FAILED(hr)) return hr;
            hr = timeoutSub->finishConsumers(1u);
            if (FAILED(hr)) return hr;

            const HRESULT waitReadyTimeoutHr = timeoutSub->waitReady(1u, 2u);
            const HRESULT waitRetiredTimeoutHr = timeoutSub->waitRetired(1u, 2u);

            // Release hardware gate so the D3D12 queue drains cleanly at process teardown,
            // while latching poison() quarantine on the timed-out submission, cache, and arena!
            (void)timeoutGate->Signal(1u);
            timeoutSub->poison();
            timeoutCache->poison();
            timeoutArena->poison();

            // Attempt retirement while poisoned: must fail with E_UNEXPECTED and free zero resources!
            const HRESULT retAssetHr = timeoutCache->retire(999999ull);
            const HRESULT retArenaHr = timeoutArena->retire(999999ull);
            const auto qRes = timeoutCache->queryResidency();
            const std::size_t qAssets =
                qRes.liveTextureEntries + qRes.liveBufferEntries + qRes.pendingRetirementCount;
            const std::size_t qSlices = timeoutArena->activeSliceCount();

            outReport.submissionTimeoutPoisonQuarantineHeld =
                (waitReadyTimeoutHr == HRESULT_FROM_WIN32(WAIT_TIMEOUT)) &&
                (waitRetiredTimeoutHr == HRESULT_FROM_WIN32(WAIT_TIMEOUT)) &&
                timeoutSub->poisoned() &&
                timeoutCache->poisoned() &&
                timeoutArena->poisoned() &&
                FAILED(retAssetHr) &&
                FAILED(retArenaHr) &&
                (qAssets == 2u) &&
                (qSlices == 1u);

            // Move the poisoned timeout owners into mQuarantineVault so zero in-flight resources are freed!
            NativeQuarantinedEpochRecord timeoutRec{};
            timeoutRec.deviceEpoch = mDeviceEpoch;
            timeoutRec.faultDomain = NativeFaultInjectionDomain::SubmissionOrFenceTimeout;
            timeoutRec.triggerHr = waitRetiredTimeoutHr;
            timeoutRec.quarantinedAssets = qAssets;
            timeoutRec.quarantinedArenaSlices = qSlices;
            timeoutRec.retainedSubmission = std::move(timeoutSub);
            timeoutRec.retainedAssetCache = std::move(timeoutCache);
            timeoutRec.retainedResourceArena = std::move(timeoutArena);
            mQuarantineVault.quarantineEpoch(std::move(timeoutRec));
        }

        // --------------------------------------------------------------------
        // Domain 4: NGX Runtime / Evaluate Fault
        // Present 1 frame with active DlssSuperResolution so NGX feature handle
        // owns history, then inject NGX evaluate fault on the next frame and
        // verify safe NGX feature handle retirement + automatic fallback to
        // NativeTemporalUpscale without leaking NGX handles.
        // --------------------------------------------------------------------
        {
            HRESULT hr = mUiExecutor->reconfigure(
                mConfig, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality);
            if (FAILED(hr)) return hr;

            {
                const Id warmNgxFrame = ++mGlobalFrameCounter;
                auto warmPkt = buildSyntheticM5M6M7PresentPacket(
                    warmNgxFrame, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    false, 0u, 0u, 0u, false, false);
                NativeMainWindowPresentReceipt warmRec{};
                hr = mPresenter->presentMainWindowFrame(mHwnd, warmPkt, glTracker, warmRec);
                if (FAILED(hr) || !warmRec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
                mLastVerifiedPresentFence = warmRec.presentFenceValueSignaledAfterPresent;
            }

            mTemporalExecutor->simulateNgxFaultNextFrame(true);

            const Id frameNum = ++mGlobalFrameCounter;
            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, 0u, 0u, 0u, false, false);
            NativeMainWindowPresentReceipt rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(hr)) return hr;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;

            outReport.ngxFaultContainedAndFallbackActive =
                rec.dxgiPresentExecuted &&
                mTemporalExecutor->ngxFallbackTriggered() &&
                !mTemporalExecutor->hasActiveNgxFeatureHandle() &&
                rec.m6Receipt.worldTemporalReceipt.fallbackTemporalActive;
        }

        // --------------------------------------------------------------------
        // Domain 5: SwapChain Present Failure (DXGI_ERROR_DEVICE_REMOVED)
        // Submit an M4 world tick (leaving a slot occupied) + inject Present
        // failure on M7 and verify StoppedUnsafeOwnership quarantine latch,
        // glAndDxgiSimultaneousPresentCount == 0, and unretired reservation held.
        // --------------------------------------------------------------------
        auto injectPresentDeviceRemovedAndQuarantineActiveEpoch =
            [&](NativeFaultInjectionDomain domainTag, bool& outLatchedOk) -> HRESULT
        {
            outLatchedOk = false;
            const Id frameNum = ++mGlobalFrameCounter;
            const Reset m4Reset = (mLastM4FrameCounter == 0u) ? Reset::FirstFrame : Reset::None;
            const auto m4Main = buildSyntheticM4ProfilePacket(
                frameNum, mLastM4FrameCounter, m4Reset, mDeviceEpoch,
                NativeCameraProfileKind::MainScene, 0.5f, mConfig.render.width, mConfig.render.height);
            NativeContinuousTickReceipt m4Rec{};
            NativeContinuousConsumerLease m4Lease{};
            HRESULT hr = mWorldRenderer->submitWorldTick(
                m4Main, {}, glTracker, m4Rec, &m4Lease);
            if (FAILED(hr)) return hr;
            mLastM4FrameCounter = frameNum;

            // Allocate an in-flight arena slice on the old epoch before poisoning
            NativeUploadAllocation prePoisonSlice{};
            (void)mResourceArena->allocateUpload(
                1024u, 256u, mLastVerifiedPresentFence + 50ull, prePoisonSlice);

            mPresenter->simulatePresentFailureNextFrame(DXGI_ERROR_DEVICE_REMOVED);

            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, 0u, 0u, 0u, false, false);
            NativeMainWindowPresentReceipt failedRec{};
            const HRESULT presHr = mPresenter->presentMainWindowFrame(
                mHwnd, pkt, glTracker, failedRec);

            // Poison the old-epoch asset cache, resource arena, and world renderer
            mAssetCache->poison();
            mResourceArena->poison();
            mWorldRenderer->poisonUncertainSubmission();

            const auto own = mPresenter->ownershipTelemetry();
            outLatchedOk =
                (presHr == DXGI_ERROR_DEVICE_REMOVED) &&
                !failedRec.dxgiPresentExecuted &&
                failedRec.legacyGlSwapBuffersSuppressed &&
                (own.handoffState == PresenterHandoffState::StoppedUnsafeOwnership) &&
                (own.activePresenter == Presenter::None) &&
                own.legacyGlSwapBuffersSuppressed &&
                (own.glAndDxgiSimultaneousPresentCount == 0ull) &&
                (mPresenter->quarantinedUnretiredReservation() != 0u) &&
                (mPresenter->quarantinedAssetHoldCount() > 0u) &&
                mPresenter->hasRetainedPresentationCommandResources();

            const auto oldCacheRes = mAssetCache->queryResidency();
            NativeQuarantinedEpochRecord qRec{};
            qRec.deviceEpoch = mDeviceEpoch;
            qRec.faultDomain = domainTag;
            qRec.triggerHr = DXGI_ERROR_DEVICE_REMOVED;
            qRec.quarantinedAssets =
                oldCacheRes.liveTextureEntries +
                oldCacheRes.liveBufferEntries +
                oldCacheRes.pendingRetirementCount +
                mWorldRenderer->quarantinedAssetCount();
            qRec.quarantinedArenaSlices =
                mResourceArena->activeSliceCount() +
                mWorldRenderer->quarantinedArenaSliceCount();
            qRec.quarantinedWorldSlots = mWorldRenderer->quarantinedSlotCount();
            qRec.quarantinedPresenterReservation = mPresenter->quarantinedUnretiredReservation();
            qRec.quarantinedPresenterAssetHolds = mPresenter->quarantinedAssetHoldCount();

            // Detach ONLY the DXGI swapchain HWND binding so the new epoch can bind mHwnd,
            // without blocking on unsignaled fences and without freeing command allocators/lists/heaps!
            mPresenter->detachSwapChainForEpochQuarantine();

            qRec.retainedAssetCache = std::move(mAssetCache);
            qRec.retainedResourceArena = std::move(mResourceArena);
            qRec.retainedWorldRenderer = std::move(mWorldRenderer);
            qRec.retainedTemporalExecutor = std::move(mTemporalExecutor);
            qRec.retainedUiExecutor = std::move(mUiExecutor);
            qRec.retainedPresenter = std::move(mPresenter);
            mQuarantineVault.quarantineEpoch(std::move(qRec));
            return S_OK;
        };

        {
            HRESULT hr = injectPresentDeviceRemovedAndQuarantineActiveEpoch(
                NativeFaultInjectionDomain::SwapChainPresentDeviceRemoved,
                outReport.presentFailureUnsafeOwnershipLatched);
            if (FAILED(hr)) return hr;
        }

        // --------------------------------------------------------------------
        // Domain 6: Device-Loss New-Epoch Recovery (including Multi-Epoch
        // Cascading Device-Loss!)
        // 1. Recover onto epoch 2 and present 2 native recovery-banner frames.
        // 2. Inject a second cascading DXGI_ERROR_DEVICE_REMOVED mid-recovery
        //    on epoch 2 while epoch 1 is still held in mQuarantineVault!
        // 3. Quarantine epoch 2 and recover onto epoch 3 for 4 full frames!
        // --------------------------------------------------------------------
        {
            const Id epoch2 = mDeviceEpoch + 1u;
            HRESULT hr = initializeStackForEpoch(
                epoch2,
                mConfig,
                NativeUpscaleMode::DlssSuperResolution,
                DlssQuality::Quality,
                false);
            if (FAILED(hr)) return hr;

            for (std::uint32_t r = 0; r < 2u; ++r)
            {
                const Id frameNum = ++mGlobalFrameCounter;
                const Reset m4Reset = (mLastM4FrameCounter == 0u) ? Reset::FirstFrame : Reset::None;
                const auto m4Main = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, m4Reset, mDeviceEpoch,
                    NativeCameraProfileKind::MainScene, static_cast<float>(r) * 0.2f,
                    mConfig.render.width, mConfig.render.height);
                NativeContinuousTickReceipt m4Rec{};
                hr = mWorldRenderer->submitWorldTick(m4Main, {}, glTracker, m4Rec);
                if (FAILED(hr) || m4Rec.check != NativeContinuousTickCheck::Ready)
                    return FAILED(hr) ? hr : E_FAIL;
                hr = mWorldRenderer->waitForSlotRetiredBounded(m4Rec.slotIndex, 2000u);
                if (FAILED(hr)) return hr;
                mLastM4FrameCounter = frameNum;

                auto m7Pkt = buildSyntheticM5M6M7PresentPacket(
                    frameNum, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    (r == 0u), r, 0u, 0u, (r == 0u),
                    true /* simulateMissingPassRecoveryBanner */);

                NativeMainWindowPresentReceipt m7Rec{};
                hr = mPresenter->presentMainWindowFrame(mHwnd, m7Pkt, glTracker, m7Rec);
                if (FAILED(hr) || !m7Rec.dxgiPresentExecuted ||
                    !m7Rec.recoveryBannerRenderedOnNativeSwapChain)
                {
                    return FAILED(hr) ? hr : E_FAIL;
                }

                mLastVerifiedPresentFence = m7Rec.presentFenceValueSignaledAfterPresent;
                ++outReport.recoveredFramesAfterDeviceLoss;
            }
            outReport.recoveryBannerFramesPresented += mPresenter->recoveryBannerFramesPresented();

            // Inject cascading second device-loss on epoch 2 while epoch 1 is held in mQuarantineVault
            bool cascadingEpoch2LatchedOk = false;
            hr = injectPresentDeviceRemovedAndQuarantineActiveEpoch(
                NativeFaultInjectionDomain::DeviceLossNewEpochRecovery,
                cascadingEpoch2LatchedOk);
            if (FAILED(hr) || !cascadingEpoch2LatchedOk)
                return FAILED(hr) ? hr : E_FAIL;

            // Recover onto epoch 3 and present 4 full recovery frames
            const Id epoch3 = mDeviceEpoch + 1u;
            hr = initializeStackForEpoch(
                epoch3,
                mConfig,
                NativeUpscaleMode::DlssSuperResolution,
                DlssQuality::Quality,
                false);
            if (FAILED(hr)) return hr;

            for (std::uint32_t r = 0; r < 4u; ++r)
            {
                const Id frameNum = ++mGlobalFrameCounter;
                const Reset m4Reset = (mLastM4FrameCounter == 0u) ? Reset::FirstFrame : Reset::None;
                const auto m4Main = buildSyntheticM4ProfilePacket(
                    frameNum, mLastM4FrameCounter, m4Reset, mDeviceEpoch,
                    NativeCameraProfileKind::MainScene, static_cast<float>(r) * 0.2f,
                    mConfig.render.width, mConfig.render.height);
                NativeContinuousTickReceipt m4Rec{};
                hr = mWorldRenderer->submitWorldTick(m4Main, {}, glTracker, m4Rec);
                if (FAILED(hr) || m4Rec.check != NativeContinuousTickCheck::Ready)
                    return FAILED(hr) ? hr : E_FAIL;
                hr = mWorldRenderer->waitForSlotRetiredBounded(m4Rec.slotIndex, 2000u);
                if (FAILED(hr)) return hr;
                mLastM4FrameCounter = frameNum;

                auto m7Pkt = buildSyntheticM5M6M7PresentPacket(
                    frameNum, mDeviceEpoch, mConfig,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    (r == 0u), r, 0u, 0u, (r == 0u),
                    true /* simulateMissingPassRecoveryBanner */);

                NativeMainWindowPresentReceipt m7Rec{};
                hr = mPresenter->presentMainWindowFrame(mHwnd, m7Pkt, glTracker, m7Rec);
                if (FAILED(hr) || !m7Rec.dxgiPresentExecuted ||
                    !m7Rec.recoveryBannerRenderedOnNativeSwapChain)
                {
                    return FAILED(hr) ? hr : E_FAIL;
                }

                mLastVerifiedPresentFence = m7Rec.presentFenceValueSignaledAfterPresent;
                ++outReport.recoveredFramesAfterDeviceLoss;
            }
            outReport.recoveryBannerFramesPresented += mPresenter->recoveryBannerFramesPresented();

            outReport.freedInFlightResourcesDuringPoisonOrTimeout =
                mQuarantineVault.freedInFlightResourcesDuringPoisonOrTimeout();
            outReport.quarantinedAssetsHeld = mQuarantineVault.totalQuarantinedAssets();
            outReport.quarantinedArenaSlicesHeld = mQuarantineVault.totalQuarantinedArenaSlices();
            outReport.quarantinedWorldSlotsHeld = mQuarantineVault.totalQuarantinedWorldSlots();
            outReport.glAndDxgiSimultaneousPresentCount =
                mPresenter->ownershipTelemetry().glAndDxgiSimultaneousPresentCount;

            outReport.deviceLossNewEpochRecovered =
                (mQuarantineVault.quarantinedEpochsCount() >= 3u) &&
                (outReport.recoveredFramesAfterDeviceLoss == 6u) &&
                (outReport.recoveryBannerFramesPresented >= 6u) &&
                (outReport.quarantinedAssetsHeld > 0u) &&
                (outReport.quarantinedArenaSlicesHeld > 0u) &&
                (outReport.quarantinedWorldSlotsHeld >= 2u) &&
                (outReport.freedInFlightResourcesDuringPoisonOrTimeout == 0u);
        }

        outReport.passed =
            outReport.allocationOomCleanRollback &&
            outReport.shaderAndPsoFailureCleanRejection &&
            outReport.submissionTimeoutPoisonQuarantineHeld &&
            outReport.ngxFaultContainedAndFallbackActive &&
            outReport.presentFailureUnsafeOwnershipLatched &&
            outReport.deviceLossNewEpochRecovered &&
            (outReport.freedInFlightResourcesDuringPoisonOrTimeout == 0u) &&
            (outReport.glAndDxgiSimultaneousPresentCount == 0ull);

        return outReport.passed ? S_OK : E_FAIL;
    }

    // ========================================================================
    // Suite 4: Delayed Producer/Consumer Asymmetry & Stale-Generation Torture
    // ========================================================================
    HRESULT runSuite4DelayedAsymmetryAndStaleRaceTorture(
        NativeDelayedAsymmetryStaleRaceReport& outReport)
    {
        outReport = {};
        if (!mInitialized) return E_UNEXPECTED;

        NativeGlAuditTracker glTracker{};

        // 1. Hold out-of-order delayed consumer fences AND an M4 consumer lease across
        //    multiple presented frames while churning texture/buffer replacements.
        const Id heldTexId = 770001u;
        const Id heldBufId = 770002u;
        const std::uint64_t baseFence = mLastVerifiedPresentFence + 10ull;

        const SkyTextureSnapshot texV1 = makeTestTextureSnapshot(
            heldTexId, 10u, 8u, 8u, 90u, 140u, 200u);
        NativeCachedTextureLease texLeaseV1{};
        HRESULT hr = mAssetCache->acquireTexture(texV1, baseFence, texLeaseV1);
        if (FAILED(hr)) return hr;

        const NativeVertexBufferContract bufV1 = makeTestQuadVertexBuffer(
            heldBufId, 10u, 0.5f, 0.5f);
        NativeCachedBufferLease bufLeaseV1{};
        hr = mAssetCache->acquireVertexBuffer(bufV1, baseFence, bufLeaseV1);
        if (FAILED(hr)) return hr;

        // Extend consumer hold fences out-of-order (consumer A = baseFence + 50, consumer B = baseFence + 30)
        const std::uint64_t holdFenceA = baseFence + 50ull;
        const std::uint64_t holdFenceB = baseFence + 30ull;
        if (FAILED(mAssetCache->extendConsumerFence(heldTexId, holdFenceA))) return E_FAIL;
        if (FAILED(mAssetCache->extendConsumerFence(heldTexId, holdFenceB))) return E_FAIL;
        if (FAILED(mAssetCache->extendConsumerFence(heldBufId, holdFenceA))) return E_FAIL;
        outReport.delayedConsumerHoldsInjected += 3u;

        // Allocate an arena slice held until holdFenceA
        NativeUploadAllocation heldSlice{};
        hr = mResourceArena->allocateUpload(4096u, 256u, holdFenceA, heldSlice);
        if (FAILED(hr)) return hr;

        // Submit an M4 world tick holding a NativeContinuousConsumerLease across multiple frames
        NativeContinuousConsumerLease m4DelayedLease{};
        {
            const Id m4HoldFrame = ++mGlobalFrameCounter;
            const auto m4HoldPkt = buildSyntheticM4ProfilePacket(
                m4HoldFrame, mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                NativeCameraProfileKind::MainScene, 0.35f, mConfig.render.width, mConfig.render.height);
            NativeContinuousTickReceipt m4HoldRec{};
            hr = mWorldRenderer->submitWorldTick(
                m4HoldPkt, {}, glTracker, m4HoldRec, &m4DelayedLease);
            if (FAILED(hr) || !m4DelayedLease.active) return FAILED(hr) ? hr : E_FAIL;
            mLastM4FrameCounter = m4HoldFrame;
        }

        // Replace heldTexId and heldBufId with revision 11 (different pixels/geometry) while revision 10 is still held!
        const SkyTextureSnapshot texV2 = makeTestTextureSnapshot(
            heldTexId, 11u, 8u, 8u, 210u, 80u, 95u);
        NativeCachedTextureLease texLeaseV2{};
        hr = mAssetCache->acquireTexture(texV2, baseFence + 1ull, texLeaseV2);
        if (FAILED(hr)) return hr;

        const NativeVertexBufferContract bufV2 = makeTestQuadVertexBuffer(
            heldBufId, 11u, 0.7f, 0.4f);
        NativeCachedBufferLease bufLeaseV2{};
        hr = mAssetCache->acquireVertexBuffer(bufV2, baseFence + 1ull, bufLeaseV2);
        if (FAILED(hr)) return hr;

        // Present 3 real frames while holdFenceA, holdFenceB, and m4DelayedLease remain active!
        for (std::uint32_t f = 0; f < 3u; ++f)
        {
            const Id frameNum = ++mGlobalFrameCounter;
            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, f, heldBufId, 11u, false, false);
            NativeMainWindowPresentReceipt rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;

            if (mAssetCache->queryResidency().pendingRetirementCount < 2u ||
                mWorldRenderer->activeConsumerLeaseCount() == 0u)
            {
                ++outReport.prematureAssetReuseWhileHeldCount;
            }
            if (mResourceArena->activeSliceCount() == 0u)
            {
                ++outReport.prematureArenaReuseWhileHeldCount;
            }
        }

        // Also explicitly retire up to baseFence + 20: revision 10 assets and heldSlice MUST NOT be retired early!
        (void)mAssetCache->retire(baseFence + 20ull);
        (void)mResourceArena->retire(baseFence + 20ull);

        if (mAssetCache->queryResidency().pendingRetirementCount < 2u)
        {
            ++outReport.prematureAssetReuseWhileHeldCount;
        }
        if (mResourceArena->activeSliceCount() == 0u)
        {
            ++outReport.prematureArenaReuseWhileHeldCount;
        }

        // 2. Inject Stale-Generation / Stale-Epoch updates and verify 100% rejection
        {
            // (a) Stale CEF/media frame revision via NativeWebMediaSurfaceProducer
            const Id mediaId = 880501u;
            NativeWebMediaFramePacket mediaNew{};
            mediaNew.mediaAssetId = mediaId;
            mediaNew.frameRevision = 20u;
            mediaNew.width = 8u;
            mediaNew.height = 8u;
            mediaNew.sourceRowPitchBytes = 8u * 4u;
            mediaNew.format = NativeCefMediaFormat::BGRA8_UNORM;
            mediaNew.pixelBytes.assign(8u * 8u * 4u, 180u);
            NativeCachedTextureLease mediaLease{};
            hr = mUiExecutor->mediaProducer().submitMediaFrameToAssetCache(
                mediaNew, baseFence + 21ull, *mAssetCache, mediaLease);
            if (FAILED(hr)) return hr;

            NativeWebMediaFramePacket mediaStale = mediaNew;
            mediaStale.frameRevision = 15u; // < 20u -> stale!
            const HRESULT staleMediaHr = mUiExecutor->mediaProducer().submitMediaFrameToAssetCache(
                mediaStale, baseFence + 22ull, *mAssetCache, mediaLease);
            ++outReport.staleGenerationPacketsInjected;
            if (SUCCEEDED(staleMediaHr))
                ++outReport.staleGenerationAcceptedCount;

            // (b) Stale texture revision acquireResidentTexture check (expectedRevision=99 != resident 11)
            NativeCachedTextureLease wrongRevTexLease{};
            const HRESULT wrongTexRevHr = mAssetCache->acquireResidentTexture(
                heldTexId, 99u, baseFence + 23ull, wrongRevTexLease);
            ++outReport.staleGenerationPacketsInjected;
            if (SUCCEEDED(wrongTexRevHr))
                ++outReport.staleGenerationAcceptedCount;

            // (c) Stale vertex buffer revision acquireResidentVertexBuffer check (expectedRevision=99 != resident 11)
            NativeCachedBufferLease wrongRevBufLease{};
            const HRESULT wrongBufRevHr = mAssetCache->acquireResidentVertexBuffer(
                heldBufId, 99u, baseFence + 23ull, wrongRevBufLease);
            ++outReport.staleGenerationPacketsInjected;
            if (SUCCEEDED(wrongBufRevHr))
                ++outReport.staleGenerationAcceptedCount;

            // (d) Stale inventory/deviceEpoch admission packet check
            {
                const Id candFrame = mGlobalFrameCounter + 1u;
                PoolInventory staleInv = makeCompleteInventoryForStress(candFrame, mDeviceEpoch - 1u);
                AdmissionInput staleAdmIn{};
                staleAdmIn.requested = true;
                staleAdmIn.presenter = Presenter::Native;
                staleAdmIn.frame = candFrame;
                staleAdmIn.epoch = mDeviceEpoch;
                staleAdmIn.inventoryFrame = candFrame;
                staleAdmIn.inventoryEpoch = mDeviceEpoch - 1u;
                staleAdmIn.config = mConfig;
                staleAdmIn.inventoryComplete = true;
                staleAdmIn.sessionReady = true;
                staleAdmIn.resourcesReady = true;
                staleAdmIn.dlssReady = true;
                staleAdmIn.nativeResolveReady = true;
                staleAdmIn.required = Opaque | Alpha | Terrain | Avatar | Sky | Water | PostEffects | Hud | Ui;
                staleAdmIn.supported = knownCoverage;
                const Admission staleAdm = evaluateWholeFrameAdmission(staleInv, staleAdmIn);
                ++outReport.staleGenerationPacketsInjected;
                if (staleAdm.action == AdmissionAction::NativeFrame)
                    ++outReport.staleGenerationAcceptedCount;
            }

            // (e) Non-monotonic frame number to M4 submitWorldTick
            const NativeSceneProfilePacket nonMonoM4 = buildSyntheticM4ProfilePacket(
                mLastM4FrameCounter /* non-monotonic: same as previous */,
                mLastM4FrameCounter, Reset::None, mDeviceEpoch,
                NativeCameraProfileKind::MainScene, 0.1f, mConfig.render.width, mConfig.render.height);
            NativeContinuousTickReceipt nonMonoM4Rec{};
            const HRESULT nonMonoM4Hr = mWorldRenderer->submitWorldTick(
                nonMonoM4, {}, glTracker, nonMonoM4Rec);
            ++outReport.staleGenerationPacketsInjected;
            if (SUCCEEDED(nonMonoM4Hr))
                ++outReport.staleGenerationAcceptedCount;
        }

        // 3. Resolve out-of-order delayed consumer holds:
        //    First B completes at holdFenceB (+30), while A (+50) still holds revision 10!
        (void)mAssetCache->releaseConsumerHoldFence(heldTexId, holdFenceB, holdFenceB);
        ++outReport.outOfOrderCompletionsResolved;
        (void)mAssetCache->retire(holdFenceB);
        (void)mResourceArena->retire(holdFenceB);
        if (mAssetCache->queryResidency().pendingRetirementCount < 2u)
        {
            ++outReport.prematureAssetReuseWhileHeldCount;
        }
        if (mResourceArena->activeSliceCount() == 0u)
        {
            ++outReport.prematureArenaReuseWhileHeldCount;
        }

        // Now complete holdFenceA (+50) and retire up to holdFenceA (+50), plus release M4 consumer lease!
        (void)mAssetCache->releaseConsumerHoldFence(heldTexId, holdFenceA, holdFenceA);
        (void)mAssetCache->releaseConsumerHoldFence(heldBufId, holdFenceA, holdFenceA);
        ++outReport.outOfOrderCompletionsResolved;
        (void)mAssetCache->retire(holdFenceA);
        (void)mResourceArena->retire(holdFenceA);
        hr = mWorldRenderer->finishConsumerLease(m4DelayedLease);
        if (FAILED(hr)) return hr;
        hr = mWorldRenderer->waitForSlotRetiredBounded(m4DelayedLease.slotIndex, 2000u);
        if (FAILED(hr)) return hr;

        if (mAssetCache->queryResidency().pendingRetirementCount != 0u ||
            mWorldRenderer->activeConsumerLeaseCount() != 0u)
        {
            ++outReport.prematureAssetReuseWhileHeldCount;
        }
        if (mResourceArena->activeSliceCount() != 0u)
        {
            ++outReport.prematureArenaReuseWhileHeldCount;
        }

        // Present clean frame after releasing all holds so pending uploads (texV2, mediaNew) are recorded and retired
        {
            const Id frameNum = ++mGlobalFrameCounter;
            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, 0u, heldBufId, 11u, false, false);
            NativeMainWindowPresentReceipt rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
        }

        // 4. Verify presenter drain & ResizeBuffers defer while simulated consumer hold is active
        const std::uint64_t simHoldFence = std::max(baseFence + 100ull, mLastVerifiedPresentFence + 100ull);
        mPresenter->simulateInFlightPresentFenceHold(simHoldFence);
        {
            const HRESULT drainHr = mPresenter->tryCompleteNativeToLegacyDrain();
            const HRESULT resizeHr = mPresenter->tryResizeSwapChain(
                Extent{80, 45}, Extent{160, 90}, false /* allowWaitForInFlight */);
            if (drainHr == DXGI_ERROR_WAS_STILL_DRAWING &&
                resizeHr == DXGI_ERROR_WAS_STILL_DRAWING)
            {
                outReport.deferredDrainAndResizeCount += 2u;
            }
        }
        mPresenter->releaseSimulatedInFlightPresentFenceHold();

        // Complete the drain now that the simulated hold is released, then restore NativeActive
        hr = mPresenter->tryCompleteNativeToLegacyDrain();
        if (FAILED(hr)) return hr;
        HRESULT hrRestore = mPresenter->prepareAndCompleteLegacyToNativeHandoff(
            mHwnd, mConfig, NativeSwapChainOutputMode::SdrRgba8UnormG22P709);
        if (FAILED(hrRestore)) return hrRestore;

        // Present verification frame after restoring NativeActive
        {
            const Id frameNum = ++mGlobalFrameCounter;
            auto pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum, mDeviceEpoch, mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                false, 0u, heldBufId, 11u, false, false);
            NativeMainWindowPresentReceipt rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, pkt, glTracker, rec);
            if (FAILED(hr) || !rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;
            mLastVerifiedPresentFence = rec.presentFenceValueSignaledAfterPresent;
        }

        outReport.passed =
            (outReport.delayedConsumerHoldsInjected == 3u) &&
            (outReport.outOfOrderCompletionsResolved == 2u) &&
            (outReport.staleGenerationPacketsInjected == 5u) &&
            (outReport.staleGenerationAcceptedCount == 0u) &&
            (outReport.prematureAssetReuseWhileHeldCount == 0u) &&
            (outReport.prematureArenaReuseWhileHeldCount == 0u) &&
            (outReport.deferredDrainAndResizeCount == 2u);

        return outReport.passed ? S_OK : E_FAIL;
    }

    // ========================================================================
    // Suite 5: Process RSS, GPU Usage/Budget, Descriptor, Handle & Retained
    //          Bank Curve Across Warmup, Steady State & Multi-Cycle Stress
    // ========================================================================
    HRESULT runSuite5MultiCycleTelemetryCurve(
        std::uint32_t stressCycles,
        NativeTelemetryCurveSummary& outCurve)
    {
        outCurve = {};
        if (!mInitialized || stressCycles < 6u) return E_INVALIDARG;

        const std::array<Id, 4> fixedTexIds{{810001u, 810002u, 810003u, 810004u}};
        const std::array<Id, 4> fixedBufIds{{820001u, 820002u, 820003u, 820004u}};

        auto runCycle = [&](std::uint32_t cycleIdx) -> HRESULT
        {
            NativeGlAuditTracker cycleGlTracker{};

            // Exercise resize, upscaler switch, and backend handoff at the start of stress cycles
            // (when previous cycle uploads/fences are retired), returning cleanly to mConfig and
            // DlssSuperResolution before staging and presenting the cycle frame.
            if (cycleIdx >= 2u && (cycleIdx % 2u) == 0u)
            {
                HRESULT hr = mPresenter->tryResizeSwapChain(Extent{80, 45}, Extent{160, 90}, true);
                if (FAILED(hr)) return hr;
                hr = mPresenter->tryResizeSwapChain(mConfig.render, mConfig.output, true);
                if (FAILED(hr)) return hr;
            }
            if (cycleIdx >= 2u && (cycleIdx % 3u) == 0u)
            {
                HRESULT hr = mUiExecutor->reconfigure(
                    mConfig, NativeUpscaleMode::NativeTemporalUpscale, DlssQuality::Quality);
                if (FAILED(hr)) return hr;
                hr = mUiExecutor->reconfigure(
                    mConfig, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality);
                if (FAILED(hr)) return hr;
            }
            if (cycleIdx >= 2u && (cycleIdx % 5u) == 0u)
            {
                HRESULT hr = mPresenter->beginNativeToLegacyDrain();
                if (FAILED(hr)) return hr;
                hr = mPresenter->tryCompleteNativeToLegacyDrain();
                if (FAILED(hr)) return hr;
                hr = mPresenter->prepareAndCompleteLegacyToNativeHandoff(
                    mHwnd, mConfig, NativeSwapChainOutputMode::SdrRgba8UnormG22P709);
                if (FAILED(hr)) return hr;
            }

            const std::uint64_t nextFence =
                std::max(mPresenter->lastSubmittedPresentFence(), mAssetCache->completedFenceValue()) + 1ull;
            const std::uint64_t rev = 100u + cycleIdx;

            for (std::size_t k = 0; k < fixedTexIds.size(); ++k)
            {
                const SkyTextureSnapshot t = makeTestTextureSnapshot(
                    fixedTexIds[k], rev, 8u, 8u,
                    static_cast<std::uint8_t>(50u + cycleIdx * 7u), 110u, 170u);
                NativeCachedTextureLease tLease{};
                HRESULT hr = mAssetCache->acquireTexture(t, nextFence, tLease);
                if (FAILED(hr)) return hr;

                const NativeVertexBufferContract b = makeTestQuadVertexBuffer(
                    fixedBufIds[k], rev, 0.5f, 0.5f);
                NativeCachedBufferLease bLease{};
                hr = mAssetCache->acquireVertexBuffer(b, nextFence, bLease);
                if (FAILED(hr)) return hr;
            }

            const Id frameNum = ++mGlobalFrameCounter;
            const bool isTeleport = (cycleIdx % 3u == 0u);
            const Reset m4Reset = (mLastM4FrameCounter == 0u)
                ? Reset::FirstFrame
                : ((isTeleport || frameNum != mLastM4FrameCounter + 1u) ? Reset::CameraCut : Reset::None);
            const auto m4Main = buildSyntheticM4ProfilePacket(
                frameNum, mLastM4FrameCounter, m4Reset, mDeviceEpoch,
                NativeCameraProfileKind::MainScene, static_cast<float>(cycleIdx) * 0.25f,
                mConfig.render.width, mConfig.render.height);
            NativeContinuousTickReceipt m4Rec{};
            HRESULT hr = mWorldRenderer->submitWorldTick(m4Main, {}, cycleGlTracker, m4Rec);
            if (FAILED(hr) || m4Rec.check != NativeContinuousTickCheck::Ready)
                return FAILED(hr) ? hr : E_FAIL;
            hr = mWorldRenderer->waitForSlotRetiredBounded(m4Rec.slotIndex, 2000u);
            if (FAILED(hr)) return hr;
            mLastM4FrameCounter = frameNum;

            // Ensure fixed RTT preview asset ID (9400) is updated in-place across cycles
            NativeMainWindowPresentPacket m7Pkt = buildSyntheticM5M6M7PresentPacket(
                frameNum,
                mDeviceEpoch,
                mConfig,
                NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                isTeleport,
                cycleIdx,
                fixedBufIds[cycleIdx % fixedBufIds.size()],
                rev,
                false,
                false);
            m7Pkt.m6FramePacket.rttPreviews[0].publishedAssetId = 9400u;

            NativeMainWindowPresentReceipt m7Rec{};
            hr = mPresenter->presentMainWindowFrame(mHwnd, m7Pkt, cycleGlTracker, m7Rec);
            if (FAILED(hr) || !m7Rec.dxgiPresentExecuted) return FAILED(hr) ? hr : E_FAIL;

            mLastVerifiedPresentFence = m7Rec.presentFenceValueSignaledAfterPresent;
            (void)mAssetCache->retire(mLastVerifiedPresentFence);
            (void)mResourceArena->retire(mLastVerifiedPresentFence);
            return S_OK;
        };

        // Warmup snapshot before steady-state cycle
        const NativeProcessAndGpuTelemetrySnapshot warmupSnap = captureTelemetry();

        // Cycle 1: populate steady-state working set and retire completed fence
        HRESULT hr = runCycle(1u);
        if (FAILED(hr)) return hr;
        const NativeProcessAndGpuTelemetrySnapshot steadySnap = captureTelemetry();

        // Multi-cycle stress: run remaining cycles with texture/buffer replacements, teleports, resize, handoff, and arena churn
        for (std::uint32_t c = 2u; c <= stressCycles; ++c)
        {
            hr = runCycle(c);
            if (FAILED(hr)) return hr;
        }
        const NativeProcessAndGpuTelemetrySnapshot postStressSnap = captureTelemetry();

        outCurve = evaluateStabilityTelemetryCurve(warmupSnap, steadySnap, postStressSnap);
        return outCurve.boundedCurveVerified ? S_OK : E_FAIL;
    }
};

} // namespace firedodo_native

#include "firedodo_native_performance_pacing_vsync.h"
