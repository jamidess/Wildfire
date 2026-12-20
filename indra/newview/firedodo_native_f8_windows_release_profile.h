// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// ============================================================================
// Firedodo Native D3D12 — Phase F8: Windows Backend Selection, Compatibility
// Mode, Normal-Path Activation, Upgrade Preservation & Windows Release Profile
//
// Spec anchor:
//   doc/firedodo_nasta_fas_rendering_och_plattformsstod_2026-10-26.md
//   lines 150, 202-229, 494-501:
//   - Defines Windows hardware support tiers (`ExtendedD3D12WithDlss`,
//     `ModernBaseD3D12` across NVIDIA/AMD/Intel without requiring vendor-specific
//     upscaling, `CompatibilityOpenGL`, `UnsupportedHardware`).
//   - Provides user backend selection (`Automatic`, `D3D12`, `OpenGL`) and
//     deterministic pre-GPU-init startup overrides (command-line flags and
//     `FIREDODO_RENDER_BACKEND` environment variable).
//   - Tracks startup & clean-shutdown sentinel (`NativeF8StartupCrashSentinel`)
//     so repeated startup crashes (>= 2) offer/activate `CompatibilityOpenGL`
//     safe mode while a single unrelated crash (1) never triggers safe mode or
//     permanently downgrades the user's saved backend preference.
//   - Enforces upgrade settings migration (`applyNativeF8UpgradeSettingsMigration`)
//     preserving explicit user backend choice, scrubbing armed `*Once` flags,
//     and invalidating stale `HeaderABI` shader/PSO cache entries.
//   - Coordinates normal-path D3D12 session execution (`NativeF4cExecutionRequest`),
//     safe startup fallback to OpenGL, and fenced runtime D3D12->OpenGL switching
//     with zero leaked in-flight GPU resources.
// ============================================================================

