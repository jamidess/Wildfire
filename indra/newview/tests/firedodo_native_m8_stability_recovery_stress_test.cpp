// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 Pipeline — Milestone 8 (M8) Verification & Stress Harness:
// Stability, Recovery, Fault Injection, Quarantine Safety & End-to-End Multi-Cycle Stress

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
#include <iostream>
#include <string>

#include "../firedodo_native_stability_recovery_stress.h"

namespace
{
using Microsoft::WRL::ComPtr;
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

LRESULT CALLBACK m8TestWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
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
        wc.lpfnWndProc = m8TestWndProc;
        wc.hInstance = hInstance;
        wc.lpszClassName = L"FiredodoNativeM8StressTestWindowClass";
        classAtom = RegisterClassExW(&wc);

        RECT r{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        hwnd = CreateWindowExW(
            0,
            wc.lpszClassName,
            L"Firedodo M8 Native Stability & Stress Test",
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            r.right - r.left,
            r.bottom - r.top,
            nullptr,
            nullptr,
            hInstance,
            nullptr);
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
            UnregisterClassW(L"FiredodoNativeM8StressTestWindowClass", hInstance);
            classAtom = 0;
        }
    }
};

std::string wideToUtf8(const wchar_t* wstr)
{
    if (!wstr || !*wstr) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<std::size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), len, nullptr, nullptr);
    return out;
}

