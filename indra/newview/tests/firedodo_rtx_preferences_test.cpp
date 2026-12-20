// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_rtx_preferences_internal.h"

#include <string_view>

using firedodo_rtx::superResolutionPreference;

constexpr auto nativeDlss = superResolutionPreference(true, true, true);
static_assert(nativeDlss.canSelect && std::string_view(nativeDlss.label) == "Requested DLSS Mode:");
static_assert(!superResolutionPreference(true, true, false).canSelect);

constexpr auto nonNvidiaNative = superResolutionPreference(true, false, false);
static_assert(!nonNvidiaNative.canSelect && std::string_view(nonNvidiaNative.label) == "Super Resolution Unavailable:");
static_assert(!superResolutionPreference(true, false, true).canSelect);

constexpr auto nonNvidiaLegacy = superResolutionPreference(false, false, false);
static_assert(nonNvidiaLegacy.canSelect && std::string_view(nonNvidiaLegacy.label) == "Requested Super Resolution Mode:");
static_assert(superResolutionPreference(false, true, false).canSelect);

using firedodo_rtx::NativeUpscalerStatus;
using firedodo_rtx::VerifiedPresentationMode;
using firedodo_rtx::adapterVendor;
using firedodo_rtx::nativeUpscaler;
using firedodo_rtx::nativeUpscalerName;
using firedodo_rtx::presentationModeLabel;

constexpr auto amd = adapterVendor(0x1002u);
constexpr auto intel = adapterVendor(0x8086u);
constexpr auto nvidia = adapterVendor(0x10deu);
static_assert(amd == EFiredodoGPUVendor::AMD && adapterVendor(0x1022u) == amd);
static_assert(intel == EFiredodoGPUVendor::Intel && nvidia == EFiredodoGPUVendor::NVIDIA);
static_assert(adapterVendor(0x1234u) == EFiredodoGPUVendor::Unknown);

static_assert(nativeUpscaler(amd, false, false, false) == NativeUpscalerStatus::Native);
static_assert(nativeUpscaler(intel, false, false, false) == NativeUpscalerStatus::Native);
static_assert(nativeUpscaler(amd, true, true, true) == NativeUpscalerStatus::RequestedUnavailable);
static_assert(nativeUpscaler(intel, true, true, true) == NativeUpscalerStatus::RequestedUnavailable);
static_assert(std::string_view(nativeUpscalerName(nativeUpscaler(amd, true, true, true))) == "Off (Native)");
static_assert(std::string_view(nativeUpscalerName(nativeUpscaler(intel, true, true, true))) == "Off (Native)");
static_assert(nativeUpscaler(nvidia, true, true, false) == NativeUpscalerStatus::RequestedInactive);
static_assert(nativeUpscaler(nvidia, true, true, true) == NativeUpscalerStatus::ActiveDlss);
static_assert(nativeUpscaler(nvidia, false, true, true) == NativeUpscalerStatus::RequestedUnavailable);
static_assert(nativeUpscaler(nvidia, true, false, true) == NativeUpscalerStatus::Native);
static_assert(std::string_view(nativeUpscalerName(NativeUpscalerStatus::ActiveDlss)) == "NVIDIA DLSS");

static_assert(std::string_view(firedodo_rtx::nativeSwapChainModel) == "Flip Discard");
static_assert(std::string_view(firedodo_rtx::swapChainFormatLabel(28u)) == "R8G8B8A8_UNORM");
static_assert(std::string_view(firedodo_rtx::swapChainFormatLabel(24u)) == "R10G10B10A2_UNORM");
static_assert(std::string_view(firedodo_rtx::swapChainFormatLabel(0u)) == "Unknown format");
static_assert(std::string_view(presentationModeLabel(firedodo_rtx::nativePresentationMode)) == "Unverified");
static_assert(std::string_view(presentationModeLabel(VerifiedPresentationMode::ComposedFlip)) == "Composed Flip");
static_assert(std::string_view(presentationModeLabel(VerifiedPresentationMode::IndependentFlip)) == "Independent Flip");
static_assert(std::string_view(presentationModeLabel(VerifiedPresentationMode::HardwareComposedIndependentFlip)) ==
              "Hardware Composed Independent Flip");
static_assert(std::string_view(presentationModeLabel(VerifiedPresentationMode::DirectFlip)) == "DirectFlip");