#include "firedodo_native_f4c_native_session_profile.h"
#include "firedodo_adapter_identity.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace firedodo_native
{

enum class NativeF8BackendModePreference : unsigned
{
    Automatic = 0,
    D3D12 = 1,
    OpenGL = 2,
};

inline constexpr const char* nativeF8BackendModePreferenceName(
    NativeF8BackendModePreference pref) noexcept
{
    switch (pref)
    {
    case NativeF8BackendModePreference::Automatic:
        return "Automatic";
    case NativeF8BackendModePreference::D3D12:
        return "D3D12";
    case NativeF8BackendModePreference::OpenGL:
        return "OpenGL";
    }
    return "InvalidNativeF8BackendModePreference";
}

enum class NativeF8ResolvedBackend : unsigned
{
    NativeD3D12 = 0,
    CompatibilityOpenGL = 1,
};

inline constexpr const char* nativeF8ResolvedBackendName(
    NativeF8ResolvedBackend backend) noexcept
{
    switch (backend)
    {
    case NativeF8ResolvedBackend::NativeD3D12:
        return "NativeD3D12";
    case NativeF8ResolvedBackend::CompatibilityOpenGL:
        return "CompatibilityOpenGL";
    }
    return "InvalidNativeF8ResolvedBackend";
}

enum class NativeF8WindowsSupportTier : unsigned
{
    UnsupportedHardware = 0,
    CompatibilityOpenGL = 1,
    ModernBaseD3D12 = 2,
    ExtendedD3D12WithDlss = 3,
};

inline constexpr const char* nativeF8WindowsSupportTierName(
    NativeF8WindowsSupportTier tier) noexcept
{
    switch (tier)
    {
    case NativeF8WindowsSupportTier::UnsupportedHardware:
        return "UnsupportedHardware";
    case NativeF8WindowsSupportTier::CompatibilityOpenGL:
        return "CompatibilityOpenGL";
    case NativeF8WindowsSupportTier::ModernBaseD3D12:
        return "ModernBaseD3D12";
    case NativeF8WindowsSupportTier::ExtendedD3D12WithDlss:
        return "ExtendedD3D12WithDlss";
    }
    return "InvalidNativeF8WindowsSupportTier";
}

enum class NativeF8StartupOverrideSource : unsigned
{
    None = 0,
    CommandLineFlag = 1,
    EnvironmentVariable = 2,
    CrashSentinelSafeMode = 3,
};

inline constexpr const char* nativeF8StartupOverrideSourceName(
    NativeF8StartupOverrideSource src) noexcept
{
    switch (src)
    {
    case NativeF8StartupOverrideSource::None:
        return "None";
    case NativeF8StartupOverrideSource::CommandLineFlag:
        return "CommandLineFlag";
    case NativeF8StartupOverrideSource::EnvironmentVariable:
        return "EnvironmentVariable";
    case NativeF8StartupOverrideSource::CrashSentinelSafeMode:
        return "CrashSentinelSafeMode";
    }
    return "InvalidNativeF8StartupOverrideSource";
}

enum class NativeF8SelectionReason : unsigned
{
    AutomaticSelectedDefaultD3D12 = 0,
    AutomaticHoldbackControlledOptInToOpenGL = 1,
    ExplicitUserSelectedD3D12 = 2,
    ExplicitUserSelectedOpenGL = 3,
    StartupOverrideForcedD3D12 = 4,
    StartupOverrideForcedOpenGL = 5,
    HardwareBelowModernBaseFallbackToOpenGL = 6,
    StartupD3D12InitFailedFallbackToOpenGL = 7,
    StartupSwapChainBindFailedFallbackToOpenGL = 8,
    RepeatedStartupCrashSafeModeOpenGL = 9,
    RuntimeExplicitSwitchToOpenGLAfterFencedDrain = 10,
};

inline constexpr const char* nativeF8SelectionReasonName(
    NativeF8SelectionReason reason) noexcept
{
    switch (reason)
    {
    case NativeF8SelectionReason::AutomaticSelectedDefaultD3D12:
        return "AutomaticSelectedDefaultD3D12";
    case NativeF8SelectionReason::AutomaticHoldbackControlledOptInToOpenGL:
        return "AutomaticHoldbackControlledOptInToOpenGL";
    case NativeF8SelectionReason::ExplicitUserSelectedD3D12:
        return "ExplicitUserSelectedD3D12";
    case NativeF8SelectionReason::ExplicitUserSelectedOpenGL:
        return "ExplicitUserSelectedOpenGL";
    case NativeF8SelectionReason::StartupOverrideForcedD3D12:
        return "StartupOverrideForcedD3D12";
    case NativeF8SelectionReason::StartupOverrideForcedOpenGL:
        return "StartupOverrideForcedOpenGL";
    case NativeF8SelectionReason::HardwareBelowModernBaseFallbackToOpenGL:
        return "HardwareBelowModernBaseFallbackToOpenGL";
    case NativeF8SelectionReason::StartupD3D12InitFailedFallbackToOpenGL:
        return "StartupD3D12InitFailedFallbackToOpenGL";
    case NativeF8SelectionReason::StartupSwapChainBindFailedFallbackToOpenGL:
        return "StartupSwapChainBindFailedFallbackToOpenGL";
    case NativeF8SelectionReason::RepeatedStartupCrashSafeModeOpenGL:
        return "RepeatedStartupCrashSafeModeOpenGL";
    case NativeF8SelectionReason::RuntimeExplicitSwitchToOpenGLAfterFencedDrain:
        return "RuntimeExplicitSwitchToOpenGLAfterFencedDrain";
    }
    return "InvalidNativeF8SelectionReason";
}

enum class NativeF8ProfileCheck : unsigned
{
    AdmittedD3D12NormalSession = 0,
    AdmittedOpenGLCompatibilitySession = 1,
    RejectedBridgeUnavailable = 2,
    RejectedInvalidConfigOrEpoch = 3,
    RejectedDiagnosticOneShotOrHeavyValidationInNormalMode = 4,
    RejectedUnreleasedResourcesOnOpenGLFallback = 5,
    RejectedUnfencedRuntimeBackendSwitch = 6,
    RejectedF4cSessionOrPresentationExecution = 7,
};

inline constexpr const char* nativeF8ProfileCheckName(
    NativeF8ProfileCheck check) noexcept
{
    switch (check)
    {
    case NativeF8ProfileCheck::AdmittedD3D12NormalSession:
        return "AdmittedD3D12NormalSession";
    case NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession:
        return "AdmittedOpenGLCompatibilitySession";
    case NativeF8ProfileCheck::RejectedBridgeUnavailable:
        return "RejectedBridgeUnavailable";
    case NativeF8ProfileCheck::RejectedInvalidConfigOrEpoch:
        return "RejectedInvalidConfigOrEpoch";
    case NativeF8ProfileCheck::RejectedDiagnosticOneShotOrHeavyValidationInNormalMode:
        return "RejectedDiagnosticOneShotOrHeavyValidationInNormalMode";
    case NativeF8ProfileCheck::RejectedUnreleasedResourcesOnOpenGLFallback:
        return "RejectedUnreleasedResourcesOnOpenGLFallback";
    case NativeF8ProfileCheck::RejectedUnfencedRuntimeBackendSwitch:
        return "RejectedUnfencedRuntimeBackendSwitch";
    case NativeF8ProfileCheck::RejectedF4cSessionOrPresentationExecution:
        return "RejectedF4cSessionOrPresentationExecution";
    }
    return "InvalidNativeF8ProfileCheck";
}

// ============================================================================
// Pre-GPU-Init Startup Override Parser
// ============================================================================
struct NativeF8PreGpuStartupOverrideResult
{
    bool hasOverride = false;
    NativeF8StartupOverrideSource source = NativeF8StartupOverrideSource::None;
    NativeF8BackendModePreference effectivePreference =
        NativeF8BackendModePreference::Automatic;
    std::string matchedToken{};
};

inline std::string normalizeF8TokenLowerAscii(std::string_view input)
{
    std::size_t first = 0u;
    while (first < input.size() &&
           (std::isspace(static_cast<unsigned char>(input[first])) ||
            input[first] == '"' || input[first] == '\''))
    {
        ++first;
    }
    std::size_t last = input.size();
    while (last > first &&
           (std::isspace(static_cast<unsigned char>(input[last - 1u])) ||
            input[last - 1u] == '"' || input[last - 1u] == '\''))
    {
        --last;
    }
    std::string out;
    out.reserve(last - first);
    for (std::size_t i = first; i < last; ++i)
    {
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(input[i]))));
    }
    return out;
}

