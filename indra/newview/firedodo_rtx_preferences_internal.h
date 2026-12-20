// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef LL_FIREDODO_RTX_PREFERENCES_INTERNAL_H
#define LL_FIREDODO_RTX_PREFERENCES_INTERNAL_H

#include <cstdint>

enum class EFiredodoGPUVendor
{
    Unknown = 0,
    NVIDIA,
    AMD,
    Intel
};

namespace firedodo_rtx
{
constexpr EFiredodoGPUVendor adapterVendor(std::uint32_t id) noexcept
{
    switch (id)
    {
        case 0x10DEu: return EFiredodoGPUVendor::NVIDIA;
        case 0x1002u:
        case 0x1022u: return EFiredodoGPUVendor::AMD;
        case 0x8086u: return EFiredodoGPUVendor::Intel;
        default: return EFiredodoGPUVendor::Unknown;
    }
}

enum class NativeUpscalerStatus { Native, RequestedInactive, RequestedUnavailable, ActiveDlss };

constexpr NativeUpscalerStatus nativeUpscaler(EFiredodoGPUVendor vendor, bool adapterEligible,
                                              bool requested, bool usedDlss) noexcept
{
    if (!requested) return NativeUpscalerStatus::Native;
    if (vendor != EFiredodoGPUVendor::NVIDIA || !adapterEligible)
        return NativeUpscalerStatus::RequestedUnavailable;
    return usedDlss ? NativeUpscalerStatus::ActiveDlss : NativeUpscalerStatus::RequestedInactive;
}

constexpr const char* nativeUpscalerName(NativeUpscalerStatus status) noexcept
{
    return status == NativeUpscalerStatus::ActiveDlss ? "NVIDIA DLSS" : "Off (Native)";
}

constexpr const char* nativeUpscalerTooltip(NativeUpscalerStatus status) noexcept
{
    switch (status)
    {
        case NativeUpscalerStatus::RequestedInactive: return "DLSS is requested but inactive. Native rendering is in use.";
        case NativeUpscalerStatus::RequestedUnavailable: return "The requested DLSS mode is unavailable on this adapter. Native rendering is in use.";
        case NativeUpscalerStatus::ActiveDlss: return "NVIDIA DLSS is active.";
        default: return "Native rendering is in use.";
    }
}

enum class VerifiedPresentationMode
{
    Unknown,
    ComposedFlip,
    IndependentFlip,
    HardwareComposedIndependentFlip,
    DirectFlip
};

constexpr const char* presentationModeLabel(VerifiedPresentationMode mode) noexcept
{
    switch (mode)
    {
        case VerifiedPresentationMode::ComposedFlip: return "Composed Flip";
        case VerifiedPresentationMode::IndependentFlip: return "Independent Flip";
        case VerifiedPresentationMode::HardwareComposedIndependentFlip: return "Hardware Composed Independent Flip";
        case VerifiedPresentationMode::DirectFlip: return "DirectFlip";
        default: return "Unverified";
    }
}

// DXGI format values are checked against the platform enum in the OSD TU.
constexpr std::uint32_t kDxgiRgba8Unorm = 28u;
constexpr std::uint32_t kDxgiRgb10a2Unorm = 24u;
constexpr const char* swapChainFormatLabel(std::uint32_t format) noexcept
{
    switch (format)
    {
        case kDxgiRgba8Unorm: return "R8G8B8A8_UNORM";
        case kDxgiRgb10a2Unorm: return "R10G10B10A2_UNORM";
        default: return "Unknown format";
    }
}

constexpr const char* nativeSwapChainModel = "Flip Discard";

// This renderer has no verified per-present composition observation provider.
constexpr VerifiedPresentationMode nativePresentationMode = VerifiedPresentationMode::Unknown;
struct SuperResolutionPreference
{
    const char* label;
    const char* tooltip;
    bool canSelect;
};

constexpr SuperResolutionPreference superResolutionPreference(bool nativeSwapChain,
                                                               bool isNvidia,
                                                               bool dlssAdapterEligible) noexcept
{
    if (nativeSwapChain && (!isNvidia || !dlssAdapterEligible))
    {
        return {"Super Resolution Unavailable:", "Native DirectX 12 uses regular rendering on this adapter.", false};
    }
    if (isNvidia)
    {
        return {"Requested DLSS Mode:", "The viewer applies DLSS when its runtime accepts the requested mode.", true};
    }
    return {"Requested Super Resolution Mode:", "Selects a preset for the current renderer.", true};
}
}

#endif