void runCpuContractTests()
{
    // 1. OS Process telemetry snapshot on CPU
    {
        const NativeProcessAndGpuTelemetrySnapshot snap =
            captureProcessAndGpuTelemetrySnapshot(nullptr, nullptr, nullptr, nullptr, nullptr, 3u, 5u);
        CHECK(snap.workingSetBytes > 0ull);
        CHECK(snap.peakWorkingSetBytes >= snap.workingSetBytes);
        CHECK(snap.privateUsageBytes > 0ull);
        CHECK(snap.osHandleCount > 0u);
        CHECK(snap.gpuUsageWithinBudget);
        CHECK(snap.quarantinedAssets == 3u);
        CHECK(snap.quarantinedSlices == 5u);
    }

    // 2. Telemetry curve evaluator: bounded vs. leaked detection
    {
        NativeProcessAndGpuTelemetrySnapshot warmup{};
        warmup.workingSetBytes = 50ull * 1024ull * 1024ull;
        warmup.gpuLocalUsageBytes = 64ull * 1024ull * 1024ull;
        warmup.gpuLocalBudgetBytes = 1024ull * 1024ull * 1024ull;
        warmup.gpuUsageWithinBudget = true;
        warmup.osHandleCount = 120u;

        NativeProcessAndGpuTelemetrySnapshot steady = warmup;
        steady.residentTextures = 8u;
        steady.residentVertexBuffers = 6u;
        steady.descriptorSlotsUsed = 14u;
        steady.activeSlices = 0u;
        steady.pendingUploadStagingBytes = 0ull;

        NativeProcessAndGpuTelemetrySnapshot postStress = steady;
        postStress.retiredIntervals = 240u;

        const NativeTelemetryCurveSummary curveOk =
            evaluateStabilityTelemetryCurve(warmup, steady, postStress);
        CHECK(curveOk.boundedCurveVerified);
        CHECK(curveOk.postStressUnretiredArenaSlices == 0u);
        CHECK(curveOk.postStressPendingUploads == 0ull);
        CHECK(curveOk.steadyToPostStressLeakedAssets == 0u);
        CHECK(curveOk.steadyToPostStressLeakedDescriptors == 0u);

        // Simulate leaked asset & unretired arena slice
        NativeProcessAndGpuTelemetrySnapshot leakedPost = postStress;
        leakedPost.residentTextures += 2u;
        leakedPost.descriptorSlotsUsed += 2u;
        leakedPost.activeSlices = 1u;
        const NativeTelemetryCurveSummary curveLeaked =
            evaluateStabilityTelemetryCurve(warmup, steady, leakedPost);
        CHECK(!curveLeaked.boundedCurveVerified);
        CHECK(curveLeaked.steadyToPostStressLeakedAssets == 2u);
        CHECK(curveLeaked.steadyToPostStressLeakedDescriptors == 2u);
        CHECK(curveLeaked.postStressUnretiredArenaSlices == 1u);
    }

    // 3. Quarantine Vault invariants (including dynamic detection of freed/missing retained resources)
    {
        NativeQuarantineVault vault;
        CHECK(vault.quarantinedEpochsCount() == 0u);
        CHECK(vault.freedInFlightResourcesDuringPoisonOrTimeout() == 0u);

        auto poisonedSub = std::make_unique<Submission>();
        poisonedSub->poison();

        NativeQuarantinedEpochRecord rec{};
        rec.deviceEpoch = 7u;
        rec.faultDomain = NativeFaultInjectionDomain::SubmissionOrFenceTimeout;
        rec.triggerHr = HRESULT_FROM_WIN32(WAIT_TIMEOUT);
        rec.quarantinedAssets = 0u;
        rec.quarantinedArenaSlices = 0u;
        rec.quarantinedWorldSlots = 0u;
        rec.retainedSubmission = std::move(poisonedSub);
        vault.quarantineEpoch(std::move(rec));

        CHECK(vault.quarantinedEpochsCount() == 1u);
        CHECK(vault.freedInFlightResourcesDuringPoisonOrTimeout() == 0u);

        // Verify that if a record claims quarantined resources but fails to retain them,
        // freedInFlightResourcesDuringPoisonOrTimeout() dynamically flags the violation!
        NativeQuarantinedEpochRecord brokenRec{};
        brokenRec.deviceEpoch = 8u;
        brokenRec.faultDomain = NativeFaultInjectionDomain::SwapChainPresentDeviceRemoved;
        brokenRec.quarantinedAssets = 4u;
        brokenRec.quarantinedArenaSlices = 6u;
        brokenRec.quarantinedWorldSlots = 2u;
        vault.quarantineEpoch(std::move(brokenRec));
        CHECK(vault.quarantinedEpochsCount() == 2u);
        CHECK(vault.totalQuarantinedAssets() == 4u);
        CHECK(vault.totalQuarantinedArenaSlices() == 6u);
        CHECK(vault.totalQuarantinedWorldSlots() == 2u);
        CHECK(vault.freedInFlightResourcesDuringPoisonOrTimeout() == 12u);

        vault.clearAfterFullProcessShutdown();
        CHECK(vault.quarantinedEpochsCount() == 0u);
        CHECK(vault.freedInFlightResourcesDuringPoisonOrTimeout() == 0u);
    }

    // 4. Harness invalid-argument guardrails
    {
        NativeIntegratedStabilityStressHarness harness;
        CHECK(FAILED(harness.initialize(nullptr, nullptr, nullptr)));
    }
}