inline bool parseF8BackendValueToken(
    std::string_view rawVal,
    NativeF8BackendModePreference& outPref)
{
    const std::string val = normalizeF8TokenLowerAscii(rawVal);
    if (val == "opengl" || val == "gl" || val == "compatibility" || val == "legacy")
    {
        outPref = NativeF8BackendModePreference::OpenGL;
        return true;
    }
    if (val == "d3d12" || val == "dx12" || val == "direct3d12" || val == "native")
    {
        outPref = NativeF8BackendModePreference::D3D12;
        return true;
    }
    if (val == "auto" || val == "automatic" || val == "default")
    {
        outPref = NativeF8BackendModePreference::Automatic;
        return true;
    }
    return false;
}

inline NativeF8PreGpuStartupOverrideResult parseNativeF8PreGpuStartupOverride(
    const std::vector<std::string>& commandLineArgs,
    std::string_view envBackendOverride,
    NativeF8BackendModePreference savedUserPreference =
        NativeF8BackendModePreference::Automatic)
{
    NativeF8PreGpuStartupOverrideResult result{};
    result.effectivePreference = savedUserPreference;

    // 1. Command-line flags take highest priority before GPU initialization
    for (std::size_t i = 0u; i < commandLineArgs.size(); ++i)
    {
        const std::string token = normalizeF8TokenLowerAscii(commandLineArgs[i]);
        if (token.empty())
            continue;

        if (token == "--safe-mode-opengl" || token == "-safe-mode-opengl")
        {
            result.hasOverride = true;
            result.source = NativeF8StartupOverrideSource::CommandLineFlag;
            result.effectivePreference = NativeF8BackendModePreference::OpenGL;
            result.matchedToken = commandLineArgs[i];
            continue;
        }

        static constexpr std::array<std::string_view, 4> kPrefixes = {
            "--firedodo-backend=",
            "-firedodo-backend=",
            "--backend=",
            "-backend="
        };
        bool matchedEq = false;
        for (std::string_view prefix : kPrefixes)
        {
            if (token.size() > prefix.size() &&
                std::string_view(token).substr(0u, prefix.size()) == prefix)
            {
                NativeF8BackendModePreference parsedPref = savedUserPreference;
                if (parseF8BackendValueToken(
                        std::string_view(token).substr(prefix.size()),
                        parsedPref))
                {
                    result.hasOverride = true;
                    result.source = NativeF8StartupOverrideSource::CommandLineFlag;
                    result.effectivePreference = parsedPref;
                    result.matchedToken = commandLineArgs[i];
                    matchedEq = true;
                }
                break;
            }
        }
        if (matchedEq)
            continue;

        if ((token == "--firedodo-backend" || token == "-firedodo-backend" ||
             token == "--backend" || token == "-backend") &&
            (i + 1u < commandLineArgs.size()))
        {
            NativeF8BackendModePreference parsedPref = savedUserPreference;
            if (parseF8BackendValueToken(commandLineArgs[i + 1u], parsedPref))
            {
                result.hasOverride = true;
                result.source = NativeF8StartupOverrideSource::CommandLineFlag;
                result.effectivePreference = parsedPref;
                result.matchedToken =
                    commandLineArgs[i] + "=" + commandLineArgs[i + 1u];
                ++i;
            }
        }
    }

    if (result.hasOverride)
        return result;

    // 2. Environment variable (`FIREDODO_RENDER_BACKEND`) takes priority over saved preference
    NativeF8BackendModePreference envPref = savedUserPreference;
    if (parseF8BackendValueToken(envBackendOverride, envPref))
    {
        result.hasOverride = true;
        result.source = NativeF8StartupOverrideSource::EnvironmentVariable;
        result.effectivePreference = envPref;
        result.matchedToken = std::string(envBackendOverride);
    }

    return result;
}

