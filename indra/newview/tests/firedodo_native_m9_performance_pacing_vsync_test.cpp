// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 Pipeline — Milestone 9 (M9) Verification & Benchmark Harness:
// Performance, Frame Pacing, Low-Overhead Telemetry, VSync-Off Tearing Control,
// Foreground/Background Throttling & Six High-Impact D3D12 Optimizations

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

#include "../firedodo_native_performance_pacing_vsync.h"

namespace
{
using namespace firedodo_native;

int gFailures = 0;

void checkImpl(bool cond, const char* expr, const char* file, int line)
{
    if (!cond)
    {
        std::cerr << "[FAIL] " << file << ":" << line << " (" << expr << ")\n";
        ++gFailures;
    }
}

#define CHECK(expr) checkImpl(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

LRESULT CALLBACK m9TestWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

struct ScopedTestWindow
{
    HINSTANCE hInstance = nullptr;
    ATOM classAtom = 0;
    HWND hwnd = nullptr;

    bool create(std::uint32_t width, std::uint32_t height)
    {
        hInstance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = m9TestWndProc;
        wc.hInstance = hInstance;
        wc.lpszClassName = L"FiredodoNativeM9PerfPacingTestWindowClass";
        classAtom = RegisterClassExW(&wc);

        RECT r{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        hwnd = CreateWindowExW(
            0,
            wc.lpszClassName,
            L"Firedodo M9 Performance, Pacing & VSync-Off Test",
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            r.right - r.left,
            r.bottom - r.top,
            nullptr,
            nullptr,
            hInstance,
            nullptr);
        if (hwnd)
        {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            UpdateWindow(hwnd);
        }
        return hwnd != nullptr;
    }

    ~ScopedTestWindow()
    {
        if (hwnd)
        {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        if (classAtom)
        {
            UnregisterClassW(L"FiredodoNativeM9PerfPacingTestWindowClass", hInstance);
            classAtom = 0;
        }
    }
};

void writeJsonPacingStats(std::ofstream& out, const char* indent, const NativeFramePacingStatistics& s)
{
    out << indent << "{\n"
        << indent << "  \"frameCount\": " << s.frameCount << ",\n"
        << indent << "  \"meanUs\": " << s.meanUs << ",\n"
        << indent << "  \"medianUs\": " << s.medianUs << ",\n"
        << indent << "  \"p95Us\": " << s.p95Us << ",\n"
        << indent << "  \"p99Us\": " << s.p99Us << ",\n"
        << indent << "  \"minUs\": " << s.minUs << ",\n"
        << indent << "  \"maxUs\": " << s.maxUs << ",\n"
        << indent << "  \"hitchCount\": " << s.hitchCount << ",\n"
        << indent << "  \"hitchThresholdUs\": " << s.hitchThresholdUs << ",\n"
        << indent << "  \"maxHitchUs\": " << s.maxHitchUs << ",\n"
        << indent << "  \"inputToPresentMeanUs\": " << s.inputToPresentMeanUs << ",\n"
        << indent << "  \"inputToPresentMedianUs\": " << s.inputToPresentMedianUs << ",\n"
        << indent << "  \"inputToPresentP95Us\": " << s.inputToPresentP95Us << ",\n"
        << indent << "  \"inputToPresentP99Us\": " << s.inputToPresentP99Us << ",\n"
        << indent << "  \"peakWorkingSetBytes\": " << s.peakWorkingSetBytes << ",\n"
        << indent << "  \"peakGpuLocalUsageBytes\": " << s.peakGpuLocalUsageBytes << "\n"
        << indent << "}";
}

void runCpuContractTests(NativeM9EndToEndReport& report)
{
    CHECK(NativePerformancePacingHarness::runCpuContractSuites(report));
    CHECK(report.cpuContractSuitesPassed);

    // Additional CPU edge-case tests:
    // 1. Empty frame samples -> valid() == false
    {
        const NativeFramePacingStatistics emptyStats =
            computeFramePacingStatistics({}, {}, 0ull, 0ull, 2.0);
        CHECK(!emptyStats.valid());
        CHECK(emptyStats.frameCount == 0u);
    }

    // 2. Single-frame sample -> mean == median == p95 == p99 == min == max, 0 hitches
    {
        const NativeFramePacingStatistics singleStats =
            computeFramePacingStatistics({5000.0}, {5200.0}, 1024ull, 2048ull, 2.0);
        CHECK(singleStats.valid());
        CHECK(singleStats.frameCount == 1u);
        CHECK(singleStats.hitchCount == 0u);
        CHECK(singleStats.medianUs == 5000.0);
        CHECK(singleStats.inputToPresentMedianUs == 5200.0);
    }

    // 3. Invalid materialId (0) rejected by PersistentMaterialDescriptorCache
    {
        PersistentMaterialDescriptorCache cache;
        NativeMaterialDescriptorKey invalidKey{};
        invalidKey.materialId = 0u;
        std::array<ID3D12Resource*, 8> nullTex{};
        std::array<D3D12_SHADER_RESOURCE_VIEW_DESC, 8> nullSrv{};
        NativeMaterialDescriptorEntry entry{};
        CHECK(FAILED(cache.acquireMaterialTable(invalidKey, nullTex, nullSrv, 1u, entry)));
    }
}

void runGpuTests(NativeM9EndToEndReport& report, const std::string& reportPath)
{
    ScopedTestWindow wnd;
    CHECK(wnd.create(128u, 128u));
    if (!wnd.hwnd) return;

    const HRESULT hr = NativePerformancePacingHarness::runGpuSuites(wnd.hwnd, report);
    CHECK(SUCCEEDED(hr));
    CHECK(report.gpuExecutionSuitesPassed);
    CHECK(!report.adapterDescription.empty());

    // 1. Telemetry separation & per-stage attribution
    const auto& bench = report.benchmarkAndTelemetry;
    CHECK(bench.telemetrySeparatedAndLowOverhead);
    CHECK(bench.uninstrumentedNormalStats.valid());
    CHECK(bench.lowOverheadAttributedStats.valid());
    CHECK(bench.stageAttribution.allStagesPositiveAndFinite());
    CHECK(bench.stageAttribution.auxProducersGpuUs > 0.15);
    CHECK(bench.stageAttribution.computeSkinningAndHzbCullGpuUs > 0.15);
    CHECK(bench.stageAttribution.mainWorldRasterGpuUs > 0.15);
    CHECK(bench.stageAttribution.temporalUpscaleDlssGpuUs > 0.15);
    CHECK(bench.stageAttribution.uiHudAndPresentGpuUs > 0.15);

    // 2. Optimization 1: PersistentMaterialDescriptorCache
    CHECK(bench.optimizedSteadyStateDescriptorCopiesPerFrame == 0u);
    CHECK(bench.descriptorCacheSteadyStateHits > 0u);
    CHECK(bench.descriptorCacheInvalidationsVerified >= 1u);

    // 3. Optimization 2: Compute Skinning Once Per Frame into Pre-Skinned VB
    const auto& skin = report.computeSkinningReceipt;
    CHECK(skin.computeSkinningVerified);
    CHECK(skin.avatarCount == 4u);
    CHECK(skin.skinningComputeDispatchesPerAvatarPerFrame == 1u);
    CHECK(skin.totalDownstreamPassesConsumingPreSkinnedVb == 8u);
    CHECK(skin.baselineRedundantVertexSkinningPassesAvoided == 28u);
    CHECK(skin.nonZeroVelocityPixelCount > 0u);
    CHECK(skin.maxMeasuredVelocityMagnitudeUv > 0.01f);

    // 4. Optimization 3: Multi-Threaded Command List Recording & Single Batched Submit
    const auto& par = report.parallelRecordingReceipt;
    CHECK(par.parallelRecordingVerified);
    CHECK(par.concurrentExhaustionRecoveryVerified);
    CHECK(par.workerCount == 3u);
    CHECK(par.commandListsRecorded == 3u);
    CHECK(par.executeCommandListsCallsPerFrame == 1u);
    CHECK(par.distinctWorkerThreadIds >= 2u);

    // 5. Optimization 4: 3-Slot Ring-Buffered Async Readback (midFrameGpuDrainsPerTick == 0)
    const auto& asyncRb = report.asyncRingReadbackReport;
    CHECK(asyncRb.asyncRingReadbackVerified);
    CHECK(asyncRb.framesExecuted == 6u);
    CHECK(asyncRb.warmupFramesObserved == 2u);
    CHECK(asyncRb.retiredSlotResolvedFrames == 4u);
    CHECK(asyncRb.totalMidFrameGpuDrains == 0u);
    CHECK(asyncRb.unoccludedNameTagAlpha > asyncRb.occludedNameTagAlpha);
    CHECK(asyncRb.resolvedPickedPrimaryId != 0u);
    CHECK(asyncRb.resolvedPickedDomain != NativePickedDomain::None);

    // 6. Optimization 5: GPU Frustum + HZB Occlusion Culling & ExecuteIndirect
    const auto& hzb = report.gpuHzbIndirectCullReceipt;
    CHECK(hzb.gpuHzbIndirectCullingVerified);
    CHECK(hzb.totalCandidateInstances == 32u);
    CHECK(hzb.gpuVisibleIndirectDraws == 12u);
    CHECK(hzb.gpuHzbCulledInstances == 12u);
    CHECK(hzb.gpuFrustumCulledInstances == 8u);
    CHECK(hzb.hzbMipLevelsBuilt == 5u);
    CHECK(hzb.executeIndirectCallsIssued == 1u);
    CHECK(hzb.cpuOcclusionQueriesIssued == 0u);
    CHECK(hzb.renderedPixelsFromIndirectDraws > 0u);

    // 7. Optimization 6: Ordered 4x4 Bayer Dithered Screen-Door LOD Cross-Fade
    const auto& bayer = report.bayerDitherReceipt;
    CHECK(bayer.complementaryCoverage100Percent);
    CHECK(bayer.depthAndVelocityIntactAllSteps);
    CHECK(bayer.monotonicTransitionVerified);
    CHECK(bayer.alphaBlendOverdrawPixels == 0u);
    CHECK(bayer.steps.size() == 5u);

    // 8. Baseline vs. M9 Optimized Benchmark Comparison
    CHECK(bench.allSixOptimizationsVerified);
    CHECK(bench.m9OptimizedStats.medianUs < bench.baselineUnoptimizedStats.medianUs);
    CHECK(bench.m9OptimizedStats.p95Us < bench.baselineUnoptimizedStats.p95Us);
    CHECK(bench.medianFrameTimeReductionPercent > 0.0);
    CHECK(bench.p95FrameTimeReductionPercent > 0.0);

    // 9. VSync-On vs. VSync-Off (Tearing) & FPS-Capped (60 / 120 FPS)
    const auto& pacing = report.swapChainPacingReport;
    CHECK(pacing.pacingComparisonVerified);
    CHECK(pacing.tearingSupportedByDxgi);
    CHECK(pacing.vsyncOnSyncInterval == 1u);
    CHECK(pacing.vsyncOnPresentFlags == 0u);
    CHECK(pacing.vsyncOffSyncInterval == 0u);
    CHECK(pacing.allowTearingFlagUsedWhenVsyncOff);
    CHECK(pacing.vsyncOffFasterThanVsyncOn);
    CHECK(pacing.vsyncOffLowerLatencyThanVsyncOn);
    CHECK(pacing.fpsCap60And120Honored);
    CHECK(pacing.glAndDxgiSimultaneousPresentCount == 0u);

    // 10. Foreground vs. Background Throttling
    const auto& focus = report.focusThrottlingReport;
    CHECK(focus.focusThrottlingVerified);
    CHECK(focus.backgroundFrameIntervalExpanded);
    CHECK(focus.backgroundProducersThrottledCleanly);
    CHECK(focus.foregroundRestoreImmediateAndClean);

    if (!reportPath.empty())
    {
        std::filesystem::path p(reportPath);
        if (p.has_parent_path())
        {
            std::filesystem::create_directories(p.parent_path());
        }
        std::ofstream out(reportPath, std::ios::out | std::ios::trunc | std::ios::binary);
        if (out.is_open())
        {
            out << std::fixed << std::setprecision(2);
            out << "{\n"
                << "  \"milestone\": \"M9_PerformancePacingAndVsyncOff\",\n"
                << "  \"adapterDescription\": \"" << report.adapterDescription << "\",\n"
                << "  \"cpuContractSuitesPassed\": " << (report.cpuContractSuitesPassed ? "true" : "false") << ",\n"
                << "  \"gpuExecutionSuitesPassed\": " << (report.gpuExecutionSuitesPassed ? "true" : "false") << ",\n"
                << "  \"benchmarkAndTelemetry\": {\n"
                << "    \"telemetrySeparatedAndLowOverhead\": " << (bench.telemetrySeparatedAndLowOverhead ? "true" : "false") << ",\n"
                << "    \"telemetryOverheadPercent\": " << bench.telemetryOverheadPercent << ",\n"
                << "    \"allSixOptimizationsVerified\": " << (bench.allSixOptimizationsVerified ? "true" : "false") << ",\n"
                << "    \"medianFrameTimeReductionPercent\": " << bench.medianFrameTimeReductionPercent << ",\n"
                << "    \"p95FrameTimeReductionPercent\": " << bench.p95FrameTimeReductionPercent << ",\n"
                << "    \"baselineDescriptorCopiesPerFrame\": " << bench.baselineDescriptorCopiesPerFrame << ",\n"
                << "    \"optimizedSteadyStateDescriptorCopiesPerFrame\": " << bench.optimizedSteadyStateDescriptorCopiesPerFrame << ",\n"
                << "    \"descriptorCacheSteadyStateHits\": " << bench.descriptorCacheSteadyStateHits << ",\n"
                << "    \"descriptorCacheInvalidationsVerified\": " << bench.descriptorCacheInvalidationsVerified << ",\n"
                << "    \"baselineVertexSkinningPassesPerAvatar\": " << bench.baselineVertexSkinningPassesPerAvatar << ",\n"
                << "    \"optimizedComputeSkinningDispatchesPerAvatar\": " << bench.optimizedComputeSkinningDispatchesPerAvatar << ",\n"
                << "    \"baselineExecuteCommandListsCallsPerFrame\": " << bench.baselineExecuteCommandListsCallsPerFrame << ",\n"
                << "    \"optimizedExecuteCommandListsCallsPerFrame\": " << bench.optimizedExecuteCommandListsCallsPerFrame << ",\n"
                << "    \"parallelWorkerThreadCount\": " << bench.parallelWorkerThreadCount << ",\n"
                << "    \"baselineMidFrameGpuDrainsPerTick\": " << bench.baselineMidFrameGpuDrainsPerTick << ",\n"
                << "    \"optimizedMidFrameGpuDrainsPerTick\": " << bench.optimizedMidFrameGpuDrainsPerTick << ",\n"
                << "    \"baselineCpuSubmittedDraws\": " << bench.baselineCpuSubmittedDraws << ",\n"
                << "    \"optimizedGpuVisibleIndirectDraws\": " << bench.optimizedGpuVisibleIndirectDraws << ",\n"
                << "    \"optimizedGpuHzbCulledInstances\": " << bench.optimizedGpuHzbCulledInstances << ",\n"
                << "    \"optimizedGpuFrustumCulledInstances\": " << bench.optimizedGpuFrustumCulledInstances << ",\n"
                << "    \"optimizedCpuOcclusionQueriesIssued\": " << bench.optimizedCpuOcclusionQueriesIssued << ",\n"
                << "    \"baselineAlphaBlendOverdrawPixels\": " << bench.baselineAlphaBlendOverdrawPixels << ",\n"
                << "    \"optimizedBayerDitherOverdrawPixels\": " << bench.optimizedBayerDitherOverdrawPixels << ",\n"
                << "    \"stageAttribution\": {\n"
                << "      \"auxProducersGpuUs\": " << bench.stageAttribution.auxProducersGpuUs << ",\n"
                << "      \"computeSkinningAndHzbCullGpuUs\": " << bench.stageAttribution.computeSkinningAndHzbCullGpuUs << ",\n"
                << "      \"mainWorldRasterGpuUs\": " << bench.stageAttribution.mainWorldRasterGpuUs << ",\n"
                << "      \"temporalUpscaleDlssGpuUs\": " << bench.stageAttribution.temporalUpscaleDlssGpuUs << ",\n"
                << "      \"uiHudAndPresentGpuUs\": " << bench.stageAttribution.uiHudAndPresentGpuUs << ",\n"
                << "      \"totalAttributedGpuUs\": " << bench.stageAttribution.totalAttributedGpuUs << ",\n"
                << "      \"auxProducersCpuUs\": " << bench.stageAttribution.auxProducersCpuUs << ",\n"
                << "      \"computeSkinningAndHzbCullCpuUs\": " << bench.stageAttribution.computeSkinningAndHzbCullCpuUs << ",\n"
                << "      \"mainWorldRasterCpuUs\": " << bench.stageAttribution.mainWorldRasterCpuUs << ",\n"
                << "      \"temporalUpscaleDlssCpuUs\": " << bench.stageAttribution.temporalUpscaleDlssCpuUs << ",\n"
                << "      \"uiHudAndPresentCpuUs\": " << bench.stageAttribution.uiHudAndPresentCpuUs << ",\n"
                << "      \"totalAttributedCpuUs\": " << bench.stageAttribution.totalAttributedCpuUs << ",\n"
                << "      \"gpuTimestampFrequencyHz\": " << bench.stageAttribution.gpuTimestampFrequencyHz << ",\n"
                << "      \"resolvedTimestampSamples\": " << bench.stageAttribution.resolvedTimestampSamples << ",\n"
                << "      \"midFrameTimestampStalls\": " << bench.stageAttribution.midFrameTimestampStalls << "\n"
                << "    },\n"
                << "    \"uninstrumentedNormalStats\": \n";
            writeJsonPacingStats(out, "    ", bench.uninstrumentedNormalStats);
            out << ",\n    \"lowOverheadAttributedStats\": \n";
            writeJsonPacingStats(out, "    ", bench.lowOverheadAttributedStats);
            out << ",\n    \"baselineUnoptimizedStats\": \n";
            writeJsonPacingStats(out, "    ", bench.baselineUnoptimizedStats);
            out << ",\n    \"m9OptimizedStats\": \n";
            writeJsonPacingStats(out, "    ", bench.m9OptimizedStats);
            out << "\n  },\n"
                << "  \"optimization2ComputeSkinning\": {\n"
                << "    \"computeSkinningVerified\": " << (skin.computeSkinningVerified ? "true" : "false") << ",\n"
                << "    \"avatarCount\": " << skin.avatarCount << ",\n"
                << "    \"verticesSkinnedPerAvatar\": " << skin.verticesSkinnedPerAvatar << ",\n"
                << "    \"skinningComputeDispatchesPerAvatarPerFrame\": " << skin.skinningComputeDispatchesPerAvatarPerFrame << ",\n"
                << "    \"totalComputeSkinningDispatches\": " << skin.totalComputeSkinningDispatches << ",\n"
                << "    \"downstreamShadowCascadePassesConsumingVb\": " << skin.downstreamShadowCascadePassesConsumingVb << ",\n"
                << "    \"downstreamProjectorPassesConsumingVb\": " << skin.downstreamProjectorPassesConsumingVb << ",\n"
                << "    \"downstreamReflectionProbePassesConsumingVb\": " << skin.downstreamReflectionProbePassesConsumingVb << ",\n"
                << "    \"downstreamMainCameraMrtPassesConsumingVb\": " << skin.downstreamMainCameraMrtPassesConsumingVb << ",\n"
                << "    \"totalDownstreamPassesConsumingPreSkinnedVb\": " << skin.totalDownstreamPassesConsumingPreSkinnedVb << ",\n"
                << "    \"baselineRedundantVertexSkinningPassesAvoided\": " << skin.baselineRedundantVertexSkinningPassesAvoided << ",\n"
                << "    \"nonZeroVelocityPixelCount\": " << skin.nonZeroVelocityPixelCount << ",\n"
                << "    \"maxMeasuredVelocityMagnitudeUv\": " << skin.maxMeasuredVelocityMagnitudeUv << "\n"
                << "  },\n"
                << "  \"optimization3ParallelRecording\": {\n"
                << "    \"parallelRecordingVerified\": " << (par.parallelRecordingVerified ? "true" : "false") << ",\n"
                << "    \"concurrentExhaustionRecoveryVerified\": " << (par.concurrentExhaustionRecoveryVerified ? "true" : "false") << ",\n"
                << "    \"workerCount\": " << par.workerCount << ",\n"
                << "    \"distinctWorkerThreadIds\": " << par.distinctWorkerThreadIds << ",\n"
                << "    \"commandListsRecorded\": " << par.commandListsRecorded << ",\n"
                << "    \"executeCommandListsCallsPerFrame\": " << par.executeCommandListsCallsPerFrame << "\n"
                << "  },\n"
                << "  \"optimization4AsyncRingReadback\": {\n"
                << "    \"asyncRingReadbackVerified\": " << (asyncRb.asyncRingReadbackVerified ? "true" : "false") << ",\n"
                << "    \"framesExecuted\": " << asyncRb.framesExecuted << ",\n"
                << "    \"warmupFramesObserved\": " << asyncRb.warmupFramesObserved << ",\n"
                << "    \"retiredSlotResolvedFrames\": " << asyncRb.retiredSlotResolvedFrames << ",\n"
                << "    \"totalMidFrameGpuDrains\": " << asyncRb.totalMidFrameGpuDrains << ",\n"
                << "    \"unoccludedNameTagAlpha\": " << asyncRb.unoccludedNameTagAlpha << ",\n"
                << "    \"occludedNameTagAlpha\": " << asyncRb.occludedNameTagAlpha << ",\n"
                << "    \"resolvedPickedPrimaryId\": " << asyncRb.resolvedPickedPrimaryId << ",\n"
                << "    \"resolvedPickedDomain\": \"" << nativePickedDomainName(asyncRb.resolvedPickedDomain) << "\"\n"
                << "  },\n"
                << "  \"optimization5GpuHzbIndirectCulling\": {\n"
                << "    \"gpuHzbIndirectCullingVerified\": " << (hzb.gpuHzbIndirectCullingVerified ? "true" : "false") << ",\n"
                << "    \"totalCandidateInstances\": " << hzb.totalCandidateInstances << ",\n"
                << "    \"gpuVisibleIndirectDraws\": " << hzb.gpuVisibleIndirectDraws << ",\n"
                << "    \"gpuFrustumCulledInstances\": " << hzb.gpuFrustumCulledInstances << ",\n"
                << "    \"gpuHzbCulledInstances\": " << hzb.gpuHzbCulledInstances << ",\n"
                << "    \"hzbMipLevelsBuilt\": " << hzb.hzbMipLevelsBuilt << ",\n"
                << "    \"executeIndirectCallsIssued\": " << hzb.executeIndirectCallsIssued << ",\n"
                << "    \"cpuOcclusionQueriesIssued\": " << hzb.cpuOcclusionQueriesIssued << ",\n"
                << "    \"renderedPixelsFromIndirectDraws\": " << hzb.renderedPixelsFromIndirectDraws << "\n"
                << "  },\n"
                << "  \"optimization6BayerDitherCrossFade\": {\n"
                << "    \"complementaryCoverage100Percent\": " << (bayer.complementaryCoverage100Percent ? "true" : "false") << ",\n"
                << "    \"depthAndVelocityIntactAllSteps\": " << (bayer.depthAndVelocityIntactAllSteps ? "true" : "false") << ",\n"
                << "    \"monotonicTransitionVerified\": " << (bayer.monotonicTransitionVerified ? "true" : "false") << ",\n"
                << "    \"alphaBlendOverdrawPixels\": " << bayer.alphaBlendOverdrawPixels << "\n"
                << "  },\n"
                << "  \"swapChainPacingComparison\": {\n"
                << "    \"pacingComparisonVerified\": " << (pacing.pacingComparisonVerified ? "true" : "false") << ",\n"
                << "    \"tearingSupportedByDxgi\": " << (pacing.tearingSupportedByDxgi ? "true" : "false") << ",\n"
                << "    \"vsyncOnSyncInterval\": " << pacing.vsyncOnSyncInterval << ",\n"
                << "    \"vsyncOnPresentFlags\": " << pacing.vsyncOnPresentFlags << ",\n"
                << "    \"vsyncOffSyncInterval\": " << pacing.vsyncOffSyncInterval << ",\n"
                << "    \"vsyncOffPresentFlags\": " << pacing.vsyncOffPresentFlags << ",\n"
                << "    \"allowTearingFlagUsedWhenVsyncOff\": " << (pacing.allowTearingFlagUsedWhenVsyncOff ? "true" : "false") << ",\n"
                << "    \"vsyncOffFasterThanVsyncOn\": " << (pacing.vsyncOffFasterThanVsyncOn ? "true" : "false") << ",\n"
                << "    \"vsyncOffLowerLatencyThanVsyncOn\": " << (pacing.vsyncOffLowerLatencyThanVsyncOn ? "true" : "false") << ",\n"
                << "    \"fpsCap60And120Honored\": " << (pacing.fpsCap60And120Honored ? "true" : "false") << ",\n"
                << "    \"glAndDxgiSimultaneousPresentCount\": " << pacing.glAndDxgiSimultaneousPresentCount << ",\n"
                << "    \"vsyncOnStats\": \n";
            writeJsonPacingStats(out, "    ", pacing.vsyncOnStats);
            out << ",\n    \"vsyncOffUncappedStats\": \n";
            writeJsonPacingStats(out, "    ", pacing.vsyncOffUncappedStats);
            out << ",\n    \"fpsCap60Stats\": \n";
            writeJsonPacingStats(out, "    ", pacing.fpsCap60Stats);
            out << ",\n    \"fpsCap120Stats\": \n";
            writeJsonPacingStats(out, "    ", pacing.fpsCap120Stats);
            out << "\n  },\n"
                << "  \"foregroundBackgroundThrottling\": {\n"
                << "    \"focusThrottlingVerified\": " << (focus.focusThrottlingVerified ? "true" : "false") << ",\n"
                << "    \"backgroundFrameIntervalExpanded\": " << (focus.backgroundFrameIntervalExpanded ? "true" : "false") << ",\n"
                << "    \"backgroundProducersThrottledCleanly\": " << (focus.backgroundProducersThrottledCleanly ? "true" : "false") << ",\n"
                << "    \"foregroundRestoreImmediateAndClean\": " << (focus.foregroundRestoreImmediateAndClean ? "true" : "false") << ",\n"
                << "    \"foregroundAuxProducersExecuted\": " << focus.foregroundAuxProducersExecuted << ",\n"
                << "    \"backgroundAuxProducersExecuted\": " << focus.backgroundAuxProducersExecuted << ",\n"
                << "    \"backgroundAuxProducersSuppressed\": " << focus.backgroundAuxProducersSuppressed << ",\n"
                << "    \"restoredAuxProducersExecuted\": " << focus.restoredAuxProducersExecuted << ",\n"
                << "    \"foregroundActiveStats\": \n";
            writeJsonPacingStats(out, "    ", focus.foregroundActiveStats);
            out << ",\n    \"backgroundThrottledStats\": \n";
            writeJsonPacingStats(out, "    ", focus.backgroundThrottledStats);
            out << ",\n    \"foregroundRestoredStats\": \n";
            writeJsonPacingStats(out, "    ", focus.foregroundRestoredStats);
            out << "\n  }\n"
                << "}\n";
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    bool runGpu = false;
    std::string reportPath;

    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--gpu") == 0)
        {
            runGpu = true;
        }
        else if (std::strcmp(argv[i], "--report") == 0 && (i + 1) < argc)
        {
            reportPath = argv[++i];
        }
    }

    NativeM9EndToEndReport report{};
    runCpuContractTests(report);
    if (runGpu)
    {
        runGpuTests(report, reportPath);
    }

    if (gFailures == 0)
    {
        std::cout << "[PASS] firedodo_native_m9_performance_pacing_vsync_test ("
                  << (runGpu ? "CPU+GPU" : "CPUOnly") << ")\n";
        return 0;
    }

    std::cerr << "[FAILED] firedodo_native_m9_performance_pacing_vsync_test failures=" << gFailures << "\n";
    return 1;
}