void writeJsonSnapshot(std::ofstream& out, const char* indent, const NativeProcessAndGpuTelemetrySnapshot& s)
{
    out << indent << "{\n"
        << indent << "  \"workingSetBytes\": " << s.workingSetBytes << ",\n"
        << indent << "  \"peakWorkingSetBytes\": " << s.peakWorkingSetBytes << ",\n"
        << indent << "  \"privateUsageBytes\": " << s.privateUsageBytes << ",\n"
        << indent << "  \"osHandleCount\": " << s.osHandleCount << ",\n"
        << indent << "  \"gpuLocalUsageBytes\": " << s.gpuLocalUsageBytes << ",\n"
        << indent << "  \"gpuLocalBudgetBytes\": " << s.gpuLocalBudgetBytes << ",\n"
        << indent << "  \"gpuNonLocalUsageBytes\": " << s.gpuNonLocalUsageBytes << ",\n"
        << indent << "  \"gpuUsageWithinBudget\": " << (s.gpuUsageWithinBudget ? "true" : "false") << ",\n"
        << indent << "  \"residentTextures\": " << s.residentTextures << ",\n"
        << indent << "  \"residentVertexBuffers\": " << s.residentVertexBuffers << ",\n"
        << indent << "  \"residentBytes\": " << s.residentBytes << ",\n"
        << indent << "  \"pendingUploadStagingBytes\": " << s.pendingUploadStagingBytes << ",\n"
        << indent << "  \"pendingRetirementCount\": " << s.pendingRetirementCount << ",\n"
        << indent << "  \"quarantinedAssets\": " << s.quarantinedAssets << ",\n"
        << indent << "  \"evictionsTotal\": " << s.evictionsTotal << ",\n"
        << indent << "  \"descriptorSlotsUsed\": " << s.descriptorSlotsUsed << ",\n"
        << indent << "  \"descriptorSlotsFree\": " << s.descriptorSlotsFree << ",\n"
        << indent << "  \"activeSlices\": " << s.activeSlices << ",\n"
        << indent << "  \"retiredIntervals\": " << s.retiredIntervals << ",\n"
        << indent << "  \"quarantinedSlices\": " << s.quarantinedSlices << ",\n"
        << indent << "  \"totalArenaSlicesReused\": " << s.totalArenaSlicesReused << ",\n"
        << indent << "  \"totalDescriptorTablesReused\": " << s.totalDescriptorTablesReused << ",\n"
        << indent << "  \"psoCount\": " << s.psoCount << ",\n"
        << indent << "  \"psoHits\": " << s.psoHits << ",\n"
        << indent << "  \"psoMisses\": " << s.psoMisses << ",\n"
        << indent << "  \"shaderBlobCount\": " << s.shaderBlobCount << ",\n"
        << indent << "  \"shaderCacheHits\": " << s.shaderCacheHits << ",\n"
        << indent << "  \"shaderCacheMisses\": " << s.shaderCacheMisses << ",\n"
        << indent << "  \"presentedFrames\": " << s.presentedFrames << ",\n"
        << indent << "  \"swapChainBackBuffersHeld\": " << s.swapChainBackBuffersHeld << "\n"
        << indent << "}";
}