// ============================================================================
// Startup & Clean-Shutdown Crash Sentinel
// ============================================================================
struct NativeF8StartupCrashSentinel
{
    bool startupInProgress = false;
    std::uint32_t consecutiveUncleanD3d12Startups = 0u;
    std::uint32_t totalCleanD3d12Shutdowns = 0u;
    bool lastSessionExitedCleanly = true;
    bool safeModeOfferTriggered = false;
    bool permanentPreferenceDowngraded = false;
    std::uint32_t safeModeThreshold = 2u;

    bool shouldTriggerCompatibilitySafeMode() const noexcept
    {
        const std::uint32_t threshold =
            safeModeThreshold > 0u ? safeModeThreshold : 2u;
        return consecutiveUncleanD3d12Startups >= threshold;
    }

    void recordD3d12StartupBegin() noexcept
    {
        if (startupInProgress)
        {
            ++consecutiveUncleanD3d12Startups;
            lastSessionExitedCleanly = false;
        }
        startupInProgress = true;
        safeModeOfferTriggered = shouldTriggerCompatibilitySafeMode();
        permanentPreferenceDowngraded = false;
    }

    void recordSimulatedUncleanD3d12Exit() noexcept
    {
        startupInProgress = false;
        ++consecutiveUncleanD3d12Startups;
        lastSessionExitedCleanly = false;
        safeModeOfferTriggered = shouldTriggerCompatibilitySafeMode();
        permanentPreferenceDowngraded = false;
    }

    void recordD3d12CleanShutdown() noexcept
    {
        startupInProgress = false;
        consecutiveUncleanD3d12Startups = 0u;
        ++totalCleanD3d12Shutdowns;
        lastSessionExitedCleanly = true;
        safeModeOfferTriggered = false;
        permanentPreferenceDowngraded = false;
    }
};

// ============================================================================
// Hardware Capability & Support Tier Classifier
// ============================================================================
struct NativeF8HardwareCapabilityInput
{
    static constexpr std::uint64_t kMinModernBaseVramBytes =
        2048ull * 1024ull * 1024ull;

    std::uint32_t vendorId = nvidiaVendorId;
    bool isSoftwareAdapter = false;
    AdapterIdentity adapterLuid{0x1000u, 1};
    std::string adapterDescription = "NVIDIA GeForce RTX D3D12 Adapter";
    std::uint32_t d3dFeatureLevel = 0xC000u; // D3D_FEATURE_LEVEL_12_0 (>= 0xB000 / 11_0)
    std::uint32_t shaderModelMajor = 6u;
    std::uint32_t shaderModelMinor = 0u;
    std::uint64_t dedicatedVramBytes = 8ull * 1024ull * 1024ull * 1024ull;
    std::uint64_t sharedSystemMemoryBytes = 0ull;
    bool integratedUmaAdapter = false;
    bool ngxDlssSupportedAndVerified = true;
    bool dlssEnabledByUser = true;
    bool openGlMinimumSupported = true;

    bool meetsModernBaseD3d12Requirements(
        const AdapterIdentity* requiredLuid = nullptr) const noexcept
    {
        if (!eligibleModernD3d12BaseAdapter(
                vendorId, isSoftwareAdapter, adapterLuid, requiredLuid))
        {
            return false;
        }
        if (d3dFeatureLevel < 0xB000u || shaderModelMajor < 5u)
        {
            return false;
        }
        const std::uint64_t umaCombinedBytes =
            (dedicatedVramBytes <= ~std::uint64_t{0} - sharedSystemMemoryBytes)
                ? (dedicatedVramBytes + sharedSystemMemoryBytes)
                : ~std::uint64_t{0};
        const std::uint64_t effectiveMemoryBytes =
            (dedicatedVramBytes >= kMinModernBaseVramBytes)
                ? dedicatedVramBytes
                : (integratedUmaAdapter ? umaCombinedBytes : dedicatedVramBytes);
        return effectiveMemoryBytes >= kMinModernBaseVramBytes;
    }
};

