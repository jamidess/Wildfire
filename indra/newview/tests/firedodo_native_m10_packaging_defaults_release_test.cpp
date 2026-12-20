// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 Pipeline — Milestone 10 (M10) Verification & Release Gate Harness:
// Packaging, Packaged Defaults Audit, Composite Shader/PSO Disk Cache & 5-Way Invalidation,
// CI Status Discipline, Unassisted Normal Viewer Loop, Explicit Backend Fallback & Rollout Gate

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

#include "../firedodo_native_packaging_defaults_release.h"

namespace
{
using namespace firedodo_native;

int gTotalChecks = 0;
int gFailures = 0;

void checkImpl(bool cond, const char* expr, const char* file, int line)
{
    ++gTotalChecks;
    if (!cond)
    {
        std::cerr << "[FAIL] " << file << ":" << line << " (" << expr << ")\n";
        ++gFailures;
    }
}

#define CHECK(expr) checkImpl(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

LRESULT CALLBACK m10TestWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

struct ScopedM10TestWindow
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
        wc.lpfnWndProc = m10TestWndProc;
        wc.hInstance = hInstance;
        wc.lpszClassName = L"FiredodoNativeM10ReleaseGateWindowClass";
        classAtom = RegisterClassExW(&wc);

        RECT r{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        hwnd = CreateWindowExW(
            0,
            wc.lpszClassName,
            L"Firedodo M10 Packaging, Defaults, CI & Release Gate Test",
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

    ~ScopedM10TestWindow()
    {
        if (hwnd)
        {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        if (classAtom)
        {
            UnregisterClassW(L"FiredodoNativeM10ReleaseGateWindowClass", hInstance);
            classAtom = 0;
        }
    }
};

void runCpuContractTests(
    const std::filesystem::path& repoRoot,
    const std::filesystem::path& buildDir,
    std::uint64_t headerAbiId)
{
    // 1. Verify FIPS 180-4 SHA-256 test vector ("abc")
    const NativeSha256Digest abcDigest = NativeSha256Hasher::computeBuffer("abc", 3);
    CHECK(abcDigest.toHex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    // 2. Verify Packaged Settings & Defaults Audit on repository settings.xml
    NativePackagedSettingsAuditReport settingsRep{};
    CHECK(NativePackagedSettingsAuditor::auditRepositorySettings(repoRoot, settingsRep));
    CHECK(settingsRep.passed);
    CHECK(settingsRep.sourceAndReleaseSynchronized);
    CHECK(settingsRep.totalSettingsCount >= 2500u);
    CHECK(settingsRep.uniqueSettingsCount == settingsRep.totalSettingsCount);
    CHECK(settingsRep.duplicateSettingsCount == 0u);
    CHECK(settingsRep.conflictingD3d12OrCacheDuplicates == 0u);
    CHECK(settingsRep.renderShaderCacheEnabledOccurrences == 1u);
    CHECK(settingsRep.renderShaderCacheEnabledType == "Boolean");
    CHECK(settingsRep.renderShaderCacheEnabledValueTag == "boolean");
    CHECK(settingsRep.renderShaderCacheEnabledDefault == true);
    CHECK(settingsRep.renderShaderCacheEnabledPersist == 1);
    CHECK(settingsRep.renderShaderCacheVersionPresent);
    CHECK(settingsRep.renderDlssModePresent && settingsRep.renderDlssModeDefault == 1u);
    CHECK(settingsRep.renderDlssFrameGenPresent && settingsRep.renderDlssFrameGenDefault == true);
    CHECK(settingsRep.renderVsyncEnablePresent && settingsRep.renderVsyncEnableDefault == false);
    CHECK(settingsRep.renderReflectionProbeLevelPresent && settingsRep.renderReflectionProbeLevelDefault == 3);
    CHECK(settingsRep.renderD3d12SwapChainPresent && settingsRep.renderD3d12SwapChainDefault == false);
    CHECK(settingsRep.diagnosticOneShotSettingsCount == 0u);
    CHECK(settingsRep.armedDiagnosticOneShotDefaults == 0u);
    CHECK(settingsRep.persistentDiagnosticOneShotSettings == 0u);
    CHECK(settingsRep.cppFallbackShaderCacheDefaultVerified);
    CHECK(settingsRep.duplicateDetectionNegativeTestPassed);
    CHECK(settingsRep.errorCode == NativeReleaseErrorCode::None);
    CHECK(settingsRep.negativeTestDetectedErrorCode == NativeReleaseErrorCode::DuplicateOrConflictingSettingsXmlKey);

    // 3. Verify staging path isolation guard rejects APPDATA / LOCALAPPDATA paths
    CHECK(!NativeReleasePackageLifecycleVerifier::isIsolatedStagingPathSafe(
        "C:\\Users\\Test\\AppData\\Roaming\\Firestorm_x64"));
    CHECK(!NativeReleasePackageLifecycleVerifier::isIsolatedStagingPathSafe(
        "C:\\Users\\Test\\AppData\\Local\\FirestormOS_x64"));
    const std::filesystem::path cpuStagingDir = buildDir / "staging_lifecycle_cpu";
    CHECK(NativeReleasePackageLifecycleVerifier::isIsolatedStagingPathSafe(cpuStagingDir));

    // 4. Verify full Clean Install / Upgrade / Uninstall lifecycle in isolated staging
    NativeReleasePackageLifecycleReport pkgRep{};
    CHECK(NativeReleasePackageLifecycleVerifier::runFullPackageLifecycleVerification(
        repoRoot, cpuStagingDir, headerAbiId, pkgRep));
    CHECK(pkgRep.passed);
    CHECK(pkgRep.viewerManifestPackagingVerified);
    CHECK(pkgRep.allMandatoryArtifactsVerified);
    CHECK(pkgRep.verifiedArtifacts.size() == 7u);
    CHECK(pkgRep.ngxShimExportedEntrypointsResolved == 7u);
    CHECK(pkgRep.cleanInstallSucceeded);
    CHECK(pkgRep.cleanInstallFilesStaged == 8u);
    CHECK(pkgRep.cleanInstallManifestHashesMatch);
    CHECK(pkgRep.cleanInstallDefaultsVerified);
    CHECK(pkgRep.upgradeSucceeded);
    CHECK(pkgRep.stalePsoCacheFilesInvalidated == 2u);
    CHECK(pkgRep.userPersistentSettingsPreserved);
    CHECK(pkgRep.obsoleteSessionOverridesScrubbed == 1u);
    CHECK(pkgRep.uninstallSucceeded);
    CHECK(pkgRep.remainingPackagedBinariesAfterUninstall == 0u);
    CHECK(pkgRep.remainingCacheFilesAfterUninstall == 0u);
    CHECK(pkgRep.orphanedCorruptArtifactsAfterUninstall == 0u);
    CHECK(pkgRep.userProfilePreservedOnCleanUninstall);

    // 5. Verify Composite Shader/PSO Cache Key sensitivity across all components (including AdapterLuid)
    NativeAdapterDriverFingerprint fp{};
    fp.vendorId = 0x10DEu;
    fp.deviceId = 0x2704u;
    fp.subSysId = 0x169010DEu;
    fp.revision = 0xA1u;
    fp.driverVersion = 0x001F0000000F21B6ull;
    fp.adapterLuidLow = 0x11223344u;
    fp.adapterLuidHigh = 0x00005566;

    const NativeShaderPsoCacheKey baseKey = NativeShaderPsoCacheKey::build(
        "float4 PSMain() : SV_Target0 { return 1; }",
        "VSMain|PSMain",
        "DEFINE_A=1",
        D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0x76733530u,
        NativeCacheBackendId::D3D12Native,
        0x123456789ABCDEF0ull,
        headerAbiId,
        fp);

    NativeShaderPsoCacheKey diffHlsl = baseKey;
    diffHlsl.hlslSourceHash ^= 1ull;
    CHECK(baseKey != diffHlsl && baseKey.compositeDigest64() != diffHlsl.compositeDigest64());

    NativeShaderPsoCacheKey diffFlags = baseKey;
    diffFlags.compileFlagsHash ^= 1ull;
    CHECK(baseKey != diffFlags && baseKey.compositeDigest64() != diffFlags.compositeDigest64());

    NativeShaderPsoCacheKey diffBackend = baseKey;
    diffBackend.backendId = NativeCacheBackendId::LegacyOpenGl;
    CHECK(baseKey != diffBackend && baseKey.compositeDigest64() != diffBackend.compositeDigest64());

    NativeShaderPsoCacheKey diffAbi = baseKey;
    diffAbi.headerAbiId += 1ull;
    CHECK(baseKey != diffAbi && baseKey.compositeDigest64() != diffAbi.compositeDigest64());

    NativeShaderPsoCacheKey diffDriver = baseKey;
    diffDriver.driverVersion += 1ull;
    CHECK(baseKey != diffDriver && baseKey.compositeDigest64() != diffDriver.compositeDigest64());

    NativeShaderPsoCacheKey diffLuid = baseKey;
    diffLuid.adapterLuidLow ^= 1u;
    CHECK(baseKey != diffLuid && baseKey.compositeDigest64() != diffLuid.compositeDigest64());

    // 6. Verify CI status discipline contracts and canonical error codes on CPU
    NativeCiStatusDisciplineReport ciRep{};
    CHECK(NativeCiAndReleaseReadinessGate::verifyCiStatusDisciplineAndMilestoneReceipts(
        repoRoot, true, ciRep));
    CHECK(ciRep.statusPreservationExact);
    CHECK(ciRep.compileOnlyBlockedCertificationVerified);
    CHECK(ciRep.skippedBlockedCertificationVerified);
    CHECK(ciRep.blockedStepBlockedCertificationVerified);
    CHECK(ciRep.inheritedStepBlockedFreshCertificationVerified);
    CHECK(ciRep.allMandatoryMilestonesExecutedAndPassed);
    CHECK(ciRep.gateErrorCode == NativeReleaseErrorCode::None);
    CHECK(static_cast<std::uint32_t>(NativeReleaseErrorCode::DuplicateOrConflictingSettingsXmlKey) == 1001u);
    CHECK(static_cast<std::uint32_t>(NativeReleaseErrorCode::ExplicitUserSelectedOpenGlBackend) == 1009u);
}

bool writeM10ReportJson(
    const std::filesystem::path& reportPath,
    const NativeM10MasterReleaseReport& r,
    int checksPassed,
    int checksFailed)
{
    std::error_code ec;
    std::filesystem::create_directories(reportPath.parent_path(), ec);
    std::ofstream out(reportPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        return false;
    }

    out << std::fixed << std::setprecision(4);
    out << "{\n"
        << "  \"milestone\": \"M10\",\n"
        << "  \"title\": \"Packaging, Defaults, Shader/PSO Cache, CI Status Discipline & Release Gate\",\n"
        << "  \"passed\": " << (r.allSuitesPassed && checksFailed == 0 ? "true" : "false") << ",\n"
        << "  \"checksPassed\": " << checksPassed << ",\n"
        << "  \"checksFailed\": " << checksFailed << ",\n"
        << "  \"sourceId\": \"" << r.sourceId << "\",\n"
        << "  \"headerAbiId\": \"" << r.headerAbiId << "\",\n"
        << "  \"productVersion\": \"" << r.productVersion << "\",\n"
        << "  \"gpuAdapterName\": \"" << r.gpuAdapterName << "\",\n"
        << "  \"certifiedRolloutStage\": \"" << nativeRolloutStageName(r.certifiedRolloutStage) << "\",\n"
        << "  \"stage1ControlledOptInReady\": " << (r.stage1ControlledOptInReady ? "true" : "false") << ",\n"
        << "  \"stage2DefaultBackendReleaseReady\": " << (r.stage2DefaultBackendReleaseReady ? "true" : "false") << ",\n"
        << "  \"suite1_settingsAudit\": {\n"
        << "    \"passed\": " << (r.settingsAudit.passed ? "true" : "false") << ",\n"
        << "    \"sourceSettingsSha256\": \"" << r.settingsAudit.sourceSettingsSha256 << "\",\n"
        << "    \"releaseSettingsSha256\": \"" << r.settingsAudit.releaseSettingsSha256 << "\",\n"
        << "    \"sourceAndReleaseSynchronized\": " << (r.settingsAudit.sourceAndReleaseSynchronized ? "true" : "false") << ",\n"
        << "    \"totalSettingsCount\": " << r.settingsAudit.totalSettingsCount << ",\n"
        << "    \"uniqueSettingsCount\": " << r.settingsAudit.uniqueSettingsCount << ",\n"
        << "    \"duplicateSettingsCount\": " << r.settingsAudit.duplicateSettingsCount << ",\n"
        << "    \"conflictingD3d12OrCacheDuplicates\": " << r.settingsAudit.conflictingD3d12OrCacheDuplicates << ",\n"
        << "    \"renderShaderCacheEnabledOccurrences\": " << r.settingsAudit.renderShaderCacheEnabledOccurrences << ",\n"
        << "    \"renderShaderCacheEnabledType\": \"" << r.settingsAudit.renderShaderCacheEnabledType << "\",\n"
        << "    \"renderShaderCacheEnabledValueTag\": \"" << r.settingsAudit.renderShaderCacheEnabledValueTag << "\",\n"
        << "    \"renderShaderCacheEnabledDefault\": " << (r.settingsAudit.renderShaderCacheEnabledDefault ? "true" : "false") << ",\n"
        << "    \"renderShaderCacheEnabledPersist\": " << r.settingsAudit.renderShaderCacheEnabledPersist << ",\n"
        << "    \"renderShaderCacheVersionPresent\": " << (r.settingsAudit.renderShaderCacheVersionPresent ? "true" : "false") << ",\n"
        << "    \"renderDlssModeDefault\": " << r.settingsAudit.renderDlssModeDefault << ",\n"
        << "    \"renderDlssFrameGenDefault\": " << (r.settingsAudit.renderDlssFrameGenDefault ? "true" : "false") << ",\n"
        << "    \"renderVsyncEnableDefault\": " << (r.settingsAudit.renderVsyncEnableDefault ? "true" : "false") << ",\n"
        << "    \"renderReflectionProbeLevelDefault\": " << r.settingsAudit.renderReflectionProbeLevelDefault << ",\n"
        << "    \"renderD3d12SwapChainDefault\": " << (r.settingsAudit.renderD3d12SwapChainDefault ? "true" : "false") << ",\n"
        << "    \"diagnosticOneShotSettingsCount\": " << r.settingsAudit.diagnosticOneShotSettingsCount << ",\n"
        << "    \"armedDiagnosticOneShotDefaults\": " << r.settingsAudit.armedDiagnosticOneShotDefaults << ",\n"
        << "    \"persistentDiagnosticOneShotSettings\": " << r.settingsAudit.persistentDiagnosticOneShotSettings << ",\n"
        << "    \"cppFallbackShaderCacheDefaultVerified\": " << (r.settingsAudit.cppFallbackShaderCacheDefaultVerified ? "true" : "false") << ",\n"
        << "    \"duplicateDetectionNegativeTestPassed\": " << (r.settingsAudit.duplicateDetectionNegativeTestPassed ? "true" : "false") << "\n"
        << "  },\n"
        << "  \"suite2_packageLifecycle\": {\n"
        << "    \"passed\": " << (r.packageLifecycle.passed ? "true" : "false") << ",\n"
        << "    \"pathIsolationSafetyVerified\": " << (r.packageLifecycle.pathIsolationSafetyVerified ? "true" : "false") << ",\n"
        << "    \"viewerManifestPackagingVerified\": " << (r.packageLifecycle.viewerManifestPackagingVerified ? "true" : "false") << ",\n"
        << "    \"allMandatoryArtifactsVerified\": " << (r.packageLifecycle.allMandatoryArtifactsVerified ? "true" : "false") << ",\n"
        << "    \"verifiedArtifactCount\": " << r.packageLifecycle.verifiedArtifacts.size() << ",\n"
        << "    \"ngxShimExportedEntrypointsResolved\": " << r.packageLifecycle.ngxShimExportedEntrypointsResolved << ",\n"
        << "    \"cleanInstallSucceeded\": " << (r.packageLifecycle.cleanInstallSucceeded ? "true" : "false") << ",\n"
        << "    \"cleanInstallFilesStaged\": " << r.packageLifecycle.cleanInstallFilesStaged << ",\n"
        << "    \"cleanInstallManifestHashesMatch\": " << (r.packageLifecycle.cleanInstallManifestHashesMatch ? "true" : "false") << ",\n"
        << "    \"cleanInstallDefaultsVerified\": " << (r.packageLifecycle.cleanInstallDefaultsVerified ? "true" : "false") << ",\n"
        << "    \"upgradeSucceeded\": " << (r.packageLifecycle.upgradeSucceeded ? "true" : "false") << ",\n"
        << "    \"previousSimulatedVersion\": \"" << r.packageLifecycle.previousSimulatedVersion << "\",\n"
        << "    \"upgradedReleaseVersion\": \"" << r.packageLifecycle.upgradedReleaseVersion << "\",\n"
        << "    \"stalePsoCacheFilesInvalidated\": " << r.packageLifecycle.stalePsoCacheFilesInvalidated << ",\n"
        << "    \"userPersistentSettingsPreserved\": " << (r.packageLifecycle.userPersistentSettingsPreserved ? "true" : "false") << ",\n"
        << "    \"obsoleteSessionOverridesScrubbed\": " << r.packageLifecycle.obsoleteSessionOverridesScrubbed << ",\n"
        << "    \"uninstallSucceeded\": " << (r.packageLifecycle.uninstallSucceeded ? "true" : "false") << ",\n"
        << "    \"remainingPackagedBinariesAfterUninstall\": " << r.packageLifecycle.remainingPackagedBinariesAfterUninstall << ",\n"
        << "    \"remainingCacheFilesAfterUninstall\": " << r.packageLifecycle.remainingCacheFilesAfterUninstall << ",\n"
        << "    \"orphanedCorruptArtifactsAfterUninstall\": " << r.packageLifecycle.orphanedCorruptArtifactsAfterUninstall << ",\n"
        << "    \"userProfilePreservedOnCleanUninstall\": " << (r.packageLifecycle.userProfilePreservedOnCleanUninstall ? "true" : "false") << "\n"
        << "  },\n"
        << "  \"suite3_shaderPsoCache\": {\n"
        << "    \"passed\": " << (r.shaderPsoCache.passed ? "true" : "false") << ",\n"
        << "    \"adapterName\": \"" << r.shaderPsoCache.adapterName << "\",\n"
        << "    \"vendorId\": " << r.shaderPsoCache.vendorId << ",\n"
        << "    \"deviceId\": " << r.shaderPsoCache.deviceId << ",\n"
        << "    \"driverVersion\": \"" << r.shaderPsoCache.driverVersion << "\",\n"
        << "    \"coldStartCacheMisses\": " << r.shaderPsoCache.coldStartCacheMisses << ",\n"
        << "    \"coldStartCacheHits\": " << r.shaderPsoCache.coldStartCacheHits << ",\n"
        << "    \"coldStartCompiledPsos\": " << r.shaderPsoCache.coldStartCompiledPsos << ",\n"
        << "    \"diskEntriesWritten\": " << r.shaderPsoCache.diskEntriesWritten << ",\n"
        << "    \"coldStartRenderedActivePixels\": " << r.shaderPsoCache.coldStartRenderedActivePixels << ",\n"
        << "    \"coldStartComputeOutputSum\": " << r.shaderPsoCache.coldStartComputeOutputSum << ",\n"
        << "    \"warmStartCacheHits\": " << r.shaderPsoCache.warmStartCacheHits << ",\n"
        << "    \"warmStartCacheMisses\": " << r.shaderPsoCache.warmStartCacheMisses << ",\n"
        << "    \"warmStartRecompilations\": " << r.shaderPsoCache.warmStartRecompilations << ",\n"
        << "    \"warmStartRenderedActivePixels\": " << r.shaderPsoCache.warmStartRenderedActivePixels << ",\n"
        << "    \"warmStartComputeOutputSum\": " << r.shaderPsoCache.warmStartComputeOutputSum << ",\n"
        << "    \"warmStartBitExactWithColdStart\": " << (r.shaderPsoCache.warmStartBitExactWithColdStart ? "true" : "false") << ",\n"
        << "    \"invalidationOnHlslContentVerified\": " << (r.shaderPsoCache.invalidationOnHlslContentVerified ? "true" : "false") << ",\n"
        << "    \"invalidationOnCompileFlagsVerified\": " << (r.shaderPsoCache.invalidationOnCompileFlagsVerified ? "true" : "false") << ",\n"
        << "    \"invalidationOnBackendOrAbiVerified\": " << (r.shaderPsoCache.invalidationOnBackendOrAbiVerified ? "true" : "false") << ",\n"
        << "    \"invalidationOnDriverVersionVerified\": " << (r.shaderPsoCache.invalidationOnDriverVersionVerified ? "true" : "false") << ",\n"
        << "    \"invalidationOnCorruptPayloadVerified\": " << (r.shaderPsoCache.invalidationOnCorruptPayloadVerified ? "true" : "false") << ",\n"
        << "    \"deterministicInvalidationCasesPassed\": " << r.shaderPsoCache.deterministicInvalidationCasesPassed << "\n"
        << "  },\n"
        << "  \"suite4_unassistedViewerLoopAndBackendFallback\": {\n"
        << "    \"passed\": " << (r.viewerLoopAndFallback.passed ? "true" : "false") << ",\n"
        << "    \"unassistedViewerLoopFramesPresented\": " << r.viewerLoopAndFallback.unassistedViewerLoopFramesPresented << ",\n"
        << "    \"experimentalOneShotCommandsUsed\": " << r.viewerLoopAndFallback.experimentalOneShotCommandsUsed << ",\n"
        << "    \"manualSceneArrangementRequired\": " << (r.viewerLoopAndFallback.manualSceneArrangementRequired ? "true" : "false") << ",\n"
        << "    \"activeWorldPixelsPresented\": " << r.viewerLoopAndFallback.activeWorldPixelsPresented << ",\n"
        << "    \"activeHudPixelsPresented\": " << r.viewerLoopAndFallback.activeHudPixelsPresented << ",\n"
        << "    \"activeUiPixelsPresented\": " << r.viewerLoopAndFallback.activeUiPixelsPresented << ",\n"
        << "    \"glUnexpectedViolations\": " << r.viewerLoopAndFallback.glUnexpectedViolations << ",\n"
        << "    \"initialBackend\": \"" << nativeRenderBackendSelectionName(r.viewerLoopAndFallback.initialBackend) << "\",\n"
        << "    \"fallbackSelectedBackend\": \"" << nativeRenderBackendSelectionName(r.viewerLoopAndFallback.fallbackSelectedBackend) << "\",\n"
        << "    \"restoredBackend\": \"" << nativeRenderBackendSelectionName(r.viewerLoopAndFallback.restoredBackend) << "\",\n"
        << "    \"explicitFallbackReasonCode\": \"" << nativeReleaseErrorCodeName(r.viewerLoopAndFallback.explicitFallbackReasonCode) << "\",\n"
        << "    \"retiredFenceValueAtExplicitFallback\": " << r.viewerLoopAndFallback.retiredFenceValueAtExplicitFallback << ",\n"
        << "    \"delayedFenceBlockedPrematureBackendSwitch\": " << (r.viewerLoopAndFallback.delayedFenceBlockedPrematureBackendSwitch ? "true" : "false") << ",\n"
        << "    \"explicitOpenGlBackendHandoffClean\": " << (r.viewerLoopAndFallback.explicitOpenGlBackendHandoffClean ? "true" : "false") << ",\n"
        << "    \"roundTripBackToNativeD3D12Clean\": " << (r.viewerLoopAndFallback.roundTripBackToNativeD3D12Clean ? "true" : "false") << ",\n"
        << "    \"simultaneousGlAndDxgiPresents\": " << r.viewerLoopAndFallback.simultaneousGlAndDxgiPresents << ",\n"
        << "    \"leakedInFlightResourcesAfterSwitch\": " << r.viewerLoopAndFallback.leakedInFlightResourcesAfterSwitch << "\n"
        << "  },\n"
        << "  \"suite5_ciStatusDiscipline\": {\n"
        << "    \"totalStepsEvaluated\": " << r.ciStatusDiscipline.totalStepsEvaluated << ",\n"
        << "    \"executedAndPassedCount\": " << r.ciStatusDiscipline.executedAndPassedCount << ",\n"
        << "    \"compileOnlyCount\": " << r.ciStatusDiscipline.compileOnlyCount << ",\n"
        << "    \"skippedCount\": " << r.ciStatusDiscipline.skippedCount << ",\n"
        << "    \"blockedCount\": " << r.ciStatusDiscipline.blockedCount << ",\n"
        << "    \"inheritedHistoricalCount\": " << r.ciStatusDiscipline.inheritedHistoricalCount << ",\n"
        << "    \"failedCount\": " << r.ciStatusDiscipline.failedCount << ",\n"
        << "    \"statusPreservationExact\": " << (r.ciStatusDiscipline.statusPreservationExact ? "true" : "false") << ",\n"
        << "    \"compileOnlyBlockedCertificationVerified\": " << (r.ciStatusDiscipline.compileOnlyBlockedCertificationVerified ? "true" : "false") << ",\n"
        << "    \"skippedBlockedCertificationVerified\": " << (r.ciStatusDiscipline.skippedBlockedCertificationVerified ? "true" : "false") << ",\n"
        << "    \"blockedStepBlockedCertificationVerified\": " << (r.ciStatusDiscipline.blockedStepBlockedCertificationVerified ? "true" : "false") << ",\n"
        << "    \"inheritedStepBlockedFreshCertificationVerified\": " << (r.ciStatusDiscipline.inheritedStepBlockedFreshCertificationVerified ? "true" : "false") << ",\n"
        << "    \"allMandatoryMilestonesExecutedAndPassed\": " << (r.ciStatusDiscipline.allMandatoryMilestonesExecutedAndPassed ? "true" : "false") << ",\n"
        << "    \"gateErrorCode\": \"" << nativeReleaseErrorCodeName(r.ciStatusDiscipline.gateErrorCode) << "\"\n"
        << "  }\n"
        << "}\n";
    return out.good();
}

} // namespace

int main(int argc, char** argv)
{
    bool runGpu = false;
    std::filesystem::path repoRoot = std::filesystem::current_path();
    std::filesystem::path buildDir = repoRoot / "build-native-m10-packaging-defaults-release-20261025";
    std::filesystem::path reportPath;
    std::uint64_t sourceId = 56526242323895348ull;
    std::uint64_t headerAbiId = 214598165443742918ull;

    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--gpu") == 0)
        {
            runGpu = true;
        }
        else if (std::strcmp(argv[i], "--repo-root") == 0 && i + 1 < argc)
        {
            repoRoot = argv[++i];
        }
        else if (std::strcmp(argv[i], "--build-dir") == 0 && i + 1 < argc)
        {
            buildDir = argv[++i];
        }
        else if (std::strcmp(argv[i], "--report") == 0 && i + 1 < argc)
        {
            reportPath = argv[++i];
        }
        else if (std::strcmp(argv[i], "--source-id") == 0 && i + 1 < argc)
        {
            sourceId = std::strtoull(argv[++i], nullptr, 10);
        }
        else if (std::strcmp(argv[i], "--header-abi") == 0 && i + 1 < argc)
        {
            headerAbiId = std::strtoull(argv[++i], nullptr, 10);
        }
    }

    std::cout << "[M10] Running CPU Contract, Settings Audit & Package Lifecycle Suite...\n";
    runCpuContractTests(repoRoot, buildDir, headerAbiId);
    if (gFailures != 0)
    {
        std::cerr << "[M10] CPU suite failed (" << gFailures << " failures)\n";
        return 1;
    }
    std::cout << "[M10] CPU Suite PASS (" << gTotalChecks << " checks)\n";

    if (!runGpu)
    {
        return 0;
    }

    std::cout << "[M10] Running Full Hardware GPU Certification Suites (Suites 1-5)...\n";
    ScopedM10TestWindow testWindow;
    CHECK(testWindow.create(128u, 72u));

    NativeM10MasterReleaseReport masterReport{};
    const HRESULT hr = NativeCiAndReleaseReadinessGate::executeFullM10ReleaseCertification(
        repoRoot, buildDir, testWindow.hwnd, sourceId, headerAbiId, masterReport);
    CHECK(SUCCEEDED(hr));
    CHECK(masterReport.allSuitesPassed);
    CHECK(masterReport.settingsAudit.passed);
    CHECK(masterReport.packageLifecycle.passed);
    CHECK(masterReport.shaderPsoCache.passed);
    CHECK(masterReport.shaderPsoCache.coldStartCacheMisses == 3u);
    CHECK(masterReport.shaderPsoCache.warmStartCacheHits == 3u);
    CHECK(masterReport.shaderPsoCache.warmStartRecompilations == 0u);
    CHECK(masterReport.shaderPsoCache.warmStartBitExactWithColdStart);
    CHECK(masterReport.shaderPsoCache.deterministicInvalidationCasesPassed == 5u);
    CHECK(masterReport.viewerLoopAndFallback.passed);
    CHECK(masterReport.viewerLoopAndFallback.unassistedViewerLoopFramesPresented == 96u);
    CHECK(masterReport.viewerLoopAndFallback.experimentalOneShotCommandsUsed == 0u);
    CHECK(masterReport.viewerLoopAndFallback.activeWorldPixelsPresented > 0u);
    CHECK(masterReport.viewerLoopAndFallback.activeHudPixelsPresented > 0u);
    CHECK(masterReport.viewerLoopAndFallback.activeUiPixelsPresented > 0u);
    CHECK(masterReport.viewerLoopAndFallback.glUnexpectedViolations == 0u);
    CHECK(masterReport.viewerLoopAndFallback.explicitOpenGlBackendHandoffClean);
    CHECK(masterReport.viewerLoopAndFallback.roundTripBackToNativeD3D12Clean);
    CHECK(masterReport.ciStatusDiscipline.allMandatoryMilestonesExecutedAndPassed);
    CHECK(masterReport.stage1ControlledOptInReady);
    CHECK(masterReport.stage2DefaultBackendReleaseReady);
    CHECK(masterReport.certifiedRolloutStage == NativeRolloutStage::DefaultBackendRelease);

    if (reportPath.empty())
    {
        reportPath = buildDir / "gpu-v1" / "report.json";
    }
    CHECK(writeM10ReportJson(reportPath, masterReport, gTotalChecks - gFailures, gFailures));

    if (gFailures != 0)
    {
        std::cerr << "[M10] GPU Certification FAILED (" << gFailures << " failures)\n";
        return 1;
    }

    std::cout << "[M10] Full CPU+GPU Release Certification PASS (" << gTotalChecks << " checks) -> "
              << reportPath.string() << "\n";
    return 0;
}
