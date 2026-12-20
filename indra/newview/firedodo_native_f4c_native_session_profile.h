// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// ============================================================================
// Firedodo Native D3D12 — Phase F4c: Full Native Session Profile
// (Native UI/HUD, Media, Picking, Snapshots, Offscreen Tools & Exclusive
//  DXGI SwapChain Presentation from Login to World and Shutdown)
//
// Spec anchor:
//   doc/firedodo_nasta_fas_rendering_och_plattformsstod_2026-10-26.md
//   lines 441, 448, 480-485, 784:
//   - Connects native UI/HUD, media, picking, snapshots, and remaining
//     offscreen tools (`NativeUiHudToolsGpuExecutor`).
//   - Retires all F4b GL tool exceptions (`unretiredF4bGlToolExceptions` empty)
//     and retires the D3D12->GL output handoff (`d3d12ToGlOutputHandoffs == 0`).
//   - Connects exclusive D3D12 swapchain presentation (`NativeMainWindowPresenter`)
//     across startup/login screen, active world session, region crossing, and
//     session shutdown drain, suppressing legacy GL `swapBuffers` whenever the
//     native presenter owns the main window.
//   - Prevents dark-gray/black UI surfaces via `NativeF4cUiColorContract`
//     (single-owner UI color-space conversion, unpremultiplied straight-alpha
//     normalization, and minimum visible channel luminance enforcement).
// ============================================================================

#include "firedodo_native_f4b_full_world_profile.h"