inline NativeF8WindowsSupportTier classifyNativeF8WindowsSupportTier(
    const NativeF8HardwareCapabilityInput& capability,
    const AdapterIdentity* requiredLuid = nullptr) noexcept
{
    if (capability.meetsModernBaseD3d12Requirements(requiredLuid))
    {
        if (capability.vendorId == nvidiaVendorId &&
            capability.ngxDlssSupportedAndVerified &&
            capability.dlssEnabledByUser)
        {
            return NativeF8WindowsSupportTier::ExtendedD3D12WithDlss;
        }
        return NativeF8WindowsSupportTier::ModernBaseD3D12;
    }
    if (capability.openGlMinimumSupported)
    {
        return NativeF8WindowsSupportTier::CompatibilityOpenGL;
    }
    return NativeF8WindowsSupportTier::UnsupportedHardware;
}

// ============================================================================
// Upgrade Settings Migration & Release Hygiene Policy
// ============================================================================
struct NativeF8ReleaseHygieneContract
{
    std::uint32_t armedDiagnosticOneShotCount = 0u;
    bool heavyValidationLayerActiveInPerfMode = false;
    bool developerSdkPathRequired = false;
    bool upgradePreservesExplicitUserBackendChoice = true;

    bool cleanForNormalReleaseOperation() const noexcept
    {
        return armedDiagnosticOneShotCount == 0u &&
               !heavyValidationLayerActiveInPerfMode &&
               !developerSdkPathRequired &&
               upgradePreservesExplicitUserBackendChoice;
    }
};

struct NativeF8PersistedDiagnosticFlag
{
    std::string name{};
    bool armed = false;
};

struct NativeF8CachedPsoEntry
{
    std::string pipelineKey{};
    std::uint64_t compiledHeaderAbi = 0ull;
    std::uint32_t driverVersionHash = 0u;
};

struct NativeF8UpgradeMigrationState
{
    NativeF8BackendModePreference persistedUserBackendPreference =
        NativeF8BackendModePreference::Automatic;
    float userRenderResolutionScale = 1.0f;
    bool userVSyncEnabled = true;
    std::uint64_t previousHeaderAbi = 0ull;
    std::uint64_t currentHeaderAbi = 0ull;
    std::uint32_t currentDriverVersionHash = 0u;
    std::vector<NativeF8PersistedDiagnosticFlag> diagnosticOneShotFlags{};
    std::vector<NativeF8CachedPsoEntry> cachedPsoEntries{};
};

struct NativeF8UpgradeMigrationReceipt
{
    NativeF8BackendModePreference preservedBackendPreference =
        NativeF8BackendModePreference::Automatic;
    bool explicitUserPreferencePreserved = false;
    std::uint32_t scrubbedDiagnosticOneShotFlags = 0u;
    std::uint32_t remainingArmedDiagnosticFlags = 0u;
    std::uint32_t invalidatedStalePsoEntries = 0u;
    std::uint32_t retainedValidPsoEntries = 0u;
    bool migrationClean = false;
};

inline NativeF8UpgradeMigrationReceipt applyNativeF8UpgradeSettingsMigration(
    NativeF8UpgradeMigrationState& ioState)
{
    NativeF8UpgradeMigrationReceipt receipt{};
    const NativeF8BackendModePreference initialPref =
        ioState.persistedUserBackendPreference;
    receipt.preservedBackendPreference = initialPref;
    receipt.explicitUserPreferencePreserved = true;

    for (auto& flag : ioState.diagnosticOneShotFlags)
    {
        if (flag.armed)
        {
            flag.armed = false;
            ++receipt.scrubbedDiagnosticOneShotFlags;
        }
    }
    receipt.remainingArmedDiagnosticFlags = 0u;

    std::vector<NativeF8CachedPsoEntry> validEntries;
    validEntries.reserve(ioState.cachedPsoEntries.size());
    for (const auto& entry : ioState.cachedPsoEntries)
    {
        const bool abiMatches =
            (ioState.currentHeaderAbi != 0ull) &&
            (entry.compiledHeaderAbi == ioState.currentHeaderAbi);
        const bool driverMatches =
            (ioState.currentDriverVersionHash == 0u) ||
            (entry.driverVersionHash == ioState.currentDriverVersionHash);
        if (abiMatches && driverMatches && !entry.pipelineKey.empty())
        {
            validEntries.push_back(entry);
            ++receipt.retainedValidPsoEntries;
        }
        else
        {
            ++receipt.invalidatedStalePsoEntries;
        }
    }
    ioState.cachedPsoEntries = std::move(validEntries);
    ioState.previousHeaderAbi = ioState.currentHeaderAbi;

    receipt.migrationClean =
        (ioState.persistedUserBackendPreference == initialPref) &&
        (receipt.remainingArmedDiagnosticFlags == 0u);
    return receipt;
}