void runGpuStressSuites(const std::string& reportPath)
{
    ComPtr<IDXGIFactory6> factory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    CHECK(SUCCEEDED(hr));
    if (FAILED(hr) || !factory) return;

    ComPtr<IDXGIAdapter1> hwAdapter;
    DXGI_ADAPTER_DESC1 chosenDesc{};
    for (UINT idx = 0;
         SUCCEEDED(factory->EnumAdapterByGpuPreference(
             idx, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&hwAdapter)));
         ++idx)
    {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(hwAdapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0)
        {
            chosenDesc = desc;
            break;
        }
        hwAdapter.Reset();
    }
    CHECK(hwAdapter != nullptr);
    if (!hwAdapter) return;

    ComPtr<ID3D12Device> device;
    hr = D3D12CreateDevice(hwAdapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
    CHECK(SUCCEEDED(hr));
    if (FAILED(hr) || !device) return;

    ScopedTestWindow wnd;
    CHECK(wnd.create(128u, 72u));
    if (!wnd.hwnd) return;

    NativeIntegratedStabilityStressHarness harness;
    hr = harness.initialize(device.Get(), hwAdapter.Get(), wnd.hwnd, Config{Extent{64, 36}, Extent{128, 72}}, 1u);
    CHECK(SUCCEEDED(hr));
    if (FAILED(hr)) return;

    // Suite 1: Long-run multi-region / teleport / high-density avatar, impostor, probe, shadow & streaming churn (48 frames)
    NativeLongRunMultiRegionChurnReport suite1{};
    hr = harness.runSuite1LongRunMultiRegionChurn(48u, suite1);
    CHECK(SUCCEEDED(hr));
    CHECK(suite1.passed);
    CHECK(suite1.totalFramesPresented == 48u);
    CHECK(suite1.regionTeleportsExecuted == 3u);
    CHECK(suite1.riggedAvatarSkinningFrames == 48u);
    CHECK(suite1.impostorAtlasUpdates >= 48u);
    CHECK(suite1.rollingProbeUpdates >= 48u);
    CHECK(suite1.directionalCascadePasses == 192u);
    CHECK(suite1.projectorShadowPasses == 96u);
    CHECK(suite1.waterAndParticleFrames == 48u);
    CHECK(suite1.dynamicMediaAndRttFrames == 48u);
    CHECK(suite1.prematureResourceReuseCount == 0u);
    CHECK(suite1.crossTeleportGhostingLeakCount == 0u);
    CHECK(suite1.glViolationCount == 0ull);
    CHECK(suite1.monotonicFrameAndFenceProgression);

    // Suite 2: Repeated window lifecycle, upscaler switch, backend handoff, close/reopen & Cold vs. Warm Start
    NativeLifecycleUpscalerHandoffStressReport suite2{};
    hr = harness.runSuite2LifecycleUpscalerHandoffAndWarmStart(suite2);
    CHECK(SUCCEEDED(hr));
    CHECK(suite2.passed);
    CHECK(suite2.resizeCyclesCompleted == 8u);
    CHECK(suite2.minimizeMaximizeRestoreCycles == 2u);
    CHECK(suite2.windowedBorderlessTransitions == 4u);
    CHECK(suite2.sdrHdr10Switches == 4u);
    CHECK(suite2.liveUpscalerSwitches == 5u);
    CHECK(suite2.backendHandoffRoundTrips == 2u);
    CHECK(suite2.closeReopenCycles == 2u);
    CHECK(suite2.glAndDxgiSimultaneousPresentCount == 0ull);
    CHECK(suite2.coldVsWarm.warmStartZeroMissesVerified);
    CHECK(suite2.coldVsWarm.warmStartPsoMisses == 0u);
    CHECK(suite2.coldVsWarm.warmStartShaderMisses == 0u);
    CHECK(suite2.coldVsWarm.warmStartPsoHits > 0u);
    CHECK(suite2.coldVsWarm.warmStartShaderHits > 0u);
    CHECK(suite2.coldVsWarm.warmStartInitUs < suite2.coldVsWarm.coldStartInitUs);

    // Suite 3: Six-domain fault injection & poison/timeout quarantine safety (including cascading device-loss)
    NativeSixDomainFaultReport suite3{};
    hr = harness.runSuite3SixDomainFaultInjectionAndRecovery(suite3);
    CHECK(SUCCEEDED(hr));
    CHECK(suite3.passed);
    CHECK(suite3.allocationOomCleanRollback);
    CHECK(suite3.shaderAndPsoFailureCleanRejection);
    CHECK(suite3.submissionTimeoutPoisonQuarantineHeld);
    CHECK(suite3.ngxFaultContainedAndFallbackActive);
    CHECK(suite3.presentFailureUnsafeOwnershipLatched);
    CHECK(suite3.deviceLossNewEpochRecovered);
    CHECK(suite3.freedInFlightResourcesDuringPoisonOrTimeout == 0u);
    CHECK(harness.quarantineVault().quarantinedEpochsCount() == 3u);
    CHECK(suite3.quarantinedAssetsHeld > 0u);
    CHECK(suite3.quarantinedArenaSlicesHeld > 0u);
    CHECK(suite3.quarantinedWorldSlotsHeld >= 2u);
    CHECK(suite3.recoveredFramesAfterDeviceLoss == 6u);
    CHECK(suite3.recoveryBannerFramesPresented >= 6u);
    CHECK(suite3.glAndDxgiSimultaneousPresentCount == 0ull);

    // Suite 4: Delayed producer/consumer asymmetry & stale-generation race torture
    NativeDelayedAsymmetryStaleRaceReport suite4{};
    hr = harness.runSuite4DelayedAsymmetryAndStaleRaceTorture(suite4);
    CHECK(SUCCEEDED(hr));
    CHECK(suite4.passed);
    CHECK(suite4.delayedConsumerHoldsInjected == 3u);
    CHECK(suite4.outOfOrderCompletionsResolved == 2u);
    CHECK(suite4.staleGenerationPacketsInjected == 5u);
    CHECK(suite4.staleGenerationAcceptedCount == 0u);
    CHECK(suite4.prematureAssetReuseWhileHeldCount == 0u);
    CHECK(suite4.prematureArenaReuseWhileHeldCount == 0u);
    CHECK(suite4.deferredDrainAndResizeCount == 2u);

    // Suite 5: Process RSS, GPU usage/budget, descriptor, handle & retained bank curve across 10 stress cycles
    NativeTelemetryCurveSummary suite5{};
    hr = harness.runSuite5MultiCycleTelemetryCurve(10u, suite5);
    CHECK(SUCCEEDED(hr));
    CHECK(suite5.boundedCurveVerified);
    CHECK(suite5.postStressUnretiredArenaSlices == 0u);
    CHECK(suite5.postStressPendingUploads == 0ull);
    CHECK(suite5.gpuUsageWithinBudget);
    CHECK(suite5.steadyToPostStressLeakedAssets == 0u);
    CHECK(suite5.steadyToPostStressLeakedDescriptors == 0u);

    if (!reportPath.empty())
    {
        std::filesystem::path p(reportPath);
        if (p.has_parent_path())
        {
            std::filesystem::create_directories(p.parent_path());
        }
        std::ofstream out(reportPath, std::ios::out | std::ios::trunc);
        if (out.is_open())
        {
            const std::string adapterName = wideToUtf8(chosenDesc.Description);
            out << "{\n"
                << "  \"milestone\": \"M8_StabilityRecoveryAndStress\",\n"
                << "  \"adapterDescription\": \"" << adapterName << "\",\n"
                << "  \"vendorId\": " << chosenDesc.VendorId << ",\n"
                << "  \"deviceId\": " << chosenDesc.DeviceId << ",\n"
                << "  \"suite1LongRunMultiRegionChurn\": {\n"
                << "    \"passed\": " << (suite1.passed ? "true" : "false") << ",\n"
                << "    \"totalFramesPresented\": " << suite1.totalFramesPresented << ",\n"
                << "    \"regionTeleportsExecuted\": " << suite1.regionTeleportsExecuted << ",\n"
                << "    \"streamingTextureUpgradesAndEvictions\": " << suite1.streamingTextureUpgradesAndEvictions << ",\n"
                << "    \"streamingBufferUpgradesAndEvictions\": " << suite1.streamingBufferUpgradesAndEvictions << ",\n"
                << "    \"riggedAvatarSkinningFrames\": " << suite1.riggedAvatarSkinningFrames << ",\n"
                << "    \"impostorAtlasUpdates\": " << suite1.impostorAtlasUpdates << ",\n"
                << "    \"rollingProbeUpdates\": " << suite1.rollingProbeUpdates << ",\n"
                << "    \"directionalCascadePasses\": " << suite1.directionalCascadePasses << ",\n"
                << "    \"projectorShadowPasses\": " << suite1.projectorShadowPasses << ",\n"
                << "    \"waterAndParticleFrames\": " << suite1.waterAndParticleFrames << ",\n"
                << "    \"dynamicMediaAndRttFrames\": " << suite1.dynamicMediaAndRttFrames << ",\n"
                << "    \"prematureResourceReuseCount\": " << suite1.prematureResourceReuseCount << ",\n"
                << "    \"crossTeleportGhostingLeakCount\": " << suite1.crossTeleportGhostingLeakCount << ",\n"
                << "    \"glViolationCount\": " << suite1.glViolationCount << ",\n"
                << "    \"monotonicFrameAndFenceProgression\": " << (suite1.monotonicFrameAndFenceProgression ? "true" : "false") << "\n"
                << "  },\n"
                << "  \"suite2LifecycleUpscalerHandoffAndWarmStart\": {\n"
                << "    \"passed\": " << (suite2.passed ? "true" : "false") << ",\n"
                << "    \"resizeCyclesCompleted\": " << suite2.resizeCyclesCompleted << ",\n"
                << "    \"minimizeMaximizeRestoreCycles\": " << suite2.minimizeMaximizeRestoreCycles << ",\n"
                << "    \"windowedBorderlessTransitions\": " << suite2.windowedBorderlessTransitions << ",\n"
                << "    \"sdrHdr10Switches\": " << suite2.sdrHdr10Switches << ",\n"
                << "    \"liveUpscalerSwitches\": " << suite2.liveUpscalerSwitches << ",\n"
                << "    \"backendHandoffRoundTrips\": " << suite2.backendHandoffRoundTrips << ",\n"
                << "    \"closeReopenCycles\": " << suite2.closeReopenCycles << ",\n"
                << "    \"glAndDxgiSimultaneousPresentCount\": " << suite2.glAndDxgiSimultaneousPresentCount << ",\n"
                << "    \"coldStartInitUs\": " << suite2.coldVsWarm.coldStartInitUs << ",\n"
                << "    \"warmStartInitUs\": " << suite2.coldVsWarm.warmStartInitUs << ",\n"
                << "    \"coldStartPsoMisses\": " << suite2.coldVsWarm.coldStartPsoMisses << ",\n"
                << "    \"warmStartPsoMisses\": " << suite2.coldVsWarm.warmStartPsoMisses << ",\n"
                << "    \"warmStartPsoHits\": " << suite2.coldVsWarm.warmStartPsoHits << ",\n"
                << "    \"coldStartShaderMisses\": " << suite2.coldVsWarm.coldStartShaderMisses << ",\n"
                << "    \"warmStartShaderMisses\": " << suite2.coldVsWarm.warmStartShaderMisses << ",\n"
                << "    \"warmStartShaderHits\": " << suite2.coldVsWarm.warmStartShaderHits << ",\n"
                << "    \"warmStartZeroMissesVerified\": " << (suite2.coldVsWarm.warmStartZeroMissesVerified ? "true" : "false") << "\n"
                << "  },\n"
                << "  \"suite3SixDomainFaultInjectionAndRecovery\": {\n"
                << "    \"passed\": " << (suite3.passed ? "true" : "false") << ",\n"
                << "    \"allocationOomCleanRollback\": " << (suite3.allocationOomCleanRollback ? "true" : "false") << ",\n"
                << "    \"shaderAndPsoFailureCleanRejection\": " << (suite3.shaderAndPsoFailureCleanRejection ? "true" : "false") << ",\n"
                << "    \"submissionTimeoutPoisonQuarantineHeld\": " << (suite3.submissionTimeoutPoisonQuarantineHeld ? "true" : "false") << ",\n"
                << "    \"ngxFaultContainedAndFallbackActive\": " << (suite3.ngxFaultContainedAndFallbackActive ? "true" : "false") << ",\n"
                << "    \"presentFailureUnsafeOwnershipLatched\": " << (suite3.presentFailureUnsafeOwnershipLatched ? "true" : "false") << ",\n"
                << "    \"deviceLossNewEpochRecovered\": " << (suite3.deviceLossNewEpochRecovered ? "true" : "false") << ",\n"
                << "    \"freedInFlightResourcesDuringPoisonOrTimeout\": " << suite3.freedInFlightResourcesDuringPoisonOrTimeout << ",\n"
                << "    \"quarantinedAssetsHeld\": " << suite3.quarantinedAssetsHeld << ",\n"
                << "    \"quarantinedArenaSlicesHeld\": " << suite3.quarantinedArenaSlicesHeld << ",\n"
                << "    \"quarantinedWorldSlotsHeld\": " << suite3.quarantinedWorldSlotsHeld << ",\n"
                << "    \"recoveredFramesAfterDeviceLoss\": " << suite3.recoveredFramesAfterDeviceLoss << ",\n"
                << "    \"recoveryBannerFramesPresented\": " << suite3.recoveryBannerFramesPresented << ",\n"
                << "    \"glAndDxgiSimultaneousPresentCount\": " << suite3.glAndDxgiSimultaneousPresentCount << "\n"
                << "  },\n"
                << "  \"suite4DelayedAsymmetryAndStaleRaceTorture\": {\n"
                << "    \"passed\": " << (suite4.passed ? "true" : "false") << ",\n"
                << "    \"delayedConsumerHoldsInjected\": " << suite4.delayedConsumerHoldsInjected << ",\n"
                << "    \"outOfOrderCompletionsResolved\": " << suite4.outOfOrderCompletionsResolved << ",\n"
                << "    \"staleGenerationPacketsInjected\": " << suite4.staleGenerationPacketsInjected << ",\n"
                << "    \"staleGenerationAcceptedCount\": " << suite4.staleGenerationAcceptedCount << ",\n"
                << "    \"prematureAssetReuseWhileHeldCount\": " << suite4.prematureAssetReuseWhileHeldCount << ",\n"
                << "    \"prematureArenaReuseWhileHeldCount\": " << suite4.prematureArenaReuseWhileHeldCount << ",\n"
                << "    \"deferredDrainAndResizeCount\": " << suite4.deferredDrainAndResizeCount << "\n"
                << "  },\n"
                << "  \"suite5MultiCycleTelemetryCurve\": {\n"
                << "    \"boundedCurveVerified\": " << (suite5.boundedCurveVerified ? "true" : "false") << ",\n"
                << "    \"postStressUnretiredArenaSlices\": " << suite5.postStressUnretiredArenaSlices << ",\n"
                << "    \"postStressPendingUploads\": " << suite5.postStressPendingUploads << ",\n"
                << "    \"gpuUsageWithinBudget\": " << (suite5.gpuUsageWithinBudget ? "true" : "false") << ",\n"
                << "    \"steadyToPostStressLeakedAssets\": " << suite5.steadyToPostStressLeakedAssets << ",\n"
                << "    \"steadyToPostStressLeakedDescriptors\": " << suite5.steadyToPostStressLeakedDescriptors << ",\n"
                << "    \"workingSetDeltaBytes\": " << suite5.workingSetDeltaBytes << ",\n"
                << "    \"gpuLocalUsageDeltaBytes\": " << suite5.gpuLocalUsageDeltaBytes << ",\n"
                << "    \"osHandleDelta\": " << suite5.osHandleDelta << ",\n"
                << "    \"warmup\": \n";
            writeJsonSnapshot(out, "    ", suite5.warmup);
            out << ",\n    \"steadyState\": \n";
            writeJsonSnapshot(out, "    ", suite5.steadyState);
            out << ",\n    \"postStress\": \n";
            writeJsonSnapshot(out, "    ", suite5.postStress);
            out << "\n  }\n"
                << "}\n";
        }
    }

    harness.shutdown();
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

    runCpuContractTests();
    if (runGpu)
    {
        runGpuStressSuites(reportPath);
    }

    if (gFailures == 0)
    {
        std::cout << "[PASS] firedodo_native_m8_stability_recovery_stress_test ("
                  << (runGpu ? "CPU+GPU" : "CPUOnly") << ")\n";
        return 0;
    }

    std::cerr << "[FAILED] firedodo_native_m8_stability_recovery_stress_test failures=" << gFailures << "\n";
    return 1;
}