#if defined(_WIN32)
#include "firedodo_native_main_window_presenter.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace firedodo_native
{

#if !defined(_WIN32)
enum class NativeCefMediaFormat : std::uint8_t
{
    BGRA8_UNORM = 0,
    RGBA8_UNORM = 1
};

struct NativeWebMediaFramePacket
{
    Id mediaAssetId = 0;
    std::uint64_t frameRevision = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t sourceRowPitchBytes = 0;
    NativeCefMediaFormat format = NativeCefMediaFormat::BGRA8_UNORM;
    bool flipVertical = false;
    std::vector<std::uint8_t> pixelBytes;

    bool valid() const noexcept
    {
        if (!mediaAssetId || !frameRevision || !width || !height ||
            width > 8192u || height > 8192u)
            return false;
        const std::uint32_t minPitch = width * 4u;
        if (sourceRowPitchBytes < minPitch)
            return false;
        const std::size_t requiredBytes =
            static_cast<std::size_t>(height - 1u) * sourceRowPitchBytes + minPitch;
        return pixelBytes.size() >= requiredBytes;
    }
};
#endif

enum class NativeF4cProfileCheck : unsigned
{
    AdmittedFullNativeSession = 0,
    RejectedBridgeUnavailable = 1,
    RejectedInvalidPacketOrEpoch = 2,
    RejectedGlProducerOrInteropHandoff = 3,
    RejectedUnretiredF4bGlToolException = 4,
    RejectedDualOrInvalidPresenterOwnership = 5,
    RejectedUiColorSpaceOrDarkSurfaceContract = 6,
    RejectedWorldOrAuxiliaryAdmission = 7,
    RejectedUiToolsOrPresentationExecution = 8,
};

inline constexpr const char* nativeF4cProfileCheckName(NativeF4cProfileCheck c) noexcept
{
    switch (c)
    {
    case NativeF4cProfileCheck::AdmittedFullNativeSession:
        return "AdmittedFullNativeSession";
    case NativeF4cProfileCheck::RejectedBridgeUnavailable:
        return "RejectedBridgeUnavailable";
    case NativeF4cProfileCheck::RejectedInvalidPacketOrEpoch:
        return "RejectedInvalidPacketOrEpoch";
    case NativeF4cProfileCheck::RejectedGlProducerOrInteropHandoff:
        return "RejectedGlProducerOrInteropHandoff";
    case NativeF4cProfileCheck::RejectedUnretiredF4bGlToolException:
        return "RejectedUnretiredF4bGlToolException";
    case NativeF4cProfileCheck::RejectedDualOrInvalidPresenterOwnership:
        return "RejectedDualOrInvalidPresenterOwnership";
    case NativeF4cProfileCheck::RejectedUiColorSpaceOrDarkSurfaceContract:
        return "RejectedUiColorSpaceOrDarkSurfaceContract";
    case NativeF4cProfileCheck::RejectedWorldOrAuxiliaryAdmission:
        return "RejectedWorldOrAuxiliaryAdmission";
    case NativeF4cProfileCheck::RejectedUiToolsOrPresentationExecution:
        return "RejectedUiToolsOrPresentationExecution";
    }
    return "InvalidNativeF4cProfileCheck";
}

enum class NativeF4cSessionPhase : unsigned
{
    StartupAndLoginScreen = 0,
    ActiveWorldSession = 1,
    RegionCrossingInWorld = 2,
    SessionShutdownDrain = 3,
};

inline constexpr const char* nativeF4cSessionPhaseName(NativeF4cSessionPhase phase) noexcept
{
    switch (phase)
    {
    case NativeF4cSessionPhase::StartupAndLoginScreen:
        return "StartupAndLoginScreen";
    case NativeF4cSessionPhase::ActiveWorldSession:
        return "ActiveWorldSession";
    case NativeF4cSessionPhase::RegionCrossingInWorld:
        return "RegionCrossingInWorld";
    case NativeF4cSessionPhase::SessionShutdownDrain:
        return "SessionShutdownDrain";
    }
    return "InvalidNativeF4cSessionPhase";
}

// ============================================================================
// UI Color-Space & Dark-Gray/Black Surface Prevention Contract (F4c)
// ============================================================================
struct NativeF4cUiColorContract
{
    bool singleOwnerUiColorSpaceConversion = true;
    bool unpremultipliedStraightAlphaUiInput = true;
    bool preventDarkGrayOrBlackUiSurfaces = true;
    bool autoSanitizeDegenerateDarkUiColors = false;
    float minOpaquePanelFillChannelLuminance = 0.08f;
    float minBorderOrTextChannelLuminance = 0.20f;

    bool valid() const noexcept
    {
        return singleOwnerUiColorSpaceConversion &&
               unpremultipliedStraightAlphaUiInput &&
               preventDarkGrayOrBlackUiSurfaces &&
               std::isfinite(minOpaquePanelFillChannelLuminance) &&
               minOpaquePanelFillChannelLuminance >= 0.02f &&
               minOpaquePanelFillChannelLuminance <= 0.50f &&
               std::isfinite(minBorderOrTextChannelLuminance) &&
               minBorderOrTextChannelLuminance >= minOpaquePanelFillChannelLuminance &&
               minBorderOrTextChannelLuminance <= 0.80f;
    }
};

inline bool isF4cUiRgbaValidAndNonBlack(
    const std::array<float, 4>& rgba,
    float minMaxChannelWhenVisible) noexcept
{
    for (float ch : rgba)
    {
        if (!std::isfinite(ch) || ch < 0.0f || ch > 4.0f)
            return false;
    }
    if (rgba[3] <= 0.05f)
        return true;
    const float maxRgb = std::max({rgba[0], rgba[1], rgba[2]});
    return maxRgb >= minMaxChannelWhenVisible;
}

inline std::array<float, 4> sanitizeF4cUiRgbaAgainstDarkSurfaceBug(
    const std::array<float, 4>& rgba,
    const std::array<float, 4>& defaultVisibleRgba,
    float minMaxChannelWhenVisible,
    bool& outSanitized) noexcept
{
    outSanitized = false;
    std::array<float, 4> clean = rgba;
    bool anyInvalid = false;
    for (float ch : clean)
    {
        if (!std::isfinite(ch) || ch < 0.0f || ch > 4.0f)
        {
            anyInvalid = true;
            break;
        }
    }
    if (anyInvalid)
    {
        outSanitized = true;
        return defaultVisibleRgba;
    }
    clean[0] = std::clamp(clean[0], 0.0f, 1.0f);
    clean[1] = std::clamp(clean[1], 0.0f, 1.0f);
    clean[2] = std::clamp(clean[2], 0.0f, 1.0f);
    clean[3] = std::clamp(clean[3], 0.0f, 1.0f);
    if (clean[3] > 0.05f)
    {
        const float maxRgb = std::max({clean[0], clean[1], clean[2]});
        if (maxRgb < minMaxChannelWhenVisible)
        {
            outSanitized = true;
            clean[0] = std::clamp(defaultVisibleRgba[0], 0.0f, 1.0f);
            clean[1] = std::clamp(defaultVisibleRgba[1], 0.0f, 1.0f);
            clean[2] = std::clamp(defaultVisibleRgba[2], 0.0f, 1.0f);
            const float newMaxRgb = std::max({clean[0], clean[1], clean[2]});
            if (newMaxRgb < minMaxChannelWhenVisible)
            {
                clean[0] = minMaxChannelWhenVisible;
                clean[1] = minMaxChannelWhenVisible;
                clean[2] = minMaxChannelWhenVisible;
            }
        }
    }
    return clean;
}

#if defined(_WIN32)
inline bool sanitizeAndValidateF4cUiColors(
    NativeM6FramePacket& ioPacket,
    const NativeF4cUiColorContract& contract,
    std::uint32_t* outSanitizedCount = nullptr) noexcept
{
    if (outSanitizedCount) *outSanitizedCount = 0u;
    if (!contract.valid())
        return false;

    std::uint32_t sanitized = 0u;
    auto checkOrFix = [&](
        std::array<float, 4>& color,
        const std::array<float, 4>& fallback,
        float minLum) -> bool
    {
        if (isF4cUiRgbaValidAndNonBlack(color, minLum))
            return true;
        if (!contract.autoSanitizeDegenerateDarkUiColors)
            return false;
        bool fixed = false;
        color = sanitizeF4cUiRgbaAgainstDarkSurfaceBug(color, fallback, minLum, fixed);
        if (fixed)
            ++sanitized;
        return isF4cUiRgbaValidAndNonBlack(color, minLum);
    };

    if (ioPacket.loginAndRecovery.loginScreenActive)
    {
        if (!checkOrFix(
                ioPacket.loginAndRecovery.loginPanelFillColor,
                {0.14f, 0.18f, 0.26f, 1.0f},
                contract.minOpaquePanelFillChannelLuminance))
            return false;
        if (!checkOrFix(
                ioPacket.loginAndRecovery.loginPanelBorderColor,
                {0.42f, 0.74f, 0.98f, 1.0f},
                contract.minBorderOrTextChannelLuminance))
            return false;
        if (!checkOrFix(
                ioPacket.loginAndRecovery.progressFillColor,
                {0.20f, 0.84f, 0.54f, 1.0f},
                contract.minBorderOrTextChannelLuminance))
            return false;
    }

    for (auto& w : ioPacket.uiWidgets)
    {
        if (w.useNineSlice && w.textureAssetId == 0)
        {
            if (!checkOrFix(
                    w.nineSlice.interiorFillColor,
                    {0.16f, 0.20f, 0.28f, 0.94f},
                    contract.minOpaquePanelFillChannelLuminance))
                return false;
            if (!checkOrFix(
                    w.nineSlice.borderColor,
                    {0.85f, 0.92f, 1.00f, 1.0f},
                    contract.minBorderOrTextChannelLuminance))
                return false;
        }
        else
        {
            if (!checkOrFix(
                    w.solidOrTintColor,
                    {0.92f, 0.95f, 1.00f, 1.0f},
                    contract.minOpaquePanelFillChannelLuminance))
                return false;
        }

        if (!w.labelText.empty())
        {
            if (!checkOrFix(
                    w.labelColor,
                    {0.96f, 0.98f, 1.00f, 1.0f},
                    contract.minBorderOrTextChannelLuminance))
                return false;
        }
    }

    for (auto& hud : ioPacket.hudAttachments)
    {
        if (!checkOrFix(
                hud.color,
                {0.18f, 0.86f, 0.54f, 1.0f},
                contract.minBorderOrTextChannelLuminance))
            return false;
    }

    for (auto& tr : ioPacket.textRuns)
    {
        if (!tr.text.empty())
        {
            if (!checkOrFix(
                    tr.color,
                    {0.96f, 0.98f, 1.00f, 1.0f},
                    contract.minBorderOrTextChannelLuminance))
                return false;
        }
    }

    if (outSanitizedCount)
        *outSanitizedCount = sanitized;
    return true;
}
#endif

// ============================================================================
// F4c Session Dependencies, Telemetry, Request & Receipt Contracts
// ============================================================================
struct NativeF4cSessionDependencies
{
    NativeF4cSessionPhase sessionPhase = NativeF4cSessionPhase::ActiveWorldSession;
    Presenter activePresenter = Presenter::Native;
    bool legacyGlSwapBuffersSuppressed = true;
    bool dxgiSwapChainBound = true;

    bool glWorldProducerActive = false;
    bool glUiOrHudProducerActive = false;
    bool glToolOrPickingProducerActive = false;
    bool glToD3d12InputCopyRequested = false;
    bool d3d12ToGlOutputHandoffRequested = false;
    std::uint32_t activeGlShaderParameterCount = 0;

    std::vector<NativeF4bGlToolExceptionContract> unretiredF4bGlToolExceptions{};
    NativeF4cUiColorContract uiColorContract{};
};

struct NativeF4cSessionTelemetry
{
    std::uint64_t admittedF4cFrames = 0;
    std::uint64_t rejectedF4cFrames = 0;
    std::uint64_t rejectedGlProducerOrInteropCount = 0;
    std::uint64_t rejectedUnretiredF4bToolExceptionCount = 0;
    std::uint64_t rejectedPresenterOwnershipCount = 0;
    std::uint64_t rejectedUiDarkSurfaceContractCount = 0;
    std::uint64_t rejectedWorldAdmissionCount = 0;

    std::uint64_t startupLoginFramesPresented = 0;
    std::uint64_t activeWorldFramesPresented = 0;
    std::uint64_t regionCrossingFramesPresented = 0;
    std::uint64_t shutdownDrainOperationsCompleted = 0;

    std::uint64_t glToD3d12InputCopiesOnAdmittedF4c = 0;
    std::uint64_t d3d12ToGlOutputHandoffsOnAdmittedF4c = 0;
    std::uint64_t activeF4bGlToolExceptionsOnAdmittedF4c = 0;
    std::uint64_t legacyGlSwapBuffersSuppressedFrames = 0;
    std::uint64_t dxgiSwapChainPresentsExecuted = 0;

    std::uint64_t uiDrawsRecordedTotal = 0;
    std::uint64_t hudAndNameTagDrawsRecordedTotal = 0;
    std::uint64_t worldOverlayDrawsRecordedTotal = 0;
    std::uint64_t rttPreviewsRenderedTotal = 0;
    std::uint64_t gpuPickingQueriesExecutedTotal = 0;
    std::uint64_t snapshotsCapturedTotal = 0;
    std::uint64_t uiWebMediaFramesUploadedTotal = 0;
    std::uint64_t sanitizedDarkUiColorsTotal = 0;
};

struct NativeF4cExecutionRequest
{
    Id frameNumber = 1;
    Id deviceEpoch = 1;
    Extent renderExtent{64, 36};
    Extent outputExtent{128, 72};
    float dpiScale = 1.0f;
    NativeUpscaleMode upscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
    DlssQuality dlssQuality = DlssQuality::Quality;

    NativeF4cSessionDependencies sessionDependencies{};
    NativeF4bExecutionRequest worldRequest{};
    std::uint32_t syncInterval = 0u;
    bool enablePresentedBackbufferReadback = false;

#if defined(_WIN32)
    HWND targetHwnd = nullptr;
    NativeM6FramePacket uiAndToolsPacket{};
    NativeSwapChainOutputMode swapChainOutputMode =
        NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
    NativeDisplayPolicyInput displayPolicyInput{};
#endif
};

struct NativeF4cTickReceipt
{
    NativeF4cProfileCheck profileCheck = NativeF4cProfileCheck::RejectedBridgeUnavailable;
    NativeF4cSessionPhase sessionPhase = NativeF4cSessionPhase::ActiveWorldSession;
    Id deviceEpoch = 0;
    Id frameNumber = 0;
    Extent renderExtent{};
    Extent outputExtent{};

    bool glWorldOrUiProducerUsed = false;
    bool glToD3d12InputCopyUsed = false;
    bool d3d12ToGlOutputHandoffUsed = false;
    bool f4bGlToolExceptionsRetired = false;
    bool legacyGlSwapBuffersSuppressed = false;
    bool dxgiSwapChainPresentExecuted = false;
    bool consumerRetiredStrictlyAfterPresent = false;
    bool uiDarkSurfaceContractVerified = false;
    bool coherentFullSessionFrameVerified = false;

    std::uint32_t sanitizedDarkUiColorCount = 0;
    std::uint32_t maxPresentedUiChannelValue = 0;

    NativeF4bTickReceipt worldReceipt{};
    NativeF4cSessionTelemetry sessionTelemetry{};

#if defined(_WIN32)
    NativeMainWindowPresentReceipt presentReceipt{};
#endif
};

// ============================================================================
// Pure Pre-Execution F4c Admission Gate
// ============================================================================
inline NativeF4cProfileCheck evaluateNativeF4cProfileAdmission(
    const NativeF4cExecutionRequest& request,
    std::uint64_t expectedDeviceEpoch) noexcept
{
    if (expectedDeviceEpoch == 0 ||
        request.deviceEpoch != expectedDeviceEpoch ||
        request.frameNumber == 0 ||
        !request.renderExtent.valid() ||
        !request.outputExtent.valid() ||
        !std::isfinite(request.dpiScale) ||
        request.dpiScale < 1.0f ||
        request.dpiScale > 2.0f)
    {
        return NativeF4cProfileCheck::RejectedInvalidPacketOrEpoch;
    }

    const auto& deps = request.sessionDependencies;

    // 1. Reject any GL producer, GL shader parameter, GL->D3D12 input copy, or D3D12->GL output handoff
    if (deps.glWorldProducerActive ||
        deps.glUiOrHudProducerActive ||
        deps.glToolOrPickingProducerActive ||
        deps.glToD3d12InputCopyRequested ||
        deps.d3d12ToGlOutputHandoffRequested ||
        deps.activeGlShaderParameterCount != 0u)
    {
        return NativeF4cProfileCheck::RejectedGlProducerOrInteropHandoff;
    }

    const bool worldPhase =
        (deps.sessionPhase == NativeF4cSessionPhase::ActiveWorldSession ||
         deps.sessionPhase == NativeF4cSessionPhase::RegionCrossingInWorld);
    if (worldPhase)
    {
        if (request.worldRequest.dependencies.hasGlProducerOrInputCopyRequest())
        {
            return NativeF4cProfileCheck::RejectedGlProducerOrInteropHandoff;
        }
    }

    // 2. Reject any unretired F4b GL tool exception
    if (!deps.unretiredF4bGlToolExceptions.empty() ||
        (worldPhase && !request.worldRequest.dependencies.glToolExceptions.empty()))
    {
        return NativeF4cProfileCheck::RejectedUnretiredF4bGlToolException;
    }

    // 3. Enforce single exclusive presenter ownership and GL swapBuffers suppression
    if (deps.sessionPhase != NativeF4cSessionPhase::SessionShutdownDrain)
    {
        if (deps.activePresenter != Presenter::Native ||
            !deps.legacyGlSwapBuffersSuppressed ||
            !deps.dxgiSwapChainBound)
        {
            return NativeF4cProfileCheck::RejectedDualOrInvalidPresenterOwnership;
        }
    }
    else
    {
        if (!deps.legacyGlSwapBuffersSuppressed)
        {
            return NativeF4cProfileCheck::RejectedDualOrInvalidPresenterOwnership;
        }
    }

    // 4. Validate UI Color-Space & Dark-Gray/Black Surface Prevention Contract
    if (!deps.uiColorContract.valid())
    {
        return NativeF4cProfileCheck::RejectedUiColorSpaceOrDarkSurfaceContract;
    }

#if defined(_WIN32)
    if (deps.sessionPhase != NativeF4cSessionPhase::SessionShutdownDrain)
    {
        NativeM6FramePacket probeUi = request.uiAndToolsPacket;
        if (!sanitizeAndValidateF4cUiColors(probeUi, deps.uiColorContract, nullptr))
        {
            return NativeF4cProfileCheck::RejectedUiColorSpaceOrDarkSurfaceContract;
        }
    }
#endif

    return NativeF4cProfileCheck::AdmittedFullNativeSession;
}

} // namespace firedodo_native