// ============================================================================
// Pure Backend Resolution & Admission
// ============================================================================
struct NativeF8BackendResolutionReceipt
{
    NativeF8ResolvedBackend resolvedBackend =
        NativeF8ResolvedBackend::CompatibilityOpenGL;
    NativeF8WindowsSupportTier supportTier =
        NativeF8WindowsSupportTier::CompatibilityOpenGL;
    NativeF8SelectionReason selectionReason =
        NativeF8SelectionReason::AutomaticHoldbackControlledOptInToOpenGL;
    NativeF8StartupOverrideSource overrideSource =
        NativeF8StartupOverrideSource::None;
    NativeF8BackendModePreference savedUserPreference =
        NativeF8BackendModePreference::Automatic;
    NativeF8BackendModePreference effectivePreference =
        NativeF8BackendModePreference::Automatic;
    NativeUpscaleMode effectiveUpscaleMode =
        NativeUpscaleMode::NativeTemporalUpscale;
    bool legacyGlSwapBuffersSuppressed = false;
    bool fencedCleanupCompletedBeforeFallback = true;
    bool explicitD3d12RequestFailedWithActionableGuidance = false;
    std::string userVisibleSummary{};
};

inline NativeF8BackendResolutionReceipt evaluateNativeF8BackendResolution(
    NativeF8BackendModePreference savedPreference,
    const std::vector<std::string>& commandLineArgs,
    std::string_view envBackendOverride,
    const NativeF8HardwareCapabilityInput& hardwareCapability,
    const NativeF8StartupCrashSentinel& crashSentinel,
    bool releaseCriteriaCertified,
    bool simulateStartupD3d12InitFailure = false,
    bool simulateStartupSwapChainBindFailure = false,
    bool requestRuntimeFallbackToOpenGl = false)
{
    NativeF8BackendResolutionReceipt receipt{};
    receipt.savedUserPreference = savedPreference;
    receipt.supportTier = classifyNativeF8WindowsSupportTier(hardwareCapability);
    receipt.effectiveUpscaleMode =
        (receipt.supportTier == NativeF8WindowsSupportTier::ExtendedD3D12WithDlss)
            ? NativeUpscaleMode::DlssSuperResolution
            : NativeUpscaleMode::NativeTemporalUpscale;

    const NativeF8PreGpuStartupOverrideResult startupOverride =
        parseNativeF8PreGpuStartupOverride(
            commandLineArgs, envBackendOverride, savedPreference);
    receipt.overrideSource = startupOverride.source;
    receipt.effectivePreference = startupOverride.effectivePreference;

    const bool startupForcedD3d12 =
        (startupOverride.hasOverride &&
         startupOverride.effectivePreference ==
             NativeF8BackendModePreference::D3D12);

    if (requestRuntimeFallbackToOpenGl)
    {
        receipt.resolvedBackend = NativeF8ResolvedBackend::CompatibilityOpenGL;
        receipt.selectionReason =
            NativeF8SelectionReason::RuntimeExplicitSwitchToOpenGLAfterFencedDrain;
        receipt.legacyGlSwapBuffersSuppressed = false;
        receipt.fencedCleanupCompletedBeforeFallback = true;
    }
    else if (startupOverride.hasOverride &&
             startupOverride.effectivePreference ==
                 NativeF8BackendModePreference::OpenGL)
    {
        receipt.resolvedBackend = NativeF8ResolvedBackend::CompatibilityOpenGL;
        receipt.selectionReason =
            NativeF8SelectionReason::StartupOverrideForcedOpenGL;
        receipt.legacyGlSwapBuffersSuppressed = false;
        receipt.fencedCleanupCompletedBeforeFallback = true;
    }
    else if (!startupOverride.hasOverride &&
             savedPreference == NativeF8BackendModePreference::OpenGL)
    {
        receipt.resolvedBackend = NativeF8ResolvedBackend::CompatibilityOpenGL;
        receipt.selectionReason =
            NativeF8SelectionReason::ExplicitUserSelectedOpenGL;
        receipt.legacyGlSwapBuffersSuppressed = false;
        receipt.fencedCleanupCompletedBeforeFallback = true;
    }
    else if (!startupForcedD3d12 &&
             crashSentinel.shouldTriggerCompatibilitySafeMode())
    {
        receipt.overrideSource =
            NativeF8StartupOverrideSource::CrashSentinelSafeMode;
        receipt.resolvedBackend = NativeF8ResolvedBackend::CompatibilityOpenGL;
        receipt.selectionReason =
            NativeF8SelectionReason::RepeatedStartupCrashSafeModeOpenGL;
        receipt.legacyGlSwapBuffersSuppressed = false;
        receipt.fencedCleanupCompletedBeforeFallback = true;
    }
    else if (receipt.effectivePreference ==
                 NativeF8BackendModePreference::Automatic &&
             !releaseCriteriaCertified)
    {
        receipt.resolvedBackend = NativeF8ResolvedBackend::CompatibilityOpenGL;
        receipt.selectionReason =
            NativeF8SelectionReason::AutomaticHoldbackControlledOptInToOpenGL;
        receipt.legacyGlSwapBuffersSuppressed = false;
        receipt.fencedCleanupCompletedBeforeFallback = true;
    }
    else
    {
        const bool d3d12HardwareEligible =
            (receipt.supportTier ==
                 NativeF8WindowsSupportTier::ExtendedD3D12WithDlss ||
             receipt.supportTier ==
                 NativeF8WindowsSupportTier::ModernBaseD3D12);
        const bool explicitD3d12Choice =
            (receipt.effectivePreference == NativeF8BackendModePreference::D3D12);

        if (!d3d12HardwareEligible)
        {
            receipt.resolvedBackend =
                NativeF8ResolvedBackend::CompatibilityOpenGL;
            receipt.selectionReason =
                NativeF8SelectionReason::HardwareBelowModernBaseFallbackToOpenGL;
            receipt.legacyGlSwapBuffersSuppressed = false;
            receipt.fencedCleanupCompletedBeforeFallback = true;
            receipt.explicitD3d12RequestFailedWithActionableGuidance =
                explicitD3d12Choice;
        }
        else if (simulateStartupD3d12InitFailure)
        {
            receipt.resolvedBackend =
                NativeF8ResolvedBackend::CompatibilityOpenGL;
            receipt.selectionReason =
                NativeF8SelectionReason::StartupD3D12InitFailedFallbackToOpenGL;
            receipt.legacyGlSwapBuffersSuppressed = false;
            receipt.fencedCleanupCompletedBeforeFallback = true;
            receipt.explicitD3d12RequestFailedWithActionableGuidance =
                explicitD3d12Choice;
        }
        else if (simulateStartupSwapChainBindFailure)
        {
            receipt.resolvedBackend =
                NativeF8ResolvedBackend::CompatibilityOpenGL;
            receipt.selectionReason =
                NativeF8SelectionReason::StartupSwapChainBindFailedFallbackToOpenGL;
            receipt.legacyGlSwapBuffersSuppressed = false;
            receipt.fencedCleanupCompletedBeforeFallback = true;
            receipt.explicitD3d12RequestFailedWithActionableGuidance =
                explicitD3d12Choice;
        }
        else
        {
            receipt.resolvedBackend = NativeF8ResolvedBackend::NativeD3D12;
            if (startupOverride.hasOverride &&
                startupOverride.effectivePreference ==
                    NativeF8BackendModePreference::D3D12)
            {
                receipt.selectionReason =
                    NativeF8SelectionReason::StartupOverrideForcedD3D12;
            }
            else if (explicitD3d12Choice)
            {
                receipt.selectionReason =
                    NativeF8SelectionReason::ExplicitUserSelectedD3D12;
            }
            else
            {
                receipt.selectionReason =
                    NativeF8SelectionReason::AutomaticSelectedDefaultD3D12;
            }
            receipt.legacyGlSwapBuffersSuppressed = true;
            receipt.fencedCleanupCompletedBeforeFallback = false;
            receipt.explicitD3d12RequestFailedWithActionableGuidance = false;
        }
    }

    receipt.userVisibleSummary =
        std::string("Renderer=") +
        nativeF8ResolvedBackendName(receipt.resolvedBackend) +
        " | Adapter=" +
        (hardwareCapability.adapterDescription.empty()
             ? "UnknownAdapter"
             : hardwareCapability.adapterDescription) +
        " | Tier=" +
        nativeF8WindowsSupportTierName(receipt.supportTier) +
        " | Reason=" +
        nativeF8SelectionReasonName(receipt.selectionReason);
    if (receipt.explicitD3d12RequestFailedWithActionableGuidance)
    {
        receipt.userVisibleSummary +=
            " | Action=Explicit D3D12 startup failed; cleaned up and started in "
            "CompatibilityOpenGL (use --firedodo-backend=opengl or Preferences)";
    }

    return receipt;
}

// ============================================================================
// F8 Execution Request, Telemetry & Receipt Contracts
// ============================================================================
struct NativeF8ExecutionRequest
{
    Id frameNumber = 1;
    Id deviceEpoch = 1;
    NativeF8BackendModePreference preference =
        NativeF8BackendModePreference::Automatic;
    bool releaseCriteriaCertified = true;
    std::vector<std::string> commandLineArgs{};
    std::string envBackendOverride{};
    NativeF8HardwareCapabilityInput hardwareCapability{};
    NativeF8StartupCrashSentinel crashSentinel{};
    NativeF8ReleaseHygieneContract hygieneContract{};
    bool simulateStartupD3d12InitFailure = false;
    bool simulateStartupSwapChainBindFailure = false;
    bool requestRuntimeFallbackToOpenGl = false;
    std::uint32_t simulatedInFlightFenceHold = 0u;
    NativeF4cExecutionRequest f4cRequest{};
};

inline NativeF8BackendResolutionReceipt evaluateNativeF8BackendResolution(
    const NativeF8ExecutionRequest& request)
{
    return evaluateNativeF8BackendResolution(
        request.preference,
        request.commandLineArgs,
        request.envBackendOverride,
        request.hardwareCapability,
        request.crashSentinel,
        request.releaseCriteriaCertified,
        request.simulateStartupD3d12InitFailure,
        request.simulateStartupSwapChainBindFailure,
        request.requestRuntimeFallbackToOpenGl);
}

inline NativeF8ProfileCheck evaluateNativeF8ProfileAdmission(
    const NativeF8ExecutionRequest& request,
    std::uint64_t expectedDeviceEpoch,
    NativeF8BackendResolutionReceipt* outResolution = nullptr)
{
    if (expectedDeviceEpoch == 0ull ||
        request.deviceEpoch != expectedDeviceEpoch ||
        request.frameNumber == 0ull)
    {
        return NativeF8ProfileCheck::RejectedInvalidConfigOrEpoch;
    }

    if (!request.hygieneContract.cleanForNormalReleaseOperation())
    {
        return NativeF8ProfileCheck::
            RejectedDiagnosticOneShotOrHeavyValidationInNormalMode;
    }

    const NativeF8BackendResolutionReceipt resolution =
        evaluateNativeF8BackendResolution(request);
    if (outResolution)
    {
        *outResolution = resolution;
    }

    if (resolution.supportTier ==
        NativeF8WindowsSupportTier::UnsupportedHardware)
    {
        return NativeF8ProfileCheck::RejectedInvalidConfigOrEpoch;
    }

    if (request.requestRuntimeFallbackToOpenGl &&
        request.simulatedInFlightFenceHold > 0u)
    {
        return NativeF8ProfileCheck::RejectedUnfencedRuntimeBackendSwitch;
    }

    if (resolution.resolvedBackend ==
        NativeF8ResolvedBackend::CompatibilityOpenGL)
    {
        return NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession;
    }

    return NativeF8ProfileCheck::AdmittedD3D12NormalSession;
}

struct NativeF8WindowsReleaseTelemetry
{
    std::uint64_t d3d12NormalSessionTicksAdmitted = 0;
    std::uint64_t openGlCompatibilitySessionTicksAdmitted = 0;
    std::uint64_t rejectedTicksTotal = 0;
    std::uint64_t rejectedHygieneViolations = 0;
    std::uint64_t rejectedUnfencedRuntimeSwitches = 0;
    std::uint64_t rejectedUnreleasedFallbackResources = 0;
    std::uint64_t startupFallbacksToOpenGl = 0;
    std::uint64_t runtimeFencedSwitchesToOpenGl = 0;
    std::uint64_t crashSentinelSafeModeActivations = 0;
    std::uint64_t extendedD3d12DlssFrames = 0;
    std::uint64_t modernBaseD3d12TemporalFrames = 0;
    std::uint64_t legacyGlSwapBuffersSuppressedFrames = 0;
    std::uint64_t legacyGlSwapBuffersPermittedFrames = 0;
};

struct NativeF8TickReceipt
{
    NativeF8ProfileCheck profileCheck =
        NativeF8ProfileCheck::RejectedBridgeUnavailable;
    Id frameNumber = 0;
    Id deviceEpoch = 0;
    NativeF8BackendResolutionReceipt resolution{};
    bool hygieneVerifiedClean = false;
    bool legacyGlSwapBuffersSuppressed = false;
    bool dxgiSwapChainPresentExecuted = false;
    bool openGlCompatibilityActive = false;
    bool zeroLeakedNativeResourcesOnOpenGlFallback = false;
    bool coherentNormalSessionVerified = false;
    NativeF4cTickReceipt f4cReceipt{};
    NativeF8WindowsReleaseTelemetry telemetry{};
};

} // namespace firedodo_native
