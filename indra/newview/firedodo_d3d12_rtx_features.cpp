// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// <FS:Firedodo>
// firedodo_d3d12_rtx_features.cpp
// D3D12 SwapChain, Present, HDR10 ColorSpace, Debug OSD, and Retired RTX Feature Stubs Facade.

#include "llviewerprecompiledheaders.h"
#include "llappviewer.h"
#include "llframetimer.h"
#include "llwindow.h"
#include <dxgi1_5.h>
#include "firedodo_render_bridge_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_caps_internal.h"
#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_dxr_static_arena_policy.h"
#include "firedodo_dxr_quality_tier.h"
#include "firedodo_framegen_submission.h"
#include "firedodo_rr_guide_submission.h"
#include "firedodo_rr_guide_probe.h"
#include "firedodo_streamline_runtime.h"
#include "firedodo_fsr3_runtime.h"
namespace firedodo_streamline
{
void* detachReflexFrameTokenForPresent() noexcept;
void bindWorkerReflexFrameToken(void* token) noexcept;
void releaseWorkerReflexFrameToken() noexcept;
}
namespace
{
ID3D12CommandAllocator* sFsrFgAllocs[3] = {};
UINT64 sFsrFgSlotFence[3] = {};
ID3D12GraphicsCommandList* sFsrFgCmdList = nullptr;
ID3D12Device* sFsrFgDev = nullptr;
bool sFsr3FgWrapFailedForSession = false;

void releaseFsrFgCmdResources() noexcept
{
    if (sFsrFgCmdList)
    {
        sFsrFgCmdList->Release();
        sFsrFgCmdList = nullptr;
    }
    for (int i = 0; i < 3; ++i)
    {
        if (sFsrFgAllocs[i])
        {
            sFsrFgAllocs[i]->Release();
            sFsrFgAllocs[i] = nullptr;
        }
        sFsrFgSlotFence[i] = 0u;
    }
    sFsrFgDev = nullptr;
}
} // namespace

#include "firedodo_streamline_framegen_delivery.h"
#include "firedodo_streamline_fg_active_pilot.h"
#include "firedodo_native_present_observer.h"
#include "firedodo_native_rtx_budget_probe.h"
#include "wildfire_film.h"

#include <algorithm>
#include <d3d12sdklayers.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002u
#endif

#include "firedodo_d3d12_rtx_shared_internal.h"
#include "firedodo_d3d12_rtx_dlss_and_reflex_internal.h"
#include "firedodo_d3d12_rtx_dxr_raytracing_internal.h"
#include "firedodo_d3d12_rtx_dxr_bvh_internal.h"

using namespace firedodo_d3d12_rtx;

namespace
{
bool sSwapChainAllowTearingSupported = false;
std::atomic<bool> sPendingDeviceLostDialog{false};
std::atomic<U32> sPendingDeviceLostReason{0u};

bool firedodoSuppressErrorDialogsForTest() noexcept
{
    const char* headless = std::getenv("FIREDODO_HEADLESS_TEST");
    if (headless && (headless[0] == '1' || _stricmp(headless, "true") == 0)) return true;
    const char* noDialogs = std::getenv("FIREDODO_DISABLE_ERROR_DIALOGS");
    if (noDialogs && (noDialogs[0] == '1' || _stricmp(noDialogs, "true") == 0)) return true;
    return false;
}

enum class Hdr10EnvMode : uint8_t
{
    Auto = 0u,
    ForceOff = 1u,
    ForceOn = 2u
};

Hdr10EnvMode queryHdr10EnvMode() noexcept
{
    const char* envVal = std::getenv("FIREDODO_D3D12_HDR10");
    if (!envVal || envVal[0] == '\0')
    {
        return Hdr10EnvMode::Auto;
    }
    if (envVal[0] == '0' || _stricmp(envVal, "false") == 0 || _stricmp(envVal, "off") == 0)
    {
        return Hdr10EnvMode::ForceOff;
    }
    if (envVal[0] == '1' || _stricmp(envVal, "true") == 0 || _stricmp(envVal, "on") == 0)
    {
        return Hdr10EnvMode::ForceOn;
    }
    return Hdr10EnvMode::Auto;
}

struct WindowHdr10ProbeResult
{
    HMONITOR monitor = nullptr;
    bool monitorIsHdr10 = false;
    float maxLuminanceNits = 1000.0f;
    float maxFullFrameLuminanceNits = 800.0f;
    float minLuminanceNits = 0.001f;
    float redPrimary[2] = { 0.708f, 0.292f };
    float greenPrimary[2] = { 0.170f, 0.797f };
    float bluePrimary[2] = { 0.131f, 0.046f };
    float whitePoint[2] = { 0.3127f, 0.3290f };
};

HMONITOR sCurrentSwapChainMonitor = nullptr;
void*    sCachedMonitorHwnd = nullptr;
S32      sCachedMonitorWinW = 0;
S32      sCachedMonitorWinH = 0;
HMONITOR sCachedWindowMonitor = nullptr;
float    sDisplayMaxFullFrameLuminance = 800.0f;
constexpr float kHdr10PaperWhiteNits = 203.0f;

float queryConfiguredHdr10PaperWhiteNits() noexcept
{
    if (gSavedSettings.controlExists("RenderHDR10PaperWhiteNits"))
    {
        const float nits = static_cast<float>(gSavedSettings.getF32("RenderHDR10PaperWhiteNits"));
        if (std::isfinite(nits) && nits >= 80.0f && nits <= 400.0f)
        {
            return nits;
        }
    }
    return kHdr10PaperWhiteNits;
}

WindowHdr10ProbeResult probeWindowHdr10Display(
    HWND winHwnd,
    ID3D12Device* dev,
    IDXGIFactory1* optFactory) noexcept
{
    WindowHdr10ProbeResult res{};
    res.monitor = winHwnd ? MonitorFromWindow(winHwnd, MONITOR_DEFAULTTONEAREST) : nullptr;

    IDXGIFactory1* factory = optFactory;
    bool releaseFactory = false;
    if (!factory && pfn_CreateDXGIFactory1)
    {
        if (SUCCEEDED(pfn_CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory)
        {
            releaseFactory = true;
        }
        else
        {
            factory = nullptr;
        }
    }
    if (!factory)
    {
        return res;
    }

    const LUID devLuid = dev ? dev->GetAdapterLuid() : LUID{ 0, 0 };
    const bool haveDevLuid = (dev != nullptr);

    auto inspectAdapterOutputs = [&](IDXGIAdapter1* adapter, bool requireMonitorMatch) -> bool
    {
        if (!adapter)
        {
            return false;
        }
        for (UINT outIdx = 0u;; ++outIdx)
        {
            IDXGIOutput* output = nullptr;
            if (adapter->EnumOutputs(outIdx, &output) == DXGI_ERROR_NOT_FOUND || !output)
            {
                break;
            }
            DXGI_OUTPUT_DESC outDesc = {};
            const bool haveOutDesc = SUCCEEDED(output->GetDesc(&outDesc));
            const bool monMatch = (!requireMonitorMatch) ||
                (res.monitor != nullptr && haveOutDesc && outDesc.Monitor == res.monitor);
            if (monMatch)
            {
                IDXGIOutput6* output6 = nullptr;
                if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&output6))) && output6)
                {
                    DXGI_OUTPUT_DESC1 desc1 = {};
                    if (SUCCEEDED(output6->GetDesc1(&desc1)))
                    {
                        res.monitorIsHdr10 =
                            (desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
                        res.maxLuminanceNits =
                            (desc1.MaxLuminance > 80.0f && std::isfinite(desc1.MaxLuminance))
                            ? desc1.MaxLuminance
                            : 1000.0f;
                        res.maxFullFrameLuminanceNits =
                            (desc1.MaxFullFrameLuminance > 80.0f && std::isfinite(desc1.MaxFullFrameLuminance))
                            ? desc1.MaxFullFrameLuminance
                            : std::min(res.maxLuminanceNits, 800.0f);
                        res.minLuminanceNits =
                            (desc1.MinLuminance >= 0.0f && std::isfinite(desc1.MinLuminance))
                            ? desc1.MinLuminance
                            : 0.001f;
                        if (desc1.RedPrimary[0] > 0.0f || desc1.RedPrimary[1] > 0.0f)
                        {
                            res.redPrimary[0] = desc1.RedPrimary[0];
                            res.redPrimary[1] = desc1.RedPrimary[1];
                            res.greenPrimary[0] = desc1.GreenPrimary[0];
                            res.greenPrimary[1] = desc1.GreenPrimary[1];
                            res.bluePrimary[0] = desc1.BluePrimary[0];
                            res.bluePrimary[1] = desc1.BluePrimary[1];
                            res.whitePoint[0] = desc1.WhitePoint[0];
                            res.whitePoint[1] = desc1.WhitePoint[1];
                        }
                        output6->Release();
                        output->Release();
                        return true;
                    }
                    output6->Release();
                }
            }
            output->Release();
        }
        return false;
    };

    bool foundOutput = false;
    for (int pass = 0; pass < 2 && !foundOutput; ++pass)
    {
        for (UINT adIdx = 0u;; ++adIdx)
        {
            IDXGIAdapter1* adapter = nullptr;
            if (factory->EnumAdapters1(adIdx, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter)
            {
                break;
            }
            DXGI_ADAPTER_DESC1 adDesc = {};
            adapter->GetDesc1(&adDesc);
            const bool sameLuid = haveDevLuid &&
                adDesc.AdapterLuid.LowPart == devLuid.LowPart &&
                adDesc.AdapterLuid.HighPart == devLuid.HighPart;
            if ((pass == 0 && sameLuid) || (pass == 1 && !sameLuid))
            {
                if (inspectAdapterOutputs(adapter, res.monitor != nullptr))
                {
                    foundOutput = true;
                    adapter->Release();
                    break;
                }
            }
            adapter->Release();
        }
    }

    if (!foundOutput)
    {
        IDXGIAdapter1* primaryAdapter = nullptr;
        if (SUCCEEDED(factory->EnumAdapters1(0u, &primaryAdapter)) && primaryAdapter)
        {
            (void)inspectAdapterOutputs(primaryAdapter, false);
            primaryAdapter->Release();
        }
    }

    if (releaseFactory)
    {
        factory->Release();
    }
    return res;
}

bool resolveDesiredHdr10State(const WindowHdr10ProbeResult& probe, Hdr10EnvMode envMode) noexcept
{
    if (envMode == Hdr10EnvMode::ForceOff)
    {
        return false;
    }
    if (envMode == Hdr10EnvMode::ForceOn)
    {
        return true;
    }
    if (gHeadlessClient || gNonInteractive)
    {
        return false;
    }
    // R83 (B13 / Sec 4 #15): Support explicit Auto / On / Off HDR presentation modes
    // while keeping mode 0 backward-compatible with the RenderDirectXHDR checkbox.
    if (gSavedSettings.controlExists("RenderDirectXHDRMode"))
    {
        const U32 hdrMode = gSavedSettings.getU32("RenderDirectXHDRMode");
        if (hdrMode == 1u)
        {
            return probe.monitorIsHdr10;
        }
        if (hdrMode == 2u)
        {
            // Wildfire R159d: Never output un-decoded ST.2084 PQ onto an SDR Windows desktop
            // (monitorIsHdr10 == false), which washes out the entire world; require Windows HDR
            // to be active on the monitor unless overridden via FIREDODO_D3D12_HDR10=1.
            if (!probe.monitorIsHdr10)
            {
                static bool sWarnedHdrForceOnSdrDesktop = false;
                if (!sWarnedHdrForceOnSdrDesktop)
                {
                    sWarnedHdrForceOnSdrDesktop = true;
                    LL_WARNS("Firedodo")
                        << "RenderDirectXHDRMode=2 (Force On HDR10 PQ) requested, but Windows HDR is disabled on this monitor; "
                        << "staying in SDR (R8G8B8A8) until Windows HDR is enabled in Display Settings." << LL_ENDL;
                }
                return false;
            }
            return true;
        }
        if (hdrMode == 3u)
        {
            return false;
        }
    }
    if (gSavedSettings.controlExists("RenderDirectXHDR"))
    {
        // R78 (B13): Always honor the saved RenderDirectXHDR boolean directly (do not fall through on
        // isDefault(), which prevented unchecking the HDR box from turning HDR10 off on HDR displays).
        return static_cast<bool>(gSavedSettings.getBOOL("RenderDirectXHDR")) && probe.monitorIsHdr10;
    }
    return false;
}

bool configureSwapChainHdr10ColorSpaceAndMetadata(
    IDXGISwapChain3* sc3,
    bool wantHdr10,
    Hdr10EnvMode envMode,
    const WindowHdr10ProbeResult& probe,
    float& outPeakNits,
    float& outMinNits) noexcept
{
    outPeakNits = (probe.maxLuminanceNits > 80.0f) ? probe.maxLuminanceNits : 1000.0f;
    // R83 (B13 / Sec 4 #15): Allow manual HDR10 peak-nits calibration override when EDID reports inaccurate values.
    if (gSavedSettings.controlExists("RenderHDR10PeakNitsOverride"))
    {
        const float peakOverride = static_cast<float>(gSavedSettings.getF32("RenderHDR10PeakNitsOverride"));
        if (std::isfinite(peakOverride) && peakOverride > 0.0f)
        {
            outPeakNits = std::clamp(peakOverride, 200.0f, 4000.0f);
        }
    }
    outMinNits = (probe.minLuminanceNits >= 0.0f) ? probe.minLuminanceNits : 0.001f;
    const float maxFullFrameNits = std::min(
        outPeakNits,
        (probe.maxFullFrameLuminanceNits > 80.0f)
        ? probe.maxFullFrameLuminanceNits
        : std::min(outPeakNits, 800.0f));
    sDisplayMaxFullFrameLuminance = maxFullFrameNits;
    sCurrentSwapChainMonitor = probe.monitor;

    const float paperWhiteNits = queryConfiguredHdr10PaperWhiteNits();
    if (!sc3)
    {
        firedodoSetDirectNativeHdr10DisplayConfig(false, paperWhiteNits, outPeakNits, maxFullFrameNits);
        return false;
    }

    IDXGISwapChain4* sc4 = nullptr;
    (void)sc3->QueryInterface(__uuidof(IDXGISwapChain4), reinterpret_cast<void**>(&sc4));

    bool hdrActive = false;
    if (wantHdr10)
    {
        UINT csSupport = 0u;
        const HRESULT hrSupport = sc3->CheckColorSpaceSupport(
            DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020,
            &csSupport);
        const bool canPresentHdr10 =
            SUCCEEDED(hrSupport) &&
            ((csSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0u);
        if (canPresentHdr10 || envMode == Hdr10EnvMode::ForceOn)
        {
            const HRESULT hrCs = sc3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
            hdrActive = SUCCEEDED(hrCs) || (envMode == Hdr10EnvMode::ForceOn);
            if (sc4 && hdrActive)
            {
                auto encodeChromaticity50000 = [](float v) -> UINT16
                {
                    const float clamped = std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f);
                    return static_cast<UINT16>(clamped * 50000.0f + 0.5f);
                };
                DXGI_HDR_METADATA_HDR10 meta = {};
                meta.RedPrimary[0] = encodeChromaticity50000(probe.redPrimary[0]);
                meta.RedPrimary[1] = encodeChromaticity50000(probe.redPrimary[1]);
                meta.GreenPrimary[0] = encodeChromaticity50000(probe.greenPrimary[0]);
                meta.GreenPrimary[1] = encodeChromaticity50000(probe.greenPrimary[1]);
                meta.BluePrimary[0] = encodeChromaticity50000(probe.bluePrimary[0]);
                meta.BluePrimary[1] = encodeChromaticity50000(probe.bluePrimary[1]);
                meta.WhitePoint[0] = encodeChromaticity50000(probe.whitePoint[0]);
                meta.WhitePoint[1] = encodeChromaticity50000(probe.whitePoint[1]);
                meta.MaxMasteringLuminance =
                    static_cast<UINT>(std::clamp(outPeakNits, 100.0f, 10000.0f) + 0.5f);
                meta.MinMasteringLuminance =
                    static_cast<UINT>(std::clamp(outMinNits * 10000.0f, 1.0f, 50000.0f) + 0.5f);
                meta.MaxContentLightLevel =
                    static_cast<UINT16>(std::clamp(outPeakNits, 100.0f, 10000.0f) + 0.5f);
                meta.MaxFrameAverageLightLevel =
                    static_cast<UINT16>(std::clamp(maxFullFrameNits, 80.0f, 10000.0f) + 0.5f);
                (void)sc4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10, sizeof(meta), &meta);
            }
        }
    }

    if (!hdrActive)
    {
        (void)sc3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        if (sc4)
        {
            (void)sc4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_NONE, 0u, nullptr);
        }
    }

    if (sc4)
    {
        sc4->Release();
    }

    firedodoSetDirectNativeHdr10DisplayConfig(hdrActive, paperWhiteNits, outPeakNits, maxFullFrameNits);
    return hdrActive;
}

std::atomic<ID3D12Resource*> sLastDxrShadowHitDistRes{nullptr};
std::atomic<ID3D12Resource*> sPrevFrameDxrShadowMaskRes{nullptr};
std::atomic<ID3D12Resource*> sCurrentFrameDxrSunShadowRes{nullptr};
} // namespace

ID3D12Resource* firedodoGetLastDxrShadowHitDistResource() noexcept
{
    return sLastDxrShadowHitDistRes.load(std::memory_order_acquire);
}

ID3D12Resource* firedodoGetPrevFrameDxrShadowMaskResource() noexcept
{
    return sPrevFrameDxrShadowMaskRes.load(std::memory_order_acquire);
}

// The mask of the picture before, resampled to the size the world has now.
void firedodoPublishPrevFrameDxrShadowMaskResource(ID3D12Resource* mask) noexcept
{
    sPrevFrameDxrShadowMaskRes.store(mask, std::memory_order_release);
}

void firedodoInvalidatePrevFrameDxrShadowMaskResource() noexcept
{
    sPrevFrameDxrShadowMaskRes.store(nullptr, std::memory_order_release);
    sCurrentFrameDxrSunShadowRes.store(nullptr, std::memory_order_release);
    sLastDxrShadowHitDistRes.store(nullptr, std::memory_order_release);
}

void FiredodoRenderBridge::renderDebugOverlay(S32 screenWidth, S32 screenHeight)
{
    static LLCachedControl<bool> showOverlay(gSavedSettings, "RenderFiredodoDebugOverlay", true);
    if (!showOverlay() || !gViewerWindow || !mInitialized)
    {
        return;
    }

    LLFontGL* font = LLFontGL::getFontMonospace();
    if (!font)
    {
        font = LLFontGL::getFontSansSerif();
    }
    if (!font)
    {
        return;
    }

    std::uint32_t activeRenderW = 0u;
    std::uint32_t activeRenderH = 0u;
    std::uint32_t activeOutW = 0u;
    std::uint32_t activeOutH = 0u;
    S32 nativeW = (mSwapChainWidth > 0u)
        ? static_cast<S32>(mSwapChainWidth)
        : (gPipeline.mRT ? gPipeline.mRT->width : screenWidth);
    S32 nativeH = (mSwapChainHeight > 0u)
        ? static_cast<S32>(mSwapChainHeight)
        : (gPipeline.mRT ? gPipeline.mRT->height : screenHeight);
    S32 renderW = nativeW;
    S32 renderH = nativeH;
    if (firedodoGetNativeD3D12ActiveRenderSize(&activeRenderW, &activeRenderH, &activeOutW, &activeOutH) &&
        activeRenderW > 0u && activeRenderH > 0u && activeOutW > 0u && activeOutH > 0u)
    {
        renderW = static_cast<S32>(activeRenderW);
        renderH = static_cast<S32>(activeRenderH);
        nativeW = static_cast<S32>(activeOutW);
        nativeH = static_cast<S32>(activeOutH);
    }
    const F32 scalePct = (nativeW > 0)
        ? (100.0f * static_cast<F32>(renderW) / static_cast<F32>(nativeW))
        : 100.0f;

    std::string dlssModeStr = "Disabled";
    static LLCachedControl<U32> fsaaType(gSavedSettings, "RenderFSAAType", 0);
    const EFiredodoDLSSMode curDlssMode = getDLSSMode();
    const bool dlssRequested = fsaaType() == 3 && curDlssMode != EFiredodoDLSSMode::Disabled;
    const auto vendor = getPresentationGpuVendor();
    const auto upscaling = getNativeUpscalerStatus(dlssRequested);
    const bool dlssActive = upscaling == firedodo_rtx::NativeUpscalerStatus::ActiveDlss;
    if (dlssRequested)
    {
        switch (curDlssMode)
        {
            case EFiredodoDLSSMode::UltraPerformance:
                dlssModeStr = "Ultra Performance";
                break;
            case EFiredodoDLSSMode::Performance:
                dlssModeStr = "Performance";
                break;
            case EFiredodoDLSSMode::Balanced:
                dlssModeStr = "Balanced";
                break;
            case EFiredodoDLSSMode::Quality:
                dlssModeStr = "Quality";
                break;
            case EFiredodoDLSSMode::DLAA:
                dlssModeStr = "DLAA Native";
                break;
            default:
                dlssModeStr = "Enabled";
                break;
        }
    }

    const F32 statFPS = static_cast<F32>(LLTrace::get_frame_recording().getPeriodMeanPerSec(LLStatViewer::FPS));

    std::vector<std::pair<std::string, LLColor4>> lines;
    lines.reserve(12);

    if (vendor == EFiredodoGPUVendor::AMD)
    {
        lines.push_back({ "[ FIREDODO AMD D3D12 PIPELINE ]", LLColor4(0.92f, 0.35f, 0.25f, 1.0f) });
    }
    else if (vendor == EFiredodoGPUVendor::Intel)
    {
        lines.push_back({ "[ FIREDODO INTEL D3D12 PIPELINE ]", LLColor4(0.2f, 0.55f, 1.0f, 1.0f) });
    }
    else if (vendor == EFiredodoGPUVendor::NVIDIA)
    {
        lines.push_back({ mDLSSSupported ? "[ FIREDODO NVIDIA RTX D3D12 PIPELINE ]" : "[ FIREDODO NVIDIA D3D12 PIPELINE ]",
                          LLColor4(0.46f, 0.73f, 0.0f, 1.0f) });
    }
    else
    {
        lines.push_back({ "[ FIREDODO D3D12 PIPELINE ]", LLColor4(0.7f, 0.7f, 0.7f, 1.0f) });
    }

    firedodo_fsr3::LiveTelemetry fsrTel{};
    firedodo_fsr3::queryTelemetry(fsrTel);

    static auto sFsrFpsLastTime = std::chrono::steady_clock::now();
    static std::uint64_t sFsrGenFpsLastCount = 0u;
    static std::uint64_t sAppPresentLastCount = 0u;
    static double sFsrGenFps = 0.0;
    static double sAppRenderFps = 0.0;
    {
        const auto nowTp = std::chrono::steady_clock::now();
        if (!fsrTel.frameGenActive || fsrTel.generatedFrames < sFsrGenFpsLastCount || mD3D12PresentCount < sAppPresentLastCount)
        {
            sFsrGenFps = 0.0;
            sAppRenderFps = 0.0;
            sFsrGenFpsLastCount = fsrTel.generatedFrames;
            sAppPresentLastCount = mD3D12PresentCount;
            sFsrFpsLastTime = nowTp;
        }
        else
        {
            const double dtSec = std::chrono::duration<double>(nowTp - sFsrFpsLastTime).count();
            if (dtSec >= 0.5)
            {
                const std::uint64_t deltaGen = fsrTel.generatedFrames - sFsrGenFpsLastCount;
                const std::uint64_t deltaApp = mD3D12PresentCount - sAppPresentLastCount;
                const double instGenFps = static_cast<double>(deltaGen) / dtSec;
                const double instAppFps = static_cast<double>(deltaApp) / dtSec;
                sFsrGenFps = (sFsrGenFps > 0.1) ? (sFsrGenFps * 0.4 + instGenFps * 0.6) : instGenFps;
                sAppRenderFps = (sAppRenderFps > 0.1) ? (sAppRenderFps * 0.4 + instAppFps * 0.6) : instAppFps;
                sFsrGenFpsLastCount = fsrTel.generatedFrames;
                sAppPresentLastCount = mD3D12PresentCount;
                sFsrFpsLastTime = nowTp;
            }
        }
    }

    double hudDisplayedFps = static_cast<double>(statFPS);
    char fpsBuf[160];
    if (firedodo_sl::sRuntime.dlssGActive)
    {
        snprintf(fpsBuf, sizeof(fpsBuf), "FPS: %.1f [Streamline v2 DLSS-G Active]", statFPS);
    }
    else if (fsrTel.frameGenActive && fsrTel.generatedFrames > 0u)
    {
        // LLStatViewer::FPS counts 2 per frame while FSR3 FG is active so the status bar
        // displays true Displayed FPS. Measure real app render FPS from mD3D12PresentCount
        // delta so the Debug HUD matches the status bar instead of triple-counting.
        const double appRenderFps = (sAppRenderFps > 0.5)
            ? sAppRenderFps
            : (static_cast<double>(statFPS) * 0.5);
        const double genFps = (sFsrGenFps > 0.5)
            ? sFsrGenFps
            : appRenderFps;
        hudDisplayedFps = appRenderFps + genFps;
        snprintf(fpsBuf, sizeof(fpsBuf), "FPS: %.1f Displayed (%.1f Render + %.1f Gen) [AMD FSR %s FG]",
                 hudDisplayedFps, appRenderFps, genFps, fsrTel.frameGenVersion);
    }
    else if (fsrTel.frameGenActive)
    {
        snprintf(fpsBuf, sizeof(fpsBuf), "FPS: %.1f [AMD FSR %s FG Armed]", statFPS, fsrTel.frameGenVersion);
    }
    else
    {
        snprintf(fpsBuf, sizeof(fpsBuf), "FPS: %.1f", statFPS);
    }
    const LLColor4 fpsColor = (hudDisplayedFps >= 55.0)
        ? LLColor4(0.3f, 1.0f, 0.4f, 1.0f)
        : ((hudDisplayedFps >= 30.0) ? LLColor4(1.0f, 0.85f, 0.2f, 1.0f) : LLColor4(1.0f, 0.35f, 0.35f, 1.0f));
    lines.push_back({ fpsBuf, fpsColor });

    char gpuBuf[256];
    const auto& gpuName = mD3D12Initialized ? mD3D12StatusName : mGPUModelName;
    const U64 vram = mD3D12Initialized ? mD3D12StatusDedicatedVramBytes : mDedicatedVRAMBytes;
    snprintf(gpuBuf, sizeof(gpuBuf), "GPU: %s (%llu MB VRAM)",
             gpuName.c_str(),
             static_cast<unsigned long long>(vram >> 20));
    lines.push_back({ gpuBuf, LLColor4(0.9f, 0.95f, 1.0f, 1.0f) });

    static LLCachedControl<U32> fsr3ModeSetting(gSavedSettings, "RenderFSR3Mode", 1u);
    static const char* const kFsr3ModeNames[] = { "Native AA", "Quality", "Balanced", "Performance", "Ultra Perf" };
    const char* fsr3ModeName = kFsr3ModeNames[std::min<U32>(fsr3ModeSetting(), 4u)];
    const bool fsr3Selected = (fsaaType() == 4u);
    const bool fsr3ActiveOsd = fsr3Selected && fsrTel.upscalerActive;

    char srBuf[176];
    if (dlssActive)
    {
        snprintf(srBuf, sizeof(srBuf), "Super Res: NVIDIA DLSS %s [Pre-Tonemap HDR] (%llu frames)",
                 dlssModeStr.c_str(), static_cast<unsigned long long>(mDLSSEvaluationCount));
    }
    else if (fsr3ActiveOsd)
    {
        snprintf(srBuf, sizeof(srBuf), "Super Res: AMD FSR %s (%s) [Pre-Tonemap HDR]",
                 fsrTel.upscalerVersion, fsr3ModeName);
    }
    else if (fsr3Selected)
    {
        snprintf(srBuf, sizeof(srBuf), "Super Res: %s | AMD FSR %s (%s)",
                 firedodo_rtx::nativeUpscalerName(upscaling), fsr3ModeName,
                 fsrTel.upscalerAvailable ? "standby" : "runtime unavailable");
    }
    else if (dlssRequested)
    {
        const char* reason = upscaling == firedodo_rtx::NativeUpscalerStatus::RequestedUnavailable ? "unavailable" : "inactive";
        snprintf(srBuf, sizeof(srBuf), "Super Res: %s | DLSS %s requested (%s)",
                 firedodo_rtx::nativeUpscalerName(upscaling), dlssModeStr.c_str(), reason);
    }
    else
    {
        snprintf(srBuf, sizeof(srBuf), "Super Res: %s", firedodo_rtx::nativeUpscalerName(upscaling));
    }
    lines.push_back({ srBuf, (dlssActive || fsr3ActiveOsd) ? LLColor4(0.3f, 0.85f, 1.0f, 1.0f) : LLColor4(0.7f, 0.7f, 0.7f, 1.0f) });
    if (fsaaType() == 1u || fsaaType() == 2u)
    {
        lines.push_back({ fsaaType() == 1u ? "Anti-aliasing: FXAA selected" : "Anti-aliasing: SMAA selected",
                          LLColor4(0.7f, 0.7f, 0.7f, 1.0f) });
    }

    char resBuf[128];
    snprintf(resBuf, sizeof(resBuf), "Resolution: %dx%d -> %dx%d (Scale: %.1f%%)", renderW, renderH, nativeW, nativeH, scalePct);
    lines.push_back({ resBuf, LLColor4(0.9f, 0.95f, 1.0f, 1.0f) });

    if (dlssActive)
    {
        // R80 (C8): Report actual dynamic Halton jitter phase count derived from live render/output scale.
        const double scaleX = static_cast<double>(std::max(1, nativeW)) / static_cast<double>(std::max(1, renderW));
        const double scaleY = static_cast<double>(std::max(1, nativeH)) / static_cast<double>(std::max(1, renderH));
        const int haltonPhases = std::clamp<int>(
            static_cast<int>(std::lround(8.0 * scaleX * scaleY)), 16, 64);
        char guidBuf[160];
        snprintf(guidBuf, sizeof(guidBuf),
            "3D Guidance: Active (DXGI_FORMAT_R16G16_FLOAT Motion Vectors | %d-phase Halton Jitter)",
            haltonPhases);
        lines.push_back({ guidBuf, LLColor4(0.3f, 1.0f, 0.5f, 1.0f) });
    }

    char fgBuf[224];
    firedodo_streamline::LiveFrameGenTelemetry slFg{};
    firedodo_streamline::queryLiveFrameGenTelemetry(slFg);
    static LLCachedControl<bool> fgRequested(gSavedSettings, "RenderDLSSFrameGen", false);
    static LLCachedControl<bool> fsr3FgRequested(gSavedSettings, "RenderFSR3FrameGen", false);
    if (fsrTel.frameGenActive)
    {
        snprintf(fgBuf, sizeof(fgBuf),
            "Frame Gen: Active (AMD FSR %s | %llu app presents | %llu generated)",
            fsrTel.frameGenVersion,
            static_cast<unsigned long long>(mD3D12PresentCount),
            static_cast<unsigned long long>(fsrTel.generatedFrames));
        lines.push_back({ fgBuf, LLColor4(0.3f, 1.0f, 0.5f, 1.0f) });
    }
    else if (fsr3FgRequested() && fsrTel.frameGenAvailable)
    {
        const char* fgStateStr = sFsr3FgWrapFailedForSession
            ? "swapchain setup failed - see log"
            : (fsrTel.frameGenSwapWrapped ? "swapchain ready, waiting for world" : "initializing swapchain");
        snprintf(fgBuf, sizeof(fgBuf), "Frame Gen: AMD FSR %s Requested (%s)", fsrTel.frameGenVersion, fgStateStr);
        lines.push_back({ fgBuf, LLColor4(0.6f, 0.85f, 0.6f, 1.0f) });
    }
    else if (fgRequested() || (mIsNvidia && (mFrameGenSupported || slFg.runtimeReady || slFg.active)))
    {
        if (slFg.active)
        {
            const auto appPresents = static_cast<unsigned long long>(mD3D12PresentCount);
            snprintf(fgBuf, sizeof(fgBuf),
                "Frame Gen: Active (Streamline 2.14.16 | %llu app presents | SDK: %llu presented, %llu generated)",
                appPresents,
                static_cast<unsigned long long>(slFg.presentedFrames),
                static_cast<unsigned long long>(slFg.generatedFrames));
            lines.push_back({ fgBuf, LLColor4(0.3f, 1.0f, 0.5f, 1.0f) });
        }
        else if (slFg.runtimeReady && mFrameGenSupported)
        {
            snprintf(
                fgBuf,
                sizeof(fgBuf),
                "Frame Gen: %s",
                fgRequested() ? "Requested (waiting for Reflex/world)" : "Ready (Streamline 2.14.16)");
            lines.push_back({ fgBuf, LLColor4(0.6f, 0.85f, 0.6f, 1.0f) });
        }
        else
        {
            const char* reason = (slFg.reason && slFg.reason[0] != '\0')
                ? slFg.reason
                : "Streamline or adapter support missing";
            snprintf(fgBuf, sizeof(fgBuf), "Frame Gen: Unavailable (%s)", reason);
            lines.push_back({ fgBuf, LLColor4(0.6f, 0.6f, 0.6f, 1.0f) });
        }
    }

    if (mD3D12Device && mD3D12SwapChainActive)
    {
        char mcBuf[192];
        snprintf(
            mcBuf,
            sizeof(mcBuf),
            "D3D12 Multi-Core & GPU Offload: %u CPU Cores | %u GPU Transforms | %u Skinned | %u Memo Hits",
            static_cast<unsigned int>(sD3D12MultiCoreWorkerCount),
            static_cast<unsigned int>(sD3D12GpuTransformsLastFrame),
            static_cast<unsigned int>(sD3D12GpuSkinningDrawsLastFrame),
            static_cast<unsigned int>(sD3D12MultiCoreMemoHitsLastFrame));
        lines.push_back({ mcBuf, LLColor4(0.3f, 1.0f, 0.65f, 1.0f) });

        uint32_t bindlessActive = 0u;
        uint32_t indirectActive = 0u;
        uint32_t indirectBuckets = 0u;
        uint64_t gpuBcnTotal = 0ull;
        uint64_t gpuBcnDiskQueued = 0ull;
        firedodoQueryDirectNativePhase11Telemetry(
            &bindlessActive,
            &indirectActive,
            &indirectBuckets,
            &gpuBcnTotal,
            &gpuBcnDiskQueued);

        char bindlessBuf[208];
        snprintf(
            bindlessBuf,
            sizeof(bindlessBuf),
            "Bindless & Indirect: SM 6.6 %s (Tier %u) | ExecuteIndirect %s (%u buckets)",
            bindlessActive ? "Active" : "Fallback",
            static_cast<unsigned int>(sD3D12ResourceBindingTier),
            indirectActive ? "Active" : "CPU-Submit",
            static_cast<unsigned int>(indirectBuckets));
        lines.push_back({
            bindlessBuf,
            bindlessActive ? LLColor4(0.3f, 1.0f, 0.55f, 1.0f) : LLColor4(0.75f, 0.8f, 0.85f, 1.0f)
        });

        char bcnBuf[192];
        snprintf(
            bcnBuf,
            sizeof(bcnBuf),
            "GPU-BCn Pipeline: %llu encoded on GPU | %llu disk-cache queued",
            static_cast<unsigned long long>(gpuBcnTotal),
            static_cast<unsigned long long>(gpuBcnDiskQueued));
        lines.push_back({ bcnBuf, LLColor4(0.35f, 0.95f, 0.8f, 1.0f) });

        uint64_t uiHits = 0ull;
        uint64_t uiMisses = 0ull;
        uint64_t uiBypassed = 0ull;
        bool uiLastFrameHit = false;
        firedodoQueryNativeD3D12UiCacheStats(&uiHits, &uiMisses, &uiBypassed, &uiLastFrameHit);
        const uint64_t uiTotalChecks = uiHits + uiMisses;
        const double uiHitPct = (uiTotalChecks > 0ull)
            ? (100.0 * static_cast<double>(uiHits) / static_cast<double>(uiTotalChecks))
            : 0.0;
        char uiCacheBuf[208];
        snprintf(
            uiCacheBuf,
            sizeof(uiCacheBuf),
            "UI Cache: %.1f%% hit [%s] (%llu hits | %llu misses | %llu bypassed)",
            uiHitPct,
            uiLastFrameHit ? "HIT" : "MISS",
            static_cast<unsigned long long>(uiHits),
            static_cast<unsigned long long>(uiMisses),
            static_cast<unsigned long long>(uiBypassed));
        lines.push_back({
            uiCacheBuf,
            uiLastFrameHit ? LLColor4(0.3f, 1.0f, 0.5f, 1.0f) : LLColor4(0.85f, 0.9f, 0.45f, 1.0f)
        });
    }

    static_assert(firedodo_rtx::kDxgiRgba8Unorm == DXGI_FORMAT_R8G8B8A8_UNORM &&
                  firedodo_rtx::kDxgiRgb10a2Unorm == DXGI_FORMAT_R10G10B10A2_UNORM);
    char swapChainBuf[224];
    if (mD3D12SwapChainActive && !mMainWindowNativePresenterQuarantined)
    {
        const auto* format = firedodo_rtx::swapChainFormatLabel(getNativeSwapChainFormat());
        const auto* model = firedodo_rtx::nativeSwapChainModel;
        const auto* display = firedodo_rtx::presentationModeLabel(firedodo_rtx::nativePresentationMode);
        const bool hdr10Active = mSwapChainFormat == DXGI_FORMAT_R10G10B10A2_UNORM &&
            (mHDRActive || firedodoIsDirectNativeHdr10Active());
        if (hdr10Active)
        {
            // R80 (C8): Report live configured HDR10 paper-white nits instead of hardcoded 203 nits.
            const float livePaperWhiteNits = queryConfiguredHdr10PaperWhiteNits();
            snprintf(swapChainBuf, sizeof(swapChainBuf),
                "HDR10 SwapChain: %s ST.2084 PQ | %s | Present: %s (%.0f nits UI | %.0f/%.0f nits Peak/FF | %llu frames)",
                format, model, display, static_cast<double>(livePaperWhiteNits),
                static_cast<double>(mDisplayMaxLuminance),
                static_cast<double>(sDisplayMaxFullFrameLuminance), static_cast<unsigned long long>(mD3D12PresentCount));
        }
        else
        {
            snprintf(swapChainBuf, sizeof(swapChainBuf),
                "SwapChain: D3D12 (%s | %s | Present: %s | %llu frames)",
                format, model, display, static_cast<unsigned long long>(mD3D12PresentCount));
        }
        lines.push_back({ swapChainBuf, LLColor4(0.3f, 1.0f, 0.5f, 1.0f) });
        const auto cwTelem = nativeContinuousWorldBridgeTelemetry();
        const auto f4bTelem = nativeF4bFullWorldTelemetry();
        const auto* cwOwner = static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
        const std::size_t worldTexCount = (cwOwner && cwOwner->valid()) ? cwOwner->renderer().worldTextures().size() : 0u;
        char cwBuf[224];
        snprintf(cwBuf, sizeof(cwBuf), "Continuous World D3D12: Active [F4b Full World + CopyQueue] (%llu ticks | %llu bound | %zu tex | %llu aux-memo | fence %llu)",
                 static_cast<unsigned long long>(cwTelem.ticksAccepted),
                 static_cast<unsigned long long>(cwTelem.registeredDrawsBound),
                 worldTexCount,
                 static_cast<unsigned long long>(f4bTelem.skippedUnchangedAuxPasses),
                 static_cast<unsigned long long>(cwTelem.lastSealedConsumerValue));
        lines.push_back({ cwBuf, LLColor4(0.3f, 0.95f, 0.85f, 1.0f) });
    }
    else
    {
        lines.push_back({ mMainWindowNativePresenterQuarantined ? "SwapChain: D3D12 (Unavailable)" :
                          "SwapChain: D3D12 (Initializing)", LLColor4(0.7f, 0.7f, 0.7f, 1.0f) });
    }

    char reflexBuf[224];
    if (mReflexActive)
    {
        snprintf(
            reflexBuf,
            sizeof(reflexBuf),
            "Reflex / Latency: %s [%s] (Sim: %.2fms | Sub: %.2fms | GPU: %.2fms | PCLat: %.2fms)",
            sReflexPacer.backendName(),
            (mReflexMode == 2 ? "ON+Boost" : "ON"),
            sReflexPacer.emaSimUs * 0.001,
            sReflexPacer.emaSubmitUs * 0.001,
            sReflexPacer.emaGpuFrameExecUs * 0.001,
            sReflexPacer.emaPcLatencyUs * 0.001);
        lines.push_back({ reflexBuf, LLColor4(0.3f, 1.0f, 0.5f, 1.0f) });
    }
    else if (mReflexSupported)
    {
        snprintf(
            reflexBuf,
            sizeof(reflexBuf),
            "Reflex / Latency: Off [MaxFrameLatency=2] (Sim: %.2fms | Sub: %.2fms | GPU: %.2fms)",
            sReflexPacer.emaSimUs * 0.001,
            sReflexPacer.emaSubmitUs * 0.001,
            sReflexPacer.emaGpuFrameExecUs * 0.001);
        lines.push_back({ reflexBuf, LLColor4(0.6f, 0.6f, 0.6f, 1.0f) });
    }

    const UINT64 totalBvhKb =
        (mTLASSize + mBLASSize + dxrQueryAdditionalBlasBytes()) >> 10;
    if (mDXRActive)
    {
        char dxrBuf[192];
        snprintf(dxrBuf, sizeof(dxrBuf), "DXR Reflections (Single-Bounce HDR): Active [SM 6.6 Bindless RT Tier %s] (%llu rays | BVH %llu KB)",
                 (mRaytracingTier >= 12 ? "1.2" : (mRaytracingTier >= 11 ? "1.1" : "1.0")),
                 static_cast<unsigned long long>(mRaysDispatchedCount),
                 static_cast<unsigned long long>(totalBvhKb));
        lines.push_back({ dxrBuf, LLColor4(0.3f, 1.0f, 0.4f, 1.0f) });
        std::uint32_t ptTier = 0u, ptReason = 0u, ptSkinCap = 0u, ptAvatars = 0u;
        double ptEmaMs = 0.0;
        firedodoGetActiveDxrQualitySnapshot(&ptTier, &ptReason, &ptSkinCap, &ptEmaMs, &ptAvatars);
        char ptBuf[224];
        snprintf(
            ptBuf,
            sizeof(ptBuf),
            "Path Tracing Tier: Tier %u (%s) | Reason: %s | SkinCap: %u | DXR: %.2fms | Avatars: %u",
            ptTier,
            firedodo_dxr_tier::tierName(static_cast<firedodo_dxr_tier::QualityTier>(ptTier)),
            firedodo_dxr_tier::reasonName(static_cast<firedodo_dxr_tier::TransitionReason>(ptReason)),
            ptSkinCap,
            ptEmaMs,
            ptAvatars);
        const LLColor4 ptCol = (ptTier >= 3u)
            ? LLColor4(0.35f, 1.0f, 0.85f, 1.0f)
            : ((ptTier == 2u) ? LLColor4(0.45f, 0.90f, 1.0f, 1.0f) : LLColor4(1.0f, 0.85f, 0.35f, 1.0f));
        lines.push_back({ ptBuf, ptCol });

        bool ommSm69 = false, ommEnabled = false, serHw = false, serActive = false;
        std::uint32_t ommBlasCount = 0u;
        std::uint64_t ommBytes = 0u;
        firedodoGetDxrOmmRuntimeTelemetry(&ommSm69, &ommEnabled, &ommBlasCount, &ommBytes, &serHw, &serActive);
        char ommBuf[256];
        snprintf(
            ommBuf,
            sizeof(ommBuf),
            "DXR 1.2 OMM: %s (SM %s | %u OMM BLAS | %llu KB | SER: %s)",
            (ommSm69 && ommEnabled) ? "Active" : (ommSm69 ? "Disabled" : "Fallback SM6.6"),
            ommSm69 ? "6.9" : "6.6",
            ommBlasCount,
            static_cast<unsigned long long>(ommBytes >> 10u),
            serActive ? "Active (lib_6_9)" : (serHw ? "Ready (Inline CS)" : "Inline CS"));
        lines.push_back({
            ommBuf,
            (ommSm69 && ommEnabled) ? LLColor4(0.45f, 1.0f, 0.65f, 1.0f) : LLColor4(0.75f, 0.75f, 0.75f, 1.0f) });
    }
    else if (mDXRSupported)
    {
        if (isDXREnabled() && firedodoIsNativeRtxBudgetSuppressed())
        {
            lines.push_back({
                "DXR Reflections (Single-Bounce HDR): Paused (VRAM pressure)",
                LLColor4(1.0f, 0.78f, 0.25f, 1.0f)
            });
        }
        else
        {
            lines.push_back({
                isDXREnabled() ? "DXR Reflections (Single-Bounce HDR): Requested (inactive)" :
                    gSavedSettings.getBOOL("RenderDirectXRaytracing") ? "DXR Reflections (Single-Bounce HDR): Being prepared" :
                    "DXR Reflections (Single-Bounce HDR): Off",
                LLColor4(0.6f, 0.6f, 0.6f, 1.0f)
            });
        }
    }

    if (mDLSSRRActive)
    {
        char rrBuf[160];
        snprintf(rrBuf, sizeof(rrBuf), "DXR Denoiser: DLSS-RR [RTX Tensor Cores] (%llu evals)",
                 static_cast<unsigned long long>(mDLSSRREvaluationCount));
        lines.push_back({ rrBuf, LLColor4(0.3f, 1.0f, 0.4f, 1.0f) });
    }
    else if (mDXRActive)
    {
        lines.push_back({
            "DXR Denoiser: Wildfire ReBLUR [Split Spec+Diff Demodulated | All GPUs]",
            LLColor4(0.4f, 0.92f, 1.0f, 1.0f)
        });
    }

    // Calculate dimensions
    S32 maxTextWidth = 0;
    for (const auto& l : lines)
    {
        S32 w = font->getWidth(l.first);
        if (w > maxTextWidth) maxTextWidth = w;
    }

    S32 lineHeight = font->getLineHeight() + 2;
    S32 padding = 10;
    S32 boxWidth = maxTextWidth + padding * 2;
    S32 boxHeight = static_cast<S32>(lines.size()) * lineHeight + padding * 2;

    S32 boxLeft = 15;
    S32 boxTop = screenHeight - 45;
    S32 boxRight = boxLeft + boxWidth;
    S32 boxBottom = boxTop - boxHeight;

    LLGLEnable blend(GL_BLEND);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);
    LLGLDisable cull(GL_CULL_FACE);
    LLGLDisable test(GL_DEPTH_TEST);

    LLFontGL::sCurOrigin.set(0, 0);
    const LLVector2 displayScale = gViewerWindow ? gViewerWindow->getDisplayScale() : LLVector2(1.f, 1.f);

    gGL.getTexUnit(0)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gUIProgram.bind();
    gGL.color4f(1.f, 1.f, 1.f, 1.f);
    gGL.texCoord2f(0.f, 0.f);

    // Render solid background box and NVIDIA green border using the same UI display scale
    // that LLFontGL::renderUTF8 applies internally on High-DPI / 4K displays.
    gGL.pushMatrix();
    gGL.pushUIMatrix();
    gGL.loadUIIdentity();
    gGL.scaleUI(displayScale.mV[VX], displayScale.mV[VY], 1.f);
    gl_rect_2d(boxLeft, boxTop, boxRight, boxBottom, LLColor4(0.04f, 0.05f, 0.07f, 0.92f), true);
    gl_rect_2d(boxLeft, boxTop, boxRight, boxBottom, LLColor4(0.46f, 0.73f, 0.0f, 0.95f), false);
    gGL.flush();
    gGL.popUIMatrix();
    gGL.popMatrix();

    // Render text lines
    S32 textY = boxTop - padding - font->getLineHeight();
    for (const auto& l : lines)
    {
        font->renderUTF8(l.first, 0, boxLeft + padding, textY, l.second, LLFontGL::LEFT, LLFontGL::BASELINE);
        LL_DEBUGS("FiredodoRtxOsd") << "[FiredodoRtxOsdLine] " << l.first << LL_ENDL;
        textY -= lineHeight;
    }

    gGL.flush();
    gUIProgram.unbind();
}

bool FiredodoRenderBridge::allocatePresentResources(U32 w, U32 h)
{
    firedodoSyncNativeD3D12ZeroGlModeFromSettings();
    mPresentTexWidth = w;
    mPresentTexHeight = h;
    return true;
}

bool FiredodoRenderBridge::releasePresentResources()
{
    if (mPresentSharedD3D12)
    {
        if (!firedodo_d3d12_cutover::drainNativeD3D12Queue(
                reinterpret_cast<ID3D12Device*>(mD3D12Device),
                reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue),
                reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence),
                reinterpret_cast<HANDLE>(mD3D12PresentFenceEvent), mD3D12PresentFenceValue,
                "present-resource-release", true))
        {
            mMainWindowNativePresenterQuarantined = true;
            return false;
        }
    }
    firedodoBindDirectNativeD3D12UiOverlay(nullptr, false);
    destroySharedD3D12GLTexture(mPresentSharedD3D12, mPresentGL, mPresentGLHandle);
    mPresentTexWidth = 0;
    mPresentTexHeight = 0;
    return true;
}
bool FiredodoRenderBridge::initD3D12SwapChain(void* hwnd, U32 width, U32 height)
{
    if (!firedodo_streamline::frameGenPilotCanChangeSwapChainForTest()) return false;
    if (!hwnd || width == 0 || height == 0)
    {
        return false;
    }

    if (!mD3D12Initialized)
    {
        if (!initD3D12Backend())
        {
            return false;
        }
    }

    HWND winHwnd = static_cast<HWND>(hwnd);
    ID3D12Device* dev = reinterpret_cast<ID3D12Device*>(mD3D12Device);
    ID3D12CommandQueue* queue = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    if (!dev || !queue)
    {
        return false;
    }

    const Hdr10EnvMode hdrEnvMode = queryHdr10EnvMode();
    const WindowHdr10ProbeResult hdrProbe = probeWindowHdr10Display(winHwnd, dev, nullptr);
    mHDRSupported = hdrProbe.monitorIsHdr10 || (hdrEnvMode == Hdr10EnvMode::ForceOn);
    const bool wantHdr10 = resolveDesiredHdr10State(hdrProbe, hdrEnvMode);
    const int desiredSwapFormat = wantHdr10
        ? DXGI_FORMAT_R10G10B10A2_UNORM
        : DXGI_FORMAT_R8G8B8A8_UNORM;

    (void)firedodo_fsr3::initialize(dev);
    const bool wantFsr3FgSwapChain =
        gSavedSettings.controlExists("RenderFSR3FrameGen") &&
        gSavedSettings.getBOOL("RenderFSR3FrameGen") &&
        firedodo_fsr3::isFrameGenAvailable() &&
        !(gSavedSettings.controlExists("RenderDLSSFrameGen") &&
          gSavedSettings.getBOOL("RenderDLSSFrameGen") &&
          mFrameGenSupported);
    if (!wantFsr3FgSwapChain)
    {
        sFsr3FgWrapFailedForSession = false;
    }
    const bool wantFsr3WrapNow = wantFsr3FgSwapChain && !sFsr3FgWrapFailedForSession;

    auto releaseSwapChainOnlyForRecreate = [&]() -> bool {
        if (!firedodo_streamline::frameGenPilotCanChangeSwapChainForTest()) return false;
        extern bool firedodoPrepareDirectNativeD3D12SwapChainRecreate() noexcept;
        firedodoFlushRenderThread();
        firedodo_fsr3::waitForFrameGenPresents();
        firedodo_streamline::disableLiveFrameGen(true);
        firedodo_streamline::discardReflexFrame();
        if (!firedodoPrepareDirectNativeD3D12SwapChainRecreate() ||
            !firedodo_d3d12_cutover::drainNativeD3D12Queue(
                dev, queue,
                reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence),
                reinterpret_cast<HANDLE>(mD3D12PresentFenceEvent), mD3D12PresentFenceValue,
                "swapchain-rewrap-present", true) ||
            !firedodo_d3d12_cutover::drainNativeD3D12Queue(
                dev, queue,
                reinterpret_cast<ID3D12Fence*>(mD3D12Fence),
                reinterpret_cast<HANDLE>(mD3D12FenceEvent), mD3D12FenceValue,
                "swapchain-rewrap-main", true))
        {
            mMainWindowNativePresenterQuarantined = true;
            return false;
        }
        for (int i = 0; i < 3; ++i)
        {
            sD3D12PresentAllocatorFenceValues[i] = 0;
            if (mSwapChainBuffers[i])
            {
                reinterpret_cast<ID3D12Resource*>(mSwapChainBuffers[i])->Release();
                mSwapChainBuffers[i] = nullptr;
            }
        }
        closeSwapChainFrameLatencyWaitableObject();
        releaseFsrFgCmdResources();
        firedodo_fsr3::setLastFrameDirectUiResource(nullptr);
        const bool wasFsr3Wrapped = firedodo_fsr3::isFrameGenSwapChainWrapped();
        firedodo_fsr3::releaseFrameGenSwapChain();
        if (mD3D12SwapChain)
        {
            if (sReflexPacer.backend == ReflexBackendKind::Streamline)
            {
                shutdownReflex();
            }
            const ULONG remRefs = reinterpret_cast<IDXGISwapChain3*>(mD3D12SwapChain)->Release();
            if (wasFsr3Wrapped && remRefs != 0u)
            {
                LL_WARNS("Firedodo") << "[FSR3] SwapChain recreate Release() left non-zero refcount=" << remRefs << LL_ENDL;
            }
            mD3D12SwapChain = nullptr;
        }
        mD3D12SwapChainActive = false;
        return true;
    };

    // Check if swapchain already exists and needs resize, HDR10 <-> SDR switch, or FSR3 FG wrap toggle
    if (mD3D12SwapChain && firedodo_fsr3::isFrameGenSwapChainWrapped() != wantFsr3WrapNow)
    {
        if (!releaseSwapChainOnlyForRecreate())
        {
            return false;
        }
    }
    if (mD3D12SwapChain)
    {
        IDXGISwapChain3* sc3 = reinterpret_cast<IDXGISwapChain3*>(mD3D12SwapChain);
        if (mSwapChainWidth == width &&
            mSwapChainHeight == height &&
            mSwapChainFormat == desiredSwapFormat)
        {
            if (hdrProbe.monitor != sCurrentSwapChainMonitor || mHDRActive != wantHdr10)
            {
                mHDRActive = configureSwapChainHdr10ColorSpaceAndMetadata(
                    sc3, wantHdr10, hdrEnvMode, hdrProbe, mDisplayMaxLuminance, mDisplayMinLuminance);
            }
            if (!allocatePresentResources(width, height))
            {
                return false;
            }
            mD3D12SwapChainActive = true;
            mMainWindowNativePresenterActive = true;
            return true;
        }

        firedodoFlushRenderThread();
        firedodo_fsr3::waitForFrameGenPresents();
        firedodo_streamline::disableLiveFrameGen(true);
        firedodo_streamline::discardReflexFrame();
        if (!firedodo_d3d12_cutover::drainNativeD3D12Queue(
                dev, queue, reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence),
                reinterpret_cast<HANDLE>(mD3D12PresentFenceEvent), mD3D12PresentFenceValue,
                "swapchain-resize-present", false) ||
            !firedodo_d3d12_cutover::drainNativeD3D12Queue(
                dev, queue, reinterpret_cast<ID3D12Fence*>(mD3D12Fence),
                reinterpret_cast<HANDLE>(mD3D12FenceEvent), mD3D12FenceValue,
                "swapchain-resize-main", false))
        {
            mMainWindowNativePresenterQuarantined = true;
            return false;
        }

        if (firedodo_fsr3::isFrameGenSwapChainWrapped())
        {
            firedodo_fsr3::destroyFrameGenContext();
        }
        if (mSwapChainFormat != desiredSwapFormat)
        {
            releaseFrameGenResources();
        }

        for (int i = 0; i < 3; ++i)
        {
            sD3D12PresentAllocatorFenceValues[i] = 0;
            if (mSwapChainBuffers[i])
            {
                reinterpret_cast<ID3D12Resource*>(mSwapChainBuffers[i])->Release();
                mSwapChainBuffers[i] = nullptr;
            }
        }

        const UINT kSwapResizeFlags =
            (firedodo_fsr3::isFrameGenSwapChainWrapped() ? 0u : DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) |
            (sSwapChainAllowTearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u);
        int targetFormat = desiredSwapFormat;
        HRESULT hr = sc3->ResizeBuffers(
            3, width, height, static_cast<DXGI_FORMAT>(targetFormat), kSwapResizeFlags);
        if (SUCCEEDED(hr) && targetFormat == DXGI_FORMAT_R10G10B10A2_UNORM)
        {
            const bool hdrApplied = configureSwapChainHdr10ColorSpaceAndMetadata(
                sc3, true, hdrEnvMode, hdrProbe, mDisplayMaxLuminance, mDisplayMinLuminance);
            if (!hdrApplied && hdrEnvMode != Hdr10EnvMode::ForceOn)
            {
                targetFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
                hr = sc3->ResizeBuffers(
                    3, width, height, static_cast<DXGI_FORMAT>(targetFormat), kSwapResizeFlags);
                (void)configureSwapChainHdr10ColorSpaceAndMetadata(
                    sc3, false, hdrEnvMode, hdrProbe, mDisplayMaxLuminance, mDisplayMinLuminance);
                mHDRActive = false;
            }
            else
            {
                mHDRActive = hdrApplied;
            }
        }
        else if (SUCCEEDED(hr))
        {
            mHDRActive = configureSwapChainHdr10ColorSpaceAndMetadata(
                sc3, false, hdrEnvMode, hdrProbe, mDisplayMaxLuminance, mDisplayMinLuminance);
        }

        if (SUCCEEDED(hr))
        {
            mSwapChainFormat = targetFormat;
            mSwapChainWidth = width;
            mSwapChainHeight = height;
            for (int i = 0; i < 3; ++i)
            {
                ID3D12Resource* buf = nullptr;
                sc3->GetBuffer(i, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&buf));
                mSwapChainBuffers[i] = buf;
            }
            if (!allocatePresentResources(width, height) ||
                !firedodoBindDirectNativeD3D12Context(mD3D12Device, mD3D12Queue, mSwapChainFormat))
            {
                LL_WARNS("Firedodo") << "Post-resize D3D12 context bind failed." << LL_ENDL;
                mMainWindowNativePresenterQuarantined = true;
                return false;
            }
            mD3D12SwapChainActive = true;
            mMainWindowNativePresenterActive = true;
            mMainWindowNativePresenterQuarantined = false;
            LL_INFOS("Firedodo") << "D3D12 SwapChain resized to: " << width << "x" << height
                                 << " (format: " << mSwapChainFormat
                                 << ", HDR10: " << (mHDRActive ? "YES" : "NO") << ")" << LL_ENDL;
            return true;
        }
        else
        {
            LL_WARNS("Firedodo") << "D3D12 SwapChain ResizeBuffers failed: 0x" << std::hex << hr << std::dec << LL_ENDL;
            if (!releaseSwapChainOnlyForRecreate()) return false;
        }
    }

    IDXGIFactory4* factory4 = nullptr;
    HRESULT hr = pfn_CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory4));
    if (FAILED(hr) || !factory4)
    {
        LL_WARNS("Firedodo") << "CreateDXGIFactory4 failed: 0x" << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }

    const WindowHdr10ProbeResult freshProbe = probeWindowHdr10Display(winHwnd, dev, factory4);
    mHDRSupported = freshProbe.monitorIsHdr10 || (hdrEnvMode == Hdr10EnvMode::ForceOn);
    const bool createHdr10 = resolveDesiredHdr10State(freshProbe, hdrEnvMode);
    mSwapChainFormat = createHdr10 ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    if (freshProbe.monitorIsHdr10)
    {
        LL_INFOS("Firedodo") << "HDR10 Display detected on window monitor! Peak: "
                             << freshProbe.maxLuminanceNits << " nits, MaxFullFrame: "
                             << freshProbe.maxFullFrameLuminanceNits << " nits, Min: "
                             << freshProbe.minLuminanceNits << " nits." << LL_ENDL;
    }

    // Allocate present tracking before binding DXGI to the HWND
    if (!allocatePresentResources(width, height))
    {
        factory4->Release();
        return false;
    }

    bool allowTearingSupported = false;
    {
        IDXGIFactory5* factory5 = nullptr;
        if (SUCCEEDED(factory4->QueryInterface(__uuidof(IDXGIFactory5), reinterpret_cast<void**>(&factory5))) && factory5)
        {
            BOOL tearingFlag = FALSE;
            if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearingFlag, sizeof(tearingFlag))))
            {
                allowTearingSupported = (tearingFlag == TRUE);
            }
            factory5->Release();
        }
    }
    sSwapChainAllowTearingSupported = allowTearingSupported;
    const UINT kTearingFlag = allowTearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
    DXGI_SWAP_CHAIN_DESC1 scd = {};
    scd.Width = width;
    scd.Height = height;
    scd.Format = static_cast<DXGI_FORMAT>(mSwapChainFormat);
    scd.Stereo = FALSE;
    scd.SampleDesc.Count = 1;
    scd.SampleDesc.Quality = 0;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 3;
    scd.Scaling = DXGI_SCALING_STRETCH;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    IDXGISwapChain3* sc3 = nullptr;
    UINT activeSwapFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | kTearingFlag;

    if (wantFsr3WrapNow)
    {
        scd.Flags = kTearingFlag;
        IDXGISwapChain4* sc4 = nullptr;
        if (firedodo_fsr3::createSwapChainForHwndFrameGen(
                dev, factory4, queue, winHwnd, &scd, &sc4) && sc4)
        {
            sc3 = sc4;
            activeSwapFlags = kTearingFlag;
        }
        else
        {
            sFsr3FgWrapFailedForSession = true;
            LL_WARNS("Firedodo") << "[FSR3] Falling back to standard DX12 swapchain after FSR3 FG swapchain creation failure." << LL_ENDL;
        }
    }

    if (!sc3)
    {
        scd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | kTearingFlag;
        activeSwapFlags = scd.Flags;
        IDXGISwapChain1* sc1 = nullptr;
        hr = factory4->CreateSwapChainForHwnd(queue, winHwnd, &scd, nullptr, nullptr, &sc1);
        if (FAILED(hr) || !sc1)
        {
            LL_WARNS("Firedodo") << "CreateSwapChainForHwnd failed: 0x" << std::hex << hr << std::dec << LL_ENDL;
            factory4->Release();
            releasePresentResources();
            return false;
        }
        hr = sc1->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void**>(&sc3));
        sc1->Release();
        if (FAILED(hr) || !sc3)
        {
            LL_WARNS("Firedodo") << "Failed to QI IDXGISwapChain3." << LL_ENDL;
            factory4->Release();
            releasePresentResources();
            return false;
        }
    }

    factory4->MakeWindowAssociation(winHwnd, DXGI_MWA_NO_ALT_ENTER);
    factory4->Release();

    mHDRActive = configureSwapChainHdr10ColorSpaceAndMetadata(
        sc3, createHdr10, hdrEnvMode, freshProbe, mDisplayMaxLuminance, mDisplayMinLuminance);
    if (createHdr10 && !mHDRActive && hdrEnvMode != Hdr10EnvMode::ForceOn)
    {
        mSwapChainFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        (void)sc3->ResizeBuffers(
            3, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, activeSwapFlags);
        (void)configureSwapChainHdr10ColorSpaceAndMetadata(
            sc3, false, hdrEnvMode, freshProbe, mDisplayMaxLuminance, mDisplayMinLuminance);
    }

    mD3D12SwapChain = sc3;
    firedodo_streamline::rememberFrameGenPilotProxyQueueForTest(*sc3, *queue);
    mSwapChainWidth = width;
    mSwapChainHeight = height;

    if (gSavedSettings.controlExists("RenderNVIDIAReflex"))
    {
        mReflexMode = std::clamp(static_cast<int>(gSavedSettings.getU32("RenderNVIDIAReflex")), 0, 2);
    }
    else
    {
        mReflexMode = 0;
    }

    closeSwapChainFrameLatencyWaitableObject();
    if (!firedodo_fsr3::isFrameGenSwapChainWrapped())
    {
        (void)sc3->SetMaximumFrameLatency((mReflexMode > 0) ? 1u : 2u);
        sSwapChainFrameLatencyWaitableObject = sc3->GetFrameLatencyWaitableObject();
    }
    sSwapChainLatencyTicketAcquired = false;
    sWaitedSwapChainTicketFrame = ~U64{0u};

    for (int i = 0; i < 3; ++i)
    {
        sD3D12PresentAllocatorFenceValues[i] = 0;
        ID3D12Resource* buf = nullptr;
        const HRESULT bufHr = sc3->GetBuffer(i, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&buf));
        if (FAILED(bufHr) || !buf)
        {
            LL_WARNS("Firedodo") << "SwapChain GetBuffer(" << i << ") failed: 0x"
                                 << std::hex << bufHr << std::dec << LL_ENDL;
        }
        mSwapChainBuffers[i] = buf;
    }

    mD3D12SwapChainActive = true;
    mMainWindowNativePresenterActive = true;
    mMainWindowNativePresenterQuarantined = false;
    if (!firedodoBindDirectNativeD3D12Context(mD3D12Device, mD3D12Queue, mSwapChainFormat))
    {
        mMainWindowNativePresenterQuarantined = true;
        return false;
    }
    firedodoRegisterNativeD3D12UiRenderHooks(
        &firedodoIsNativeD3D12FullCutoverActive,
        &firedodoRecordNativeD3D12UiBatch);
    initReflex();

    LL_INFOS("Firedodo") << "DirectX 12 " << firedodo_rtx::nativeSwapChainModel << " SwapChain active ("
                         << width << "x" << height << ", format: " << mSwapChainFormat
                         << ", HDR10: " << (mHDRActive ? "YES" : "NO")
                         << ", peakNits: " << mDisplayMaxLuminance << ")!" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::releaseD3D12SwapChain()
{
    if (!firedodo_streamline::frameGenPilotCanChangeSwapChainForTest()) return false;
    firedodoFlushRenderThread();
    ScopedForceBridgeSyncDrain forceSyncDrain;
    firedodo_streamline::disableLiveFrameGen(true);
    auto* device = reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    if (!firedodo_d3d12_cutover::drainNativeD3D12Queue(device, queue,
            reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence),
            reinterpret_cast<HANDLE>(mD3D12PresentFenceEvent), mD3D12PresentFenceValue,
            "swapchain-present-release", true) ||
        !firedodo_d3d12_cutover::drainNativeD3D12Queue(device, queue,
            reinterpret_cast<ID3D12Fence*>(mD3D12Fence),
            reinterpret_cast<HANDLE>(mD3D12FenceEvent), mD3D12FenceValue,
            "swapchain-main-release", true) ||
        !firedodoReleaseDirectNativeD3D12PresentResources())
    {
        mMainWindowNativePresenterQuarantined = true;
        return false;
    }
    (void)firedodoFinishPendingAsyncDxrComputeOnDirectQueue();
    sAsyncDxrCompute.drainAndRelease(true);
    flushBridgeDeferredReleasesAssumedDrained();
    flushDeferredNgxFeatureReleasesAssumedDrained();
    firedodo_fsr3::waitForFrameGenPresents();
    firedodo_fsr3::destroyUpscaleContext();
    disableStreamlineFrameGenMode();
    sSlDlssGSessionFailed = false;
    sLiveFrameGenInitDone = false;
    releaseVRSResources();
    releaseRTXDIResources();
    releaseRTResources();
    releaseDLSSRRResources();
    releaseFrameGenResources();
    shutdownMeshShaders();
    if (!releasePresentResources()) return false;

    for (int i = 0; i < 3; ++i)
    {
        sD3D12PresentAllocatorFenceValues[i] = 0;
        sD3D12MainAllocatorFenceValues[i] = 0;
        if (mSwapChainBuffers[i])
        {
            reinterpret_cast<ID3D12Resource*>(mSwapChainBuffers[i])->Release();
            mSwapChainBuffers[i] = nullptr;
        }
    }
    for (int i = 0; i < kD3D12AuxAllocatorRingSize; ++i)
    {
        sD3D12AuxAllocatorFenceValues[i] = 0;
        sDxrAuxAllocatorBloated[i] = false;
    }

    closeSwapChainFrameLatencyWaitableObject();
    releaseFsrFgCmdResources();
    firedodo_fsr3::setLastFrameDirectUiResource(nullptr);
    const bool wasFsr3Wrapped = firedodo_fsr3::isFrameGenSwapChainWrapped();
    firedodo_fsr3::releaseFrameGenSwapChain();
    if (mD3D12SwapChain)
    {
        if (sReflexPacer.backend == ReflexBackendKind::Streamline)
        {
            shutdownReflex();
        }
        const ULONG remRefs = reinterpret_cast<IDXGISwapChain3*>(mD3D12SwapChain)->Release();
        if (wasFsr3Wrapped && remRefs != 0u)
        {
            LL_WARNS("Firedodo") << "[FSR3] FrameGen swapchain Release() left non-zero refcount=" << remRefs << LL_ENDL;
        }
        mD3D12SwapChain = nullptr;
    }

    sCurrentSwapChainMonitor = nullptr;
    sCachedWindowMonitor = nullptr;
    sCachedMonitorHwnd = nullptr;
    sCachedMonitorWinW = 0;
    sCachedMonitorWinH = 0;
    mHDRActive = false;
    firedodoSetDirectNativeHdr10DisplayConfig(false, kHdr10PaperWhiteNits, 1000.0f, 800.0f);

    mD3D12SwapChainActive = false;
    mMainWindowNativePresenterActive = false;
    mMainWindowNativePresenterQuarantined = false;
    mDXRActive = false;
    sNativeRtxBudgetSuppressedFlag.store(false, std::memory_order_relaxed);
    sNativePtVramSoftPressureFlag.store(false, std::memory_order_relaxed);
    resetNativeRtxBudgetHysteresis();
    mVRSActive = false;
    mDLSSRRActive = false;
    mRTXDIActive = false;
    mMeshShaderActive = false;
    mPublicDLSSActive = false;
    mSwapChainWidth = 0;
    mSwapChainHeight = 0;
    firedodoShutdownRenderThread();
    firedodoSyncNativeD3D12ZeroGlModeFromSettings();
    return true;
}

bool firedodo_d3d12_debug_text::canRestoreTerminalLineInterop() noexcept
{
    return false;
}

namespace
{
thread_local FiredodoNativePresentObserver tNativePresentObserver;
thread_local firedodo_gpu::NativeRtxBudgetProbe* tNativeRtxBudgetProbe = nullptr;
thread_local firedodo_rr::NativeGuideProof* tNativeRrGuideProof = nullptr;
}

firedodo_rr::NativeGuideProof* firedodo_rr::exchangeGuideProofForTest(NativeGuideProof* proof) noexcept
{
    auto* previous = tNativeRrGuideProof;
    tNativeRrGuideProof = proof;
    return previous;
}

firedodo_rr::NativeGuideProof* firedodo_rr::currentGuideProofForTest() noexcept
{
    return tNativeRrGuideProof;
}

FiredodoNativePresentObserver firedodoExchangeNativePresentObserverForTest(
    FiredodoNativePresentObserver observer) noexcept
{
    const auto previous = tNativePresentObserver;
    tNativePresentObserver = observer;
    return previous;
}

firedodo_gpu::NativeRtxBudgetProbe* firedodo_gpu::exchangeNativeRtxBudgetProbeForTest(
    NativeRtxBudgetProbe* probe) noexcept
{
    auto* previous = tNativeRtxBudgetProbe;
    tNativeRtxBudgetProbe = probe;
    return previous;
}

namespace firedodo_d3d12_rtx
{
firedodo_gpu::NativeRtxBudgetProbe* currentNativeRtxBudgetProbe() noexcept
{
    return tNativeRtxBudgetProbe;
}
} // namespace firedodo_d3d12_rtx

namespace
{
struct BridgeDispatchExtra
{
    FiredodoRenderBridge* bridge = nullptr;
    FiredodoNativePresentObserver observer{};
    firedodo_rr::NativeGuideProof* rrGuideProof = nullptr;
    bool probeControlled = false;
    std::atomic<bool> workerExecuted{false};
};

constexpr std::size_t kBridgeDispatchExtraSlots = 8u;
std::array<BridgeDispatchExtra, kBridgeDispatchExtraSlots> sBridgeDispatchExtras{};
std::atomic<std::size_t> sNextBridgeDispatchSlot{0u};

struct StreamlineFrameScope
{
    bool active = false;
    ~StreamlineFrameScope()
    {
        if (active) firedodo_streamline::discardReflexFrame();
    }
};

struct WorkerStreamlineFrameScope
{
    bool active = false;
    explicit WorkerStreamlineFrameScope(bool enable, void* token) noexcept
        : active(enable)
    {
        if (active)
        {
            firedodo_streamline::bindWorkerReflexFrameToken(token);
        }
    }
    ~WorkerStreamlineFrameScope() noexcept
    {
        if (active)
        {
            firedodo_streamline::releaseWorkerReflexFrameToken();
        }
    }
};
bool sLoadingScreenPicture = false; // main thread only; the worker reads what the packet says
} // namespace

void firedodoSetLoadingScreenPicture(bool loadingScreen) noexcept
{
    sLoadingScreenPicture = loadingScreen;
}

bool firedodoIsLoadingScreenPicture() noexcept
{
    return sLoadingScreenPicture;
}

bool FiredodoRenderBridge::presentD3D12()
{
    const auto quarantineRemovedDevice = [this](HRESULT failure = S_OK) {
        if (!mD3D12SwapChain || !mD3D12Device)
        {
            return;
        }
        auto* device = static_cast<ID3D12Device*>(mD3D12Device);
        const HRESULT removedReason = device->GetDeviceRemovedReason();
        if (SUCCEEDED(removedReason) && failure != DXGI_ERROR_DEVICE_REMOVED &&
            failure != DXGI_ERROR_DEVICE_RESET && failure != DXGI_ERROR_DEVICE_HUNG &&
            failure != DXGI_ERROR_DRIVER_INTERNAL_ERROR)
        {
            return;
        }

        const HRESULT reason = FAILED(removedReason) ? removedReason : failure;
        firedodoDiscardPendingAsyncDxrComputeOnDeviceLost();
        sAsyncDxrCompute.drainAndRelease(false);
        flushBridgeDeferredReleasesAssumedDrained();
        closeSwapChainFrameLatencyWaitableObject();
        mGpuBudgetDeviceLost = true;
        invalidateGpuBudgetSnapshot();
        sNativeRtxBudgetSuppressedFlag.store(false, std::memory_order_relaxed);
    sNativePtVramSoftPressureFlag.store(false, std::memory_order_relaxed);
        sNativePtVramSoftPressureFlag.store(false, std::memory_order_relaxed);
        resetNativeRtxBudgetHysteresis();
        mD3D12SwapChainActive = false;
        mMainWindowNativePresenterQuarantined = true;
        LL_WARNS("Firedodo") << "[D3D12PresenterDeviceLost] reason=" << static_cast<S32>(reason)
                            << " presentedFrames=" << mD3D12PresentCount << LL_ENDL;

        ID3D12DeviceRemovedExtendedData* dred = nullptr;
        HRESULT abHr = E_NOINTERFACE;
        HRESULT pfHr = E_NOINTERFACE;
        U32 breadcrumbNodes = 0u;
        U64 pageFaultVA = 0u;
        U32 existingNodes = 0u;
        U32 freedNodes = 0u;
        if (SUCCEEDED(device->QueryInterface(__uuidof(ID3D12DeviceRemovedExtendedData), reinterpret_cast<void**>(&dred))) && dred)
        {
            auto dredNarrowName = [](const char* a, const wchar_t* w) -> std::string
            {
                if (a && a[0] != '\0')
                {
                    return std::string(a, strnlen(a, 160u));
                }
                std::string out;
                if (w && w[0] != L'\0')
                {
                    for (std::size_t i = 0u; i < 160u && w[i] != L'\0'; ++i)
                    {
                        const wchar_t ch = w[i];
                        out.push_back((ch >= 32 && ch < 127) ? static_cast<char>(ch) : '?');
                    }
                }
                return out.empty() ? std::string("<unnamed>") : out;
            };
            auto dredOpName = [](D3D12_AUTO_BREADCRUMB_OP op) -> const char*
            {
                switch (op)
                {
                    case D3D12_AUTO_BREADCRUMB_OP_SETMARKER: return "SETMARKER";
                    case D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT: return "BEGINEVENT";
                    case D3D12_AUTO_BREADCRUMB_OP_ENDEVENT: return "ENDEVENT";
                    case D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED: return "DRAWINST";
                    case D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED: return "DRAWIDX";
                    case D3D12_AUTO_BREADCRUMB_OP_EXECUTEINDIRECT: return "EXECIND";
                    case D3D12_AUTO_BREADCRUMB_OP_DISPATCH: return "DISPATCH";
                    case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION: return "COPYBUF";
                    case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION: return "COPYTEX";
                    case D3D12_AUTO_BREADCRUMB_OP_COPYRESOURCE: return "COPYRES";
                    case D3D12_AUTO_BREADCRUMB_OP_RESOLVESUBRESOURCE: return "RESOLVE";
                    case D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW: return "CLEARRT";
                    case D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW: return "CLEARDS";
                    case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER: return "BARRIER";
                    case D3D12_AUTO_BREADCRUMB_OP_EXECUTEBUNDLE: return "BUNDLE";
                    case D3D12_AUTO_BREADCRUMB_OP_PRESENT: return "PRESENT";
                    case D3D12_AUTO_BREADCRUMB_OP_RESOLVEQUERYDATA: return "RESQUERY";
                    case D3D12_AUTO_BREADCRUMB_OP_BUILDRAYTRACINGACCELERATIONSTRUCTURE: return "BUILDAS";
                    case D3D12_AUTO_BREADCRUMB_OP_EMITRAYTRACINGACCELERATIONSTRUCTUREPOSTBUILDINFO: return "EMITASPB";
                    case D3D12_AUTO_BREADCRUMB_OP_COPYRAYTRACINGACCELERATIONSTRUCTURE: return "COPYAS";
                    case D3D12_AUTO_BREADCRUMB_OP_DISPATCHRAYS: return "DISPATCHRAYS";
                    case D3D12_AUTO_BREADCRUMB_OP_DISPATCHMESH: return "DISPATCHMESH";
                    default: return nullptr;
                }
            };
            D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT breadcrumbs{};
            abHr = dred->GetAutoBreadcrumbsOutput(&breadcrumbs);
            if (SUCCEEDED(abHr))
            {
                U32 dumpedInFlight = 0u;
                U32 dumpedNotStarted = 0u;
                for (const D3D12_AUTO_BREADCRUMB_NODE* node = breadcrumbs.pHeadAutoBreadcrumbNode;
                     node != nullptr && breadcrumbNodes < 256u;
                     node = node->pNext)
                {
                    const U32 nodeIdx = breadcrumbNodes++;
                    const U32 count = static_cast<U32>(node->BreadcrumbCount);
                    const bool hasVal = (node->pLastBreadcrumbValue != nullptr);
                    const U32 lastVal = hasVal ? static_cast<U32>(*node->pLastBreadcrumbValue) : 0u;
                    const bool inFlight = hasVal && lastVal > 0u && lastVal < count;
                    const bool notStarted = hasVal && lastVal == 0u && count > 0u;
                    const bool shouldDump =
                        (inFlight && dumpedInFlight < 16u) ||
                        (notStarted && dumpedNotStarted < 8u);
                    if (!shouldDump)
                    {
                        continue;
                    }
                    if (inFlight) ++dumpedInFlight;
                    else ++dumpedNotStarted;
                    std::string opsStr;
                    if (node->pCommandHistory != nullptr && count > 0u)
                    {
                        const U32 winStart = (lastVal > 4u) ? (lastVal - 4u) : 0u;
                        const U32 winEnd = std::min<U32>(count, lastVal + 4u);
                        for (U32 oi = winStart; oi < winEnd; ++oi)
                        {
                            if (!opsStr.empty()) opsStr.push_back(',');
                            if (oi == lastVal) opsStr.push_back('>');
                            const auto op = node->pCommandHistory[oi];
                            if (const char* name = dredOpName(op))
                            {
                                opsStr += name;
                            }
                            else
                            {
                                opsStr += std::to_string(static_cast<int>(op));
                            }
                        }
                    }
                    LL_WARNS("Firedodo") << "[D3D12DredBreadcrumb] idx=" << nodeIdx
                                         << " state=" << (inFlight ? "in_flight" : "not_started")
                                         << " queue=\"" << dredNarrowName(node->pCommandQueueDebugNameA, node->pCommandQueueDebugNameW) << "\""
                                         << " cmdList=\"" << dredNarrowName(node->pCommandListDebugNameA, node->pCommandListDebugNameW) << "\""
                                         << " last=" << lastVal << "/" << count
                                         << " ops=[" << opsStr << "]" << LL_ENDL;
                }
            }
            D3D12_DRED_PAGE_FAULT_OUTPUT pageFault{};
            pfHr = dred->GetPageFaultAllocationOutput(&pageFault);
            if (SUCCEEDED(pfHr))
            {
                pageFaultVA = static_cast<U64>(pageFault.PageFaultVA);
                for (const D3D12_DRED_ALLOCATION_NODE* n = pageFault.pHeadExistingAllocationNode;
                     n != nullptr && existingNodes < 1024u;
                     n = n->pNext)
                {
                    if (existingNodes < 16u)
                    {
                        LL_WARNS("Firedodo") << "[D3D12DredAlloc] kind=existing type=" << static_cast<int>(n->AllocationType)
                                             << " name=\"" << dredNarrowName(n->ObjectNameA, n->ObjectNameW) << "\"" << LL_ENDL;
                    }
                    ++existingNodes;
                }
                for (const D3D12_DRED_ALLOCATION_NODE* n = pageFault.pHeadRecentFreedAllocationNode;
                     n != nullptr && freedNodes < 1024u;
                     n = n->pNext)
                {
                    if (freedNodes < 16u)
                    {
                        LL_WARNS("Firedodo") << "[D3D12DredAlloc] kind=freed type=" << static_cast<int>(n->AllocationType)
                                             << " name=\"" << dredNarrowName(n->ObjectNameA, n->ObjectNameW) << "\"" << LL_ENDL;
                    }
                    ++freedNodes;
                }
            }
            dred->Release();
        }
        LL_WARNS("Firedodo") << "[D3D12DredDump] removedReason=0x" << std::hex << static_cast<U32>(reason)
                             << " autoBreadcrumbsHr=0x" << static_cast<U32>(abHr)
                             << " breadcrumbNodes=" << std::dec << breadcrumbNodes
                             << " pageFaultHr=0x" << std::hex << static_cast<U32>(pfHr)
                             << " pageFaultVA=0x" << pageFaultVA
                             << " existingNodes=" << std::dec << existingNodes
                             << " freedNodes=" << freedNodes << LL_ENDL;
        ID3D12InfoQueue* infoQueue = nullptr;
        if (SUCCEEDED(device->QueryInterface(__uuidof(ID3D12InfoQueue), reinterpret_cast<void**>(&infoQueue))) && infoQueue)
        {
            const UINT64 msgCount = infoQueue->GetNumStoredMessagesAllowedByRetrievalFilter();
            const UINT64 dumpStart = (msgCount > 24u) ? (msgCount - 24u) : 0u;
            for (UINT64 mi = dumpStart; mi < msgCount; ++mi)
            {
                SIZE_T mLen = 0u;
                infoQueue->GetMessage(mi, nullptr, &mLen);
                if (mLen > 0u && mLen < 16384u)
                {
                    std::vector<std::uint8_t> mBuf(mLen);
                    auto* m = reinterpret_cast<D3D12_MESSAGE*>(mBuf.data());
                    if (SUCCEEDED(infoQueue->GetMessage(mi, m, &mLen)) && m->pDescription)
                    {
                        LL_WARNS("Firedodo") << "[D3D12InfoQueue] sev=" << static_cast<int>(m->Severity)
                                             << " id=" << static_cast<int>(m->ID)
                                             << " " << m->pDescription << LL_ENDL;
                    }
                }
            }
            infoQueue->Release();
        }
        const bool dredWasActive =
            firedodo_d3d12_caps::sessionDredConfiguredFlag().load(std::memory_order_relaxed);
        if (firedodo_d3d12_caps::shouldArmAutoDredOnDeviceRemoval(dredWasActive) &&
            firedodo_d3d12_caps::armAutoDredForNextLaunch(reason))
        {
            LL_WARNS("Firedodo") << "[D3D12AutoDred] armed=1 reason=0x"
                                 << std::hex << static_cast<U32>(reason) << std::dec << LL_ENDL;
        }
        sPendingDeviceLostReason.store(static_cast<U32>(reason), std::memory_order_relaxed);
        sPendingDeviceLostDialog.store(true, std::memory_order_release);
    };

    if (tActiveWorkerPresentPkt != nullptr)
    {
        const auto workerStart = std::chrono::steady_clock::now();
        const FiredodoRenderFramePacket& pkt = *tActiveWorkerPresentPkt;
        auto* const extra = static_cast<BridgeDispatchExtra*>(pkt.bridgeContext);
        if (extra)
        {
            extra->workerExecuted.store(true, std::memory_order_release);
        }
        const bool probeControlled = (extra != nullptr && extra->probeControlled);

        WorkerStreamlineFrameScope workerStreamlineFrame{
            pkt.camera.reflexBackendStreamline,
            pkt.camera.streamlineFrameToken};

        if (mMainWindowNativePresenterQuarantined)
        {
            firedodoPumpDirectNativeD3D12DeferredRetirements();
            return true;
        }

        const U32 targetW = pkt.camera.width;
        const U32 targetH = pkt.camera.height;
        if (!allocatePresentResources(targetW, targetH))
        {
            quarantineRemovedDevice();
            pumpBridgeDeferredReleases(mD3D12Fence, mD3D12PresentFence);
            firedodoPumpDirectNativeD3D12DeferredRetirements();
            return true;
        }

        const auto tPump0 = std::chrono::steady_clock::now();
        pumpBridgeDeferredReleases(mD3D12Fence, mD3D12PresentFence);
        const auto tPump1 = std::chrono::steady_clock::now();

        IDXGISwapChain3* const sc3 = reinterpret_cast<IDXGISwapChain3*>(mD3D12SwapChain);
        ID3D12CommandQueue* const queue = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
        if (!sc3 || !queue || !mD3D12SwapChainActive)
        {
            firedodoPumpDirectNativeD3D12DeferredRetirements();
            return true;
        }

        firedodoSetDirectNativeHdr10DisplayConfig(
            mHDRActive,
            kHdr10PaperWhiteNits,
            mDisplayMaxLuminance,
            sDisplayMaxFullFrameLuminance);

        firedodoRegisterNativeD3D12UiRenderHooks(
            &firedodoIsNativeD3D12FullCutoverActive,
            &firedodoRecordNativeD3D12UiBatch);

        const UINT backIdx = sc3->GetCurrentBackBufferIndex();
        ID3D12Resource* const backBuf =
            (backIdx < 3) ? reinterpret_cast<ID3D12Resource*>(mSwapChainBuffers[backIdx]) : nullptr;

        if (!firedodoBindDirectNativeD3D12Context(mD3D12Device, mD3D12Queue, mSwapChainFormat))
        {
            quarantineRemovedDevice();
            mMainWindowNativePresenterQuarantined = true;
            return true;
        }

        const bool worldStartedWorker = pkt.camera.worldStarted;
        const bool isFullCutoverActiveWorker = pkt.camera.isFullCutoverActive;
        const bool runNativeFrameGenWorker = pkt.camera.runNativeFrameGen;
        const bool runNativeDxrWorker = pkt.camera.runNativeDxr;
        const bool runNativeDlssRrWorker = pkt.camera.runNativeDlssRr;

        if (worldStartedWorker && isFullCutoverActiveWorker && runNativeFrameGenWorker)
        {
            if (!firedodo_streamline::isLiveFrameGenActive() && !sLiveFrameGenInitDone)
            {
                sLiveFrameGenInitDone = initFrameGeneration();
            }
        }
        else
        {
            sSlDlssGSessionFailed = false;
            sLiveFrameGenInitDone = false;
            if (firedodo_sl::sRuntime.dlssGActive)
            {
                disableStreamlineFrameGenMode();
            }
        }
        firedodoBindDirectNativeD3D12UiOverlay(nullptr, worldStartedWorker);
        if (pkt.camera.makeDxrPipelines)
        {
            (void)firedodo_d3d12_rtx::dxrPipelinesSettled(reinterpret_cast<ID3D12Device5*>(mD3D12Device5));
        }

        if (!runNativeDxrWorker)
        {
            mDXRActive = false;
            const bool allowRetireNow =
                !pkt.camera.nativeDxrRequested || probeControlled ||
                sAllowDxrCacheRetireWhileSuppressed.load(std::memory_order_acquire);
            if (allowRetireNow)
            {
                if ((hasAnyDxrAccelerationCaches() || mRTReflectionSharedD3D12 || mRTShadowSharedD3D12) &&
                    !probeControlled && pkt.camera.gpuBudgetSuppressed)
                {
                    std::uint32_t rw = 0u, rh = 0u, ow = 0u, oh = 0u;
                    if (!firedodoGetNativeD3D12ActiveRenderSize(&rw, &rh, &ow, &oh) || rw == 0u || rh == 0u)
                    {
                        rw = mSwapChainWidth;
                        rh = mSwapChainHeight;
                    }
                    const UINT64 fullDxrBytes =
                        std::max<UINT64>(estimateLiveDxrAccelerationCacheBytes(), firedodoQueryDxrGpuVramBytes()) +
                        firedodoEstimateDxrDenoiseTargetBytes(rw, rh, firedodoQueryDirectNativeDxrRestirDiEnabled());
                    sNativeRtxBudgetHysteresis.recordRetiredBytes(fullDxrBytes);
                }
                // R87 (VRAM A2): Fence-safely retire RT targets, BLAS caches, TLAS/scratch/instance buffers,
                // and DLSS-RR feature when DXR is turned off or budget-retired so VRAM returns to the pool.
                if (hasAnyDxrAccelerationCaches() || mRTReflectionSharedD3D12 || mRTShadowSharedD3D12)
                {
                    releaseRTResources();
                }
                if (mTLASBuffer || mScratchBuffer || mInstanceDescBuffer)
                {
                    extern void firedodoRetireIdleDxrTlasScratchAndInstFenceSafe(
                        void*& tlasBuffer, UINT64& tlasSize, void*& scratchBuffer,
                        void*& instBuffer, UINT& instCount,
                        void* devicePtr, void* queuePtr,
                        void* fencePtr, void* fenceEventPtr, UINT64& fenceValue,
                        void* presentFencePtr, void* presentFenceEventPtr, UINT64& presentFenceValue,
                        UINT64 presentCount) noexcept;
                    firedodoRetireIdleDxrTlasScratchAndInstFenceSafe(
                        mTLASBuffer, mTLASSize, mScratchBuffer, mInstanceDescBuffer, mInstanceCount,
                        mD3D12Device, mD3D12Queue,
                        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                        mD3D12PresentCount);
                }
                if (mDLSSRRFeature || mDLSSRROutputD3D12)
                {
                    releaseDLSSRRResources();
                }
            }
        }
        else if (!runNativeDlssRrWorker && (mDLSSRRFeature || mDLSSRROutputD3D12))
        {
            releaseDLSSRRResources();
        }

        auto populateNativePack = [&pkt, targetW, targetH](Firedodo3DGuidancePack& outPack, U64 rrSubVal) noexcept {
            outPack = Firedodo3DGuidancePack{};
            outPack.mNativeRrWorldSubmission = rrSubVal;
            if (pkt.camera.hasCamera)
            {
                outPack.mCameraPosition = LLVector3(
                    pkt.camera.cameraPosition[0],
                    pkt.camera.cameraPosition[1],
                    pkt.camera.cameraPosition[2]);
                outPack.mCameraForward = LLVector3(
                    pkt.camera.cameraForward[0],
                    pkt.camera.cameraForward[1],
                    pkt.camera.cameraForward[2]);
                outPack.mNearClip = pkt.camera.nearClip;
                outPack.mFarClip = pkt.camera.farClip;
                outPack.mFieldOfViewRad = pkt.camera.fieldOfViewRad;
                std::memcpy(
                    &outPack.mCurrentViewProj.mMatrix[0][0],
                    pkt.camera.currentViewProj.data(),
                    sizeof(pkt.camera.currentViewProj));
                std::memcpy(
                    &outPack.mPreviousViewProj.mMatrix[0][0],
                    pkt.camera.previousViewProj.data(),
                    sizeof(pkt.camera.previousViewProj));
                outPack.mCameraJitter = LLVector2(
                    pkt.camera.cameraJitter[0],
                    pkt.camera.cameraJitter[1]);
            }
            float jx = 0.0f;
            float jy = 0.0f;
            std::uint32_t activeRw = targetW;
            std::uint32_t activeRh = targetH;
            std::uint32_t activeOw = 0u;
            std::uint32_t activeOh = 0u;
            (void)firedodoGetNativeD3D12ActiveRenderSize(&activeRw, &activeRh, &activeOw, &activeOh);
            if (firedodoQueryDirectNativeJitterPixels(&jx, &jy) && activeRw > 0u && activeRh > 0u)
            {
                outPack.mCameraJitter.mV[0] = (-2.0f * jx) / static_cast<float>(activeRw);
                outPack.mCameraJitter.mV[1] = (-2.0f * jy) / static_cast<float>(activeRh);
            }
        };

        Firedodo3DGuidancePack prePostNativePack{};
        bool dxrDispatchedViaPrePost = false;
        struct DxrPrePostBridgeCtx
        {
            FiredodoRenderBridge* bridge = nullptr;
            Firedodo3DGuidancePack* pack = nullptr;
            decltype(populateNativePack)* fillPack = nullptr;
            bool needRrSub = false;
            bool traceDxrSunShadow = false;
        };
        DxrPrePostBridgeCtx prePostCtx{
            this,
            &prePostNativePack,
            &populateNativePack,
            runNativeDlssRrWorker || pkt.camera.activePilot,
            pkt.settings.renderDxrTraceShadowMask
        };
        FiredodoDxrPrePostDispatch prePostDispatch{};
        if (!pkt.camera.cubeSnapshot)
        {
            sLastDxrShadowHitDistRes.store(nullptr, std::memory_order_relaxed);
            sCurrentFrameDxrSunShadowRes.store(nullptr, std::memory_order_release);
            if (!runNativeDxrWorker)
            {
                sPrevFrameDxrShadowMaskRes.store(nullptr, std::memory_order_release);
            }
        }
        if (runNativeDxrWorker)
        {
            prePostDispatch.context = &prePostCtx;
            if (pkt.settings.renderDxrTraceShadowMask)
            {
                prePostDispatch.preLitCallback = [](void* rawCtx, uint64_t pendingWorldSub, ID3D12Resource** outSunShadowTex) noexcept {
                    if (outSunShadowTex) *outSunShadowTex = nullptr;
                    auto* ctx = static_cast<DxrPrePostBridgeCtx*>(rawCtx);
                    if (!ctx || !ctx->bridge || !ctx->pack || !ctx->fillPack || !ctx->traceDxrSunShadow)
                    {
                        sCurrentFrameDxrSunShadowRes.store(nullptr, std::memory_order_release);
                        return;
                    }
                    ScopedRtxPresentFrameAllocator rtxFrameAllocGuard;
                    (*ctx->fillPack)(*ctx->pack, 0u);
                    void* sunShadowVoid = nullptr;
                    if (ctx->bridge->dispatchPreLitSunShadowOnly(*ctx->pack, pendingWorldSub, &sunShadowVoid) && sunShadowVoid)
                    {
                        ID3D12Resource* const sunTex = reinterpret_cast<ID3D12Resource*>(sunShadowVoid);
                        sCurrentFrameDxrSunShadowRes.store(sunTex, std::memory_order_release);
                        if (outSunShadowTex) *outSunShadowTex = sunTex;
                    }
                    else
                    {
                        sCurrentFrameDxrSunShadowRes.store(nullptr, std::memory_order_release);
                    }
                };
            }
            prePostDispatch.callback = [](void* rawCtx, uint64_t pendingWorldSub, ID3D12Resource** outReflectionTex) noexcept {
                if (outReflectionTex) *outReflectionTex = nullptr;
                sLastDxrShadowHitDistRes.store(nullptr, std::memory_order_relaxed);
                auto* ctx = static_cast<DxrPrePostBridgeCtx*>(rawCtx);
                if (!ctx || !ctx->bridge || !ctx->pack || !ctx->fillPack)
                {
                    sPrevFrameDxrShadowMaskRes.store(nullptr, std::memory_order_release);
                    return;
                }
                ScopedRtxPresentFrameAllocator rtxFrameAllocGuard;
                (*ctx->fillPack)(*ctx->pack, ctx->needRrSub ? pendingWorldSub : 0u);
                if (ctx->bridge->dispatchRayTracing(*ctx->pack) && outReflectionTex)
                {
                    *outReflectionTex = reinterpret_cast<ID3D12Resource*>(ctx->bridge->mRTReflectionSharedD3D12);
                    ID3D12Resource* const shRes =
                        reinterpret_cast<ID3D12Resource*>(ctx->bridge->mRTShadowSharedD3D12);
                    sLastDxrShadowHitDistRes.store(shRes, std::memory_order_release);
                    // R90 Audit: Publish previous-frame DXR sun shadow mask ONLY when sun shadow rays were
                    // actually traced this frame so toggling RenderDXRTraceShadowMask ON never flashes 1 frame.
                    sPrevFrameDxrShadowMaskRes.store(
                        ctx->traceDxrSunShadow ? shRes : nullptr, std::memory_order_release);
                }
                else
                {
                    sPrevFrameDxrShadowMaskRes.store(nullptr, std::memory_order_release);
                }
            };
        }

        U64 rrWorldSubmission = 0u;
        sPreTonemapDlssRrHandledThisFrame = false;
        sPreTonemapDlssRrSucceededThisFrame = false;
        const auto tScene0 = std::chrono::steady_clock::now();
        ID3D12Resource* const directNativeTarget = firedodoAcquireDirectNativeD3D12PresentTarget(
            targetW,
            targetH,
            backBuf,
            (runNativeDlssRrWorker || pkt.camera.activePilot) ? &rrWorldSubmission : nullptr,
            runNativeDxrWorker ? &prePostDispatch : nullptr,
            &dxrDispatchedViaPrePost);
        const auto tScene1 = std::chrono::steady_clock::now();
        const bool useDirectNativePresent = (directNativeTarget != nullptr);
        if (!useDirectNativePresent || !backBuf || !queue)
        {
            quarantineRemovedDevice();
            return true;
        }

        const char* presentSource = "direct-target";
        if (worldStartedWorker && isFullCutoverActiveWorker)
        {
            if (!runNativeDxrWorker && !pkt.camera.cubeSnapshot)
            {
                mDXRActive = false;
            }
            mDLSSRRActive = sPreTonemapDlssRrHandledThisFrame ? sPreTonemapDlssRrSucceededThisFrame : false;
            if (!runNativeFrameGenWorker && firedodo_sl::sRuntime.dlssGActive)
            {
                disableStreamlineFrameGenMode();
            }
            if (runNativeDxrWorker || runNativeDlssRrWorker || runNativeFrameGenWorker)
            {
                ScopedRtxPresentFrameAllocator rtxFrameAllocGuard;
                Firedodo3DGuidancePack nativePack{};
                populateNativePack(nativePack, rrWorldSubmission);
                if (runNativeDxrWorker && !dxrDispatchedViaPrePost)
                {
                    (void)dispatchRayTracing(nativePack);
                }
                if (runNativeDlssRrWorker && !sPreTonemapDlssRrHandledThisFrame)
                {
                    (void)evaluateDLSSRR(nativePack);
                }
                if (runNativeFrameGenWorker)
                {
                    (void)processFrameGeneration();
                }
            }
        }
        else
        {
            mPublicDLSSActive = false;
            mDXRActive = false;
            mDLSSRRActive = false;
            sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(0u, std::memory_order_relaxed);
            if (firedodo_sl::sRuntime.dlssGActive)
            {
                disableStreamlineFrameGenMode();
            }
        }

        const bool vsync = pkt.settings.renderVSyncEnable;
        const UINT syncInterval = vsync ? 1u : 0u;
        const UINT presentFlags = (vsync || !sSwapChainAllowTearingSupported) ? 0u : DXGI_PRESENT_ALLOW_TEARING;

        // Emit RENDERSUBMIT_END strictly after all D3D12 ExecuteCommandLists complete on CPU!
        setLatencyMarker(3); // RENDERSUBMIT_END
        const bool activePilot = pkt.camera.activePilot;
        bool liveFgPrepared = false;
        if (activePilot)
        {
            FiredodoFrameGenInputsV2 inputs{};
            const bool typed = worldStartedWorker && isFullCutoverActiveWorker &&
                mReflexActive && mReflexMode == 1 &&
                sReflexPacer.backend == ReflexBackendKind::Streamline && !runNativeFrameGenWorker &&
                !firedodo_sl::sRuntime.dlssGActive && !runNativeDxrWorker && !mPublicDLSSActive &&
                firedodoQueryDirectNativeFrameGenInputsV2(&inputs);
            const auto fence = typed ? firedodoFrameGenPilotWorldFenceForTest(*queue, rrWorldSubmission) : 0u;
            if (!firedodo_streamline::prepareFrameGenPilotPresentForTest(
                    *sc3, *queue, *backBuf, inputs, rrWorldSubmission, fence))
            {
                return false;
            }
        }
        else if (pkt.camera.deliveryTest && worldStartedWorker && isFullCutoverActiveWorker &&
                 mReflexActive && sReflexPacer.backend == ReflexBackendKind::Streamline &&
                 !runNativeFrameGenWorker && !firedodo_sl::sRuntime.dlssGActive)
        {
            FiredodoFrameGenInputsV2 inputs{};
            if (firedodoQueryDirectNativeFrameGenInputsV2(&inputs))
            {
                firedodo_streamline::observeFrameGenDeliveryForTest(*sc3, *backBuf, inputs);
            }
        }
        else if (!pkt.camera.deliveryTest)
        {
            const bool wantLiveFg =
                worldStartedWorker &&
                isFullCutoverActiveWorker &&
                runNativeFrameGenWorker &&
                mReflexActive &&
                sReflexPacer.backend == ReflexBackendKind::Streamline &&
                !pkt.camera.snapshot &&
                !pkt.camera.cubeSnapshot;
            if (wantLiveFg)
            {
                FiredodoFrameGenInputsV2 fgInputs{};
                const bool gotInputs = firedodoQueryDirectNativeFrameGenInputsV2(&fgInputs);
                liveFgPrepared = firedodo_streamline::prepareLiveFrameGenPresent(
                    *sc3, *queue, *backBuf, fgInputs, gotInputs);
            }
            else if (firedodo_streamline::isLiveFrameGenActive())
            {
                firedodo_streamline::disableLiveFrameGen(false);
            }
        }
        bool fsr3LiveFgPrepared = false;
        UINT fsr3SubmittedSlot = 3u;
        if (firedodo_fsr3::isFrameGenSwapChainWrapped())
        {
            ID3D12Resource* const directUiRes = firedodo_fsr3::lastFrameDirectUiResource();
            IDXGISwapChain4* sc4 = nullptr;
            if (SUCCEEDED(sc3->QueryInterface(__uuidof(IDXGISwapChain4), reinterpret_cast<void**>(&sc4))) && sc4)
            {
                const bool wantFsr3LiveFg =
                    worldStartedWorker &&
                    isFullCutoverActiveWorker &&
                    pkt.settings.renderFsr3FrameGen &&
                    !liveFgPrepared &&
                    !activePilot &&
                    !pkt.camera.snapshot &&
                    !pkt.camera.cubeSnapshot;
                if (wantFsr3LiveFg)
                {
                    FiredodoFrameGenInputsV2 fgInputs{};
                    const bool gotFgInputs = firedodoQueryDirectNativeFrameGenInputsV2(&fgInputs);
                    if (gotFgInputs &&
                        (directUiRes || fgInputs.hudlessColorResource) && fgInputs.depthResource && fgInputs.motionVectorsResource)
                    {
                        auto* d3dDev = reinterpret_cast<ID3D12Device*>(mD3D12Device);
                        const UINT fgSlot = static_cast<UINT>(mD3D12PresentCount % 3u);
                        if (sFsrFgDev != d3dDev)
                        {
                            releaseFsrFgCmdResources();
                            sFsrFgDev = d3dDev;
                        }
                        if (sFsrFgSlotFence[fgSlot] != 0u && mD3D12PresentFence)
                        {
                            auto* pf = reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence);
                            if (pf->GetCompletedValue() < sFsrFgSlotFence[fgSlot])
                            {
                                if (mD3D12PresentFenceEvent &&
                                    SUCCEEDED(pf->SetEventOnCompletion(sFsrFgSlotFence[fgSlot], mD3D12PresentFenceEvent)))
                                {
                                    WaitForSingleObject(mD3D12PresentFenceEvent, 2000u);
                                }
                            }
                        }
                        if (d3dDev && !sFsrFgAllocs[fgSlot])
                        {
                            (void)d3dDev->CreateCommandAllocator(
                                D3D12_COMMAND_LIST_TYPE_DIRECT,
                                __uuidof(ID3D12CommandAllocator),
                                reinterpret_cast<void**>(&sFsrFgAllocs[fgSlot]));
                        }
                        if (d3dDev && sFsrFgAllocs[fgSlot] && !sFsrFgCmdList)
                        {
                            if (SUCCEEDED(d3dDev->CreateCommandList(
                                    0u, D3D12_COMMAND_LIST_TYPE_DIRECT, sFsrFgAllocs[fgSlot], nullptr,
                                    __uuidof(ID3D12GraphicsCommandList),
                                    reinterpret_cast<void**>(&sFsrFgCmdList))) && sFsrFgCmdList)
                            {
                                (void)sFsrFgCmdList->Close();
                            }
                        }
                        if (sFsrFgAllocs[fgSlot] && sFsrFgCmdList &&
                            SUCCEEDED(sFsrFgAllocs[fgSlot]->Reset()) &&
                            SUCCEEDED(sFsrFgCmdList->Reset(sFsrFgAllocs[fgSlot], nullptr)))
                        {
                            static auto sLastFsrFgTime = std::chrono::steady_clock::now();
                            const auto nowFg = std::chrono::steady_clock::now();
                            const float fgDeltaMs = std::clamp(
                                static_cast<float>(std::chrono::duration<double, std::milli>(nowFg - sLastFsrFgTime).count()),
                                1.0f, 100.0f);
                            sLastFsrFgTime = nowFg;

                            firedodo_fsr3::FrameGenFrameParams fgP{};
                            fgP.device = d3dDev;
                            fgP.cmdList = sFsrFgCmdList;
                            fgP.swapChain = sc4;
                            fgP.hudLessColor = fgInputs.hudlessColorResource;
                            fgP.hudLessColorState = static_cast<D3D12_RESOURCE_STATES>(fgInputs.hudlessColorState);
                            fgP.uiResource = directUiRes ? directUiRes : fgInputs.uiColorAndAlphaResource;
                            fgP.uiResourceState = static_cast<D3D12_RESOURCE_STATES>(fgInputs.uiColorAndAlphaState);
                            fgP.depthInput = fgInputs.depthResource;
                            fgP.depthInputState = static_cast<D3D12_RESOURCE_STATES>(fgInputs.depthState);
                            fgP.motionVectorsInput = fgInputs.motionVectorsResource;
                            fgP.motionVectorsInputState = static_cast<D3D12_RESOURCE_STATES>(fgInputs.motionVectorsState);
                            fgP.backBufferFormat = static_cast<DXGI_FORMAT>(mSwapChainFormat);
                            fgP.renderWidth = fgInputs.renderWidth;
                            fgP.renderHeight = fgInputs.renderHeight;
                            fgP.displayWidth = fgInputs.width;
                            fgP.displayHeight = fgInputs.height;
                            fgP.jitterOffsetPxX = fgInputs.jitterOffsetPxX;
                            fgP.jitterOffsetPxY = fgInputs.jitterOffsetPxY;
                            fgP.mvScaleX = fgInputs.motionVecScaleToUvX * static_cast<float>(std::max<uint32_t>(1u, fgInputs.renderWidth));
                            fgP.mvScaleY = fgInputs.motionVecScaleToUvY * static_cast<float>(std::max<uint32_t>(1u, fgInputs.renderHeight));
                            fgP.frameTimeDeltaMs = fgDeltaMs;
                            fgP.cameraNear = std::max(fgInputs.nearZ, 0.08f);
                            fgP.cameraFar = std::max(fgInputs.farZ, fgP.cameraNear + 1.0f);
                            fgP.cameraFovYRadians = fgInputs.fovYRadians;
                            std::memcpy(fgP.cameraPosition, fgInputs.cameraPosWorld, sizeof(fgP.cameraPosition));
                            std::memcpy(fgP.cameraUp, fgInputs.cameraUp, sizeof(fgP.cameraUp));
                            std::memcpy(fgP.cameraRight, fgInputs.cameraRight, sizeof(fgP.cameraRight));
                            std::memcpy(fgP.cameraForward, fgInputs.cameraFwd, sizeof(fgP.cameraForward));
                            fgP.minLuminanceNits = mDisplayMinLuminance;
                            fgP.maxLuminanceNits = std::max(mDisplayMaxLuminance, 100.0f);
                            fgP.hdr10PQ = mHDRActive;
                            fgP.reverseZ = (fgInputs.reverseZ != 0u);
                            fgP.resetHistory = (fgInputs.cameraCutReset != 0u);
                            fgP.useDirectUiResource = (directUiRes != nullptr);

                            fsr3LiveFgPrepared = firedodo_fsr3::prepareFrameGenPresent(fgP);
                            if (SUCCEEDED(sFsrFgCmdList->Close()) && fsr3LiveFgPrepared)
                            {
                                ID3D12CommandList* fgLists[1] = { sFsrFgCmdList };
                                queue->ExecuteCommandLists(1u, fgLists);
                                fsr3SubmittedSlot = fgSlot;
                            }
                            else if (!fsr3LiveFgPrepared)
                            {
                                LL_WARNS_ONCE("Firedodo") << "[FSR3] prepareFrameGenPresent returned false (display="
                                                          << fgP.displayWidth << "x" << fgP.displayHeight
                                                          << ", render=" << fgP.renderWidth << "x" << fgP.renderHeight << ")." << LL_ENDL;
                            }
                        }
                    }
                    else
                    {
                        LL_WARNS_ONCE("Firedodo") << "[FSR3] FrameGen inputs unavailable this frame (gotInputs="
                                                  << (gotFgInputs ? 1 : 0)
                                                  << ", hudless=" << (fgInputs.hudlessColorResource ? 1 : 0)
                                                  << ", depth=" << (fgInputs.depthResource ? 1 : 0)
                                                  << ", mv=" << (fgInputs.motionVectorsResource ? 1 : 0) << ")." << LL_ENDL;
                    }
                }
                if (!fsr3LiveFgPrepared)
                {
                    firedodo_fsr3::disableFrameGenForFrame(sc4, directUiRes);
                }
                sc4->Release();
            }
        }
        const auto beforePacing = std::chrono::steady_clock::now();
        if (!firedodo_streamline::isLiveFrameGenActive() && !liveFgPrepared &&
            !firedodo_fsr3::isFrameGenActive() && !fsr3LiveFgPrepared)
        {
            waitForSwapChainFrameLatencyTicket(
                mD3D12SwapChainActive, mD3D12SwapChain, targetW, targetH,
                mD3D12FrameCount, true, &pkt);
        }
        setLatencyMarker(4); // PRESENT_START
        if (activePilot && !firedodo_streamline::frameGenPilotPresentStartAcceptedForTest())
        {
            return false;
        }
        const auto observer = tNativePresentObserver;
        LARGE_INTEGER presentBegin{}, presentEnd{};
        if (observer.callback)
        {
            QueryPerformanceCounter(&presentBegin);
        }
        const auto tPresent0 = std::chrono::steady_clock::now();
        const HRESULT hr = sc3->Present(syncInterval, presentFlags);
        const auto tPresent1 = std::chrono::steady_clock::now();
        firedodo_frame_pacing::sLastPresentMs.store(
            std::chrono::duration<double, std::milli>(tPresent1 - tPresent0).count(),
            std::memory_order_relaxed);
        if (observer.callback)
        {
            QueryPerformanceCounter(&presentEnd);
        }
        setLatencyMarker(5); // PRESENT_END
        if (observer.callback)
        {
            observer.callback(observer.context, {
                sc3, mD3D12PresentCount + 1u, presentBegin.QuadPart, presentEnd.QuadPart,
                syncInterval, presentFlags, static_cast<std::int32_t>(hr)});
        }
        sSwapChainLatencyTicketAcquired = false;
        sWaitedSwapChainTicketFrame = ~U64{0u};
        if (activePilot && !firedodo_streamline::finishFrameGenPilotPresentForTest(*sc3, *queue, hr))
        {
            return false;
        }
        if (liveFgPrepared)
        {
            firedodo_streamline::finishLiveFrameGenPresent(*sc3, hr);
            firedodo_streamline::LiveFrameGenTelemetry slFg{};
            firedodo_streamline::queryLiveFrameGenTelemetry(slFg);
            mGeneratedFramesCount = slFg.generatedFrames;
        }
        else if (fsr3LiveFgPrepared)
        {
            firedodo_fsr3::LiveTelemetry fsrTel{};
            firedodo_fsr3::queryTelemetry(fsrTel);
            mGeneratedFramesCount = fsrTel.generatedFrames;
        }

        if (FAILED(hr))
        {
            LL_WARNS("Firedodo") << "presentD3D12 IDXGISwapChain3::Present failed: 0x"
                                 << std::hex << hr << std::dec << LL_ENDL;
            quarantineRemovedDevice(hr);
            return true;
        }

        // Signal retirement fence strictly after IDXGISwapChain3::Present completes
        if (queue && mD3D12PresentFence)
        {
            ++mD3D12PresentFenceValue;
            queue->Signal(
                reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence),
                mD3D12PresentFenceValue);
            if (backIdx < 3)
            {
                sD3D12PresentAllocatorFenceValues[backIdx] = mD3D12PresentFenceValue;
            }
            if (fsr3SubmittedSlot < 3u)
            {
                sFsrFgSlotFence[fsr3SubmittedSlot] = mD3D12PresentFenceValue;
            }
            sReflexPacer.recordPresentFenceSignal(
                mD3D12PresentFenceValue,
                reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence));
        }

        mD3D12PresentCount++;
        mD3D12FrameCount++;
        const auto workerEnd = std::chrono::steady_clock::now();
        static thread_local std::chrono::steady_clock::time_point nextWorkerReport{};
        if (worldStartedWorker && workerEnd - workerStart >= std::chrono::milliseconds(50) && workerEnd >= nextWorkerReport)
        {
            nextWorkerReport = workerEnd + std::chrono::seconds(2);
            using Ms = std::chrono::duration<double, std::milli>;
            LL_WARNS("Firedodo") << "[D3D12PresentWorkerSlow] frame=" << pkt.camera.viewerFrame
                << " packet=" << pkt.frameId << " recordAndPrepMs=" << Ms(beforePacing - workerStart).count()
                // Round 27: recordAndPrepMs split into the preparation (of it the deferred-release
                // pump), the native scene frame (record and submit, [D3D12RecordSlowPhases]) and the
                // work after it (RTX features, frame generation inputs, latency markers).
                << " prepMs=" << Ms(tScene0 - workerStart).count() << " pumpMs=" << Ms(tPump1 - tPump0).count()
                << " sceneMs=" << Ms(tScene1 - tScene0).count() << " postSceneMs=" << Ms(beforePacing - tScene1).count()
                << " pacingAndMarkersMs=" << Ms(tPresent0 - beforePacing).count()
                << " dxgiPresentMs=" << Ms(tPresent1 - tPresent0).count()
                << " afterPresentMs=" << Ms(workerEnd - tPresent1).count() << LL_ENDL;
        }
        if (mD3D12PresentCount == 1u || (mD3D12PresentCount % 300u) == 0u)
        {
            extern void firedodoQueryNativeD3D12UiPresentSummary(
                U64& outDrawsTotal, U64& outSkippedPendingTex, U64& outRttCopies, U32& outActiveTex) noexcept;
            U64 commonUiDrawsTotal = 0u;
            U64 commonUiSkippedPending = 0u;
            U64 commonUiRttCopies = 0u;
            U32 commonUiActiveTex = 0u;
            firedodoQueryNativeD3D12UiPresentSummary(
                commonUiDrawsTotal, commonUiSkippedPending, commonUiRttCopies, commonUiActiveTex);
            LL_INFOS("Firedodo") << "NativeD3D12SwapChainPresent frame=" << mD3D12PresentCount
                                 << " extent=" << targetW << "x" << targetH
                                 << " backIdx=" << backIdx
                                 << " vsync=" << (vsync ? 1 : 0)
                                 << " source=" << presentSource
                                 << " worldStarted=" << (worldStartedWorker ? 1 : 0)
                                 << " fullCutover=" << (isFullCutoverActiveWorker ? 1 : 0)
                                 << " zeroGl=" << (pkt.settings.zeroGlModeActive ? 1 : 0)
                                 << " sharedGlUiBound=0"
                                 << " glOverlayBlitsTotal=0"
                                 << " glFenceWaitAttemptsTotal=0"
                                 << " glFenceWait=zero-gl-disabled"
                                 << " glFlushesTotal=0"
                                 << " commonUiDrawsTotal=" << commonUiDrawsTotal
                                 << " commonUiSkippedPending=" << commonUiSkippedPending
                                 << " commonUiRttCopies=" << commonUiRttCopies
                                 << " commonUiActiveTex=" << commonUiActiveTex << LL_ENDL;
        }
        if (pkt.camera.waitForNextPicture) // and the main thread waits for this one: sleepReflex()
        {
            waitForSwapChainFrameLatencyTicket(
                mD3D12SwapChainActive, mD3D12SwapChain, targetW, targetH,
                mD3D12FrameCount, true, &pkt);
        }
        return true;
    }

    // Main-thread snapshot & packet dispatch
    const auto setupStart = std::chrono::steady_clock::now();
    if (!firedodo_streamline::frameGenPilotCanRenderForTest()) return false;
    StreamlineFrameScope streamlineFrame{sReflexPacer.backend == ReflexBackendKind::Streamline};

    if (!mInitialized || !gViewerWindow)
    {
        return true;
    }

    if (mMainWindowNativePresenterQuarantined)
    {
        // B5: Never leave the user staring at a silently frozen frame after a TDR/device-removed event.
        if (sPendingDeviceLostDialog.exchange(false, std::memory_order_acq_rel))
        {
            const U32 reasonCode = sPendingDeviceLostReason.load(std::memory_order_relaxed);
            if (!firedodoSuppressErrorDialogsForTest())
            {
                const std::string msg = llformat(
                    "Your graphics driver stopped responding or was reset (Direct3D 12 Device Removed, code 0x%08X).\n\n"
                    "Wildfire has written diagnostic details to Wildfire.log and enabled extended GPU diagnostics (DRED) for your next launch.\n\n"
                    "If this repeats, try updating your GPU driver or disabling Ray Tracing.\n\n"
                    "Wildfire will now close.",
                    reasonCode);
                OSMessageBox(msg, "Wildfire - Graphics Device Reset (TDR)", OSMB_OK);
            }
            if (LLAppViewer::instance())
            {
                LLAppViewer::instance()->forceQuit();
            }
        }
        // Keep legacy swapBuffers() suppressed while the native presenter owns the window.
        firedodoPumpDirectNativeD3D12DeferredRetirements();
        return true;
    }

    if (shouldSuppressLegacyGlSwapBuffersForF4c())
    {
        if (!streamlineFrame.active)
        {
            setLatencyMarker(3); // RENDERSUBMIT_END
            setLatencyMarker(4); // PRESENT_START
            setLatencyMarker(5); // PRESENT_END
        }
        mD3D12PresentCount++;
        mD3D12FrameCount++;
        return true;
    }

    if (mD3D12Initialized && mGpuBudgetScopeActive)
    {
        refreshGpuBudgetSnapshot();
        sNativeRtxBudgetSuppressedFlag.store(
            mNativeRtxBudgetSuppressed || sNativeRtxBudgetHysteresis.backgroundFocusVramPaused,
            std::memory_order_release);
        if (mGpuBudgetDeviceLost)
        {
            quarantineRemovedDevice();
            if (mMainWindowNativePresenterQuarantined)
            {
                return true;
            }
        }
    }

    static thread_local U64 sMainThreadPresentPollCount = 0u;
    const U64 mainThreadPollFrame = sMainThreadPresentPollCount++;
    void* mainHwnd = nullptr;
    if (void* hwnd = gViewerWindow->getPlatformWindow())
    {
        mainHwnd = hwnd;
        const S32 winW = gViewerWindow->getWindowWidthRaw();
        const S32 winH = gViewerWindow->getWindowHeightRaw();
        if (winW > 0 && winH > 0)
        {
            if (!sCachedWindowMonitor ||
                sCachedMonitorHwnd != hwnd ||
                sCachedMonitorWinW != winW ||
                sCachedMonitorWinH != winH ||
                (mainThreadPollFrame % 60u) == 0u)
            {
                sCachedWindowMonitor = MonitorFromWindow(static_cast<HWND>(hwnd), MONITOR_DEFAULTTONEAREST);
                sCachedMonitorHwnd = hwnd;
                sCachedMonitorWinW = winW;
                sCachedMonitorWinH = winH;
            }
            const HMONITOR curMon = sCachedWindowMonitor;
            bool hdrToggleCheck = (curMon != sCurrentSwapChainMonitor);
            if (!hdrToggleCheck && (mainThreadPollFrame % 60u) == 0u)
            {
                // R80 (C9): Re-probe DXGIOutput6 on the active monitor so live Windows HDR toggles
                // on the same monitor trigger swapchain format reconfiguration without moving windows.
                const Hdr10EnvMode envMode = queryHdr10EnvMode();
                const WindowHdr10ProbeResult liveProbe = probeWindowHdr10Display(
                    static_cast<HWND>(hwnd),
                    reinterpret_cast<ID3D12Device*>(mD3D12Device),
                    nullptr);
                mHDRSupported = liveProbe.monitorIsHdr10;
                if (liveProbe.maxLuminanceNits > 80.0f && std::isfinite(liveProbe.maxLuminanceNits))
                {
                    mDisplayMaxLuminance = liveProbe.maxLuminanceNits;
                    sDisplayMaxFullFrameLuminance = liveProbe.maxFullFrameLuminanceNits;
                    mDisplayMinLuminance = liveProbe.minLuminanceNits;
                }
                const bool wantHdrNow = resolveDesiredHdr10State(liveProbe, envMode);
                const int wantFmtNow = wantHdrNow
                    ? DXGI_FORMAT_R10G10B10A2_UNORM
                    : DXGI_FORMAT_R8G8B8A8_UNORM;
                hdrToggleCheck = (wantFmtNow != mSwapChainFormat);
            }

            const bool wantFsr3FgNow =
                gSavedSettings.controlExists("RenderFSR3FrameGen") &&
                gSavedSettings.getBOOL("RenderFSR3FrameGen") &&
                firedodo_fsr3::isFrameGenAvailable() &&
                !(gSavedSettings.controlExists("RenderDLSSFrameGen") &&
                  gSavedSettings.getBOOL("RenderDLSSFrameGen") &&
                  mFrameGenSupported);
            if (!wantFsr3FgNow)
            {
                sFsr3FgWrapFailedForSession = false;
            }
            const bool fsr3FgToggleCheck =
                mD3D12SwapChainActive &&
                (firedodo_fsr3::isFrameGenSwapChainWrapped() != wantFsr3FgNow) &&
                !(wantFsr3FgNow && sFsr3FgWrapFailedForSession);
            if (fsr3FgToggleCheck)
            {
                LL_INFOS("Firedodo") << "[FSR3] Live Frame Generation swapchain toggle -> "
                                     << (wantFsr3FgNow ? "ON" : "OFF")
                                     << ", reconfiguring DX12 swapchain." << LL_ENDL;
            }

            if (!mD3D12SwapChainActive || !mD3D12SwapChain ||
                mSwapChainWidth != static_cast<U32>(winW) ||
                mSwapChainHeight != static_cast<U32>(winH) ||
                hdrToggleCheck ||
                fsr3FgToggleCheck)
            {
                if (!initD3D12SwapChain(hwnd, static_cast<U32>(winW), static_cast<U32>(winH)))
                {
                    quarantineRemovedDevice();
                    // B4: If D3D12 hardware initialization itself failed (e.g. RDP, VM, WARP, unsupported GPU/OS),
                    // show an explicit diagnostic dialog once and exit cleanly instead of retrying every frame.
                    if (!mD3D12Initialized && !sPendingDeviceLostDialog.load(std::memory_order_acquire))
                    {
                        mMainWindowNativePresenterQuarantined = true;
                        static bool sStartupFatalShown = false;
                        if (!sStartupFatalShown)
                        {
                            sStartupFatalShown = true;
                            LL_WARNS("Firedodo") << "[D3D12StartupFatal] Hardware D3D12 initialization failed; exiting cleanly." << LL_ENDL;
                            if (!firedodoSuppressErrorDialogsForTest())
                            {
                                OSMessageBox(
                                    "Wildfire could not initialize a hardware Direct3D 12 graphics device.\n\n"
                                    "Wildfire requires 64-bit Windows 10 (version 1909+) or Windows 11 with a Direct3D 12 hardware GPU.\n"
                                    "Remote Desktop (RDP), virtual machines without D3D12 passthrough, and software adapters (WARP) are not supported.\n\n"
                                    "See Wildfire.log for details and check system requirements at:\n"
                                    "https://github.com/jamidess/Wildfire",
                                    "Wildfire - Direct3D 12 Required",
                                    OSMB_OK);
                            }
                            if (LLAppViewer::instance())
                            {
                                LLAppViewer::instance()->forceQuit();
                            }
                        }
                    }
                    firedodoPumpDirectNativeD3D12DeferredRetirements();
                    return true;
                }
            }
        }
    }

    if (!mMainWindowNativePresenterActive || !mD3D12SwapChainActive || !mD3D12SwapChain)
    {
        LL_WARNS_ONCE("Firedodo") << "presentD3D12: D3D12 swapchain is not ready; suppressing legacy swapBuffers()." << LL_ENDL;
        firedodoPumpDirectNativeD3D12DeferredRetirements();
        return true;
    }

    if (mSwapChainWidth == 0 || mSwapChainHeight == 0 ||
        (gViewerWindow->getWindow() && gViewerWindow->getWindow()->getMinimized()))
    {
        firedodoPumpDirectNativeD3D12DeferredRetirements();
        return true;
    }

    firedodoSyncNativeD3D12ZeroGlModeFromSettings();
    const bool zeroGlMode = firedodoIsNativeD3D12ZeroGlModeActive();
    const bool isFullCutoverActive = firedodoIsNativeD3D12FullCutoverActive();
    const bool worldStarted = LLStartUp::getStartupState() >= STATE_STARTED && !firedodoIsLoadingScreenPicture();
    const EFiredodoDLSSMode curDlssMode = getDLSSMode();
    bool fsaaWantsDlss = true;
    if (gSavedSettings.controlExists("RenderFSAAType"))
    {
        static LLCachedControl<U32> sPresentFsaaType(gSavedSettings, "RenderFSAAType", 2u);
        fsaaWantsDlss = (sPresentFsaaType() == 3u);
    }
    const bool presentDlssDeviceHealthy =
        mD3D12SwapChainActive && mD3D12Device && !mNGXCleanupFailed &&
        !mMainWindowNativePresenterQuarantined && mSharedInteropLifetime.allowsCommands() &&
        SUCCEEDED(static_cast<ID3D12Device*>(mD3D12Device)->GetDeviceRemovedReason());
    auto runPresentDlssRecovery = [&](bool enabledNow) noexcept {
        if (firedodo_d3d12_rtx::shouldRecoverDlssFaultOnEnable(
                enabledNow,
                mDLSSSessionFault == DLSSSessionFault::EvaluationError,
                presentDlssDeviceHealthy))
        {
            if (mDLSSSessionFault == DLSSSessionFault::EvaluationError)
            {
                mDLSSSessionFault = DLSSSessionFault::None;
                mDLSSFeatureMode = EFiredodoDLSSMode::Disabled;
            }
            firedodo_streamline::resetDlssSrFault();
            firedodo_streamline::resetDlssRrFault();
            mDLSSResetPending = true;
            LL_INFOS("Firedodo") << "[StreamlineDLSS] Recovered DLSS SR/RR session state after Off -> On toggle." << LL_ENDL;
        }
    };
    if (mDLSSMode != curDlssMode)
    {
        if (mDLSSMode == EFiredodoDLSSMode::Disabled)
        {
            runPresentDlssRecovery(false);
        }
        mDLSSMode = curDlssMode;
    }
    runPresentDlssRecovery(fsaaWantsDlss && curDlssMode != EFiredodoDLSSMode::Disabled);
    const bool runNativeFrameGenRequested = isFrameGenEnabled();
    const bool nativeDxrRequested = worldStarted && isFullCutoverActive && isDXREnabled();
    auto* budgetProbe = tNativeRtxBudgetProbe;
    const bool probeControlled = (budgetProbe != nullptr);
    bool viewerHasFocus = true;
#if defined(LL_WINDOWS)
    if (!probeControlled && mainHwnd != nullptr)
    {
        const HWND fgHwnd = GetForegroundWindow();
        if (fgHwnd != nullptr && fgHwnd != static_cast<HWND>(mainHwnd))
        {
            DWORD fgPid = 0u;
            GetWindowThreadProcessId(fgHwnd, &fgPid);
            viewerHasFocus = (fgPid == GetCurrentProcessId());
        }
    }
#endif
    const bool userDxrJustEnabled =
        !probeControlled && nativeDxrRequested && !sNativeRtxBudgetHysteresis.lastUserDxrEnabled;
    if (!probeControlled)
    {
        sNativeRtxBudgetHysteresis.lastUserDxrEnabled = nativeDxrRequested;
    }
    if (!isDXREnabled() || probeControlled)
    {
        sAllowDxrCacheRetireWhileSuppressed.store(true, std::memory_order_relaxed);
        if (probeControlled)
        {
            sNativeRtxBudgetHysteresis.reset();
        }
        else
        {
            // Explicit user PT Off clears any latched VRAM suppression / cooldown so a subsequent
            // Off -> On toggle starts clean instead of staying stuck in an old cooldown.
            mNativeRtxBudgetSuppressed = false;
            mNativeRtxBudgetPressure.reset();
            sNativeRtxBudgetSuppressedFlag.store(false, std::memory_order_relaxed);
            sNativePtVramSoftPressureFlag.store(false, std::memory_order_relaxed);
            sNativeRtxBudgetHysteresis.holdCooldownActive = false;
            sNativeRtxBudgetHysteresis.recentFlapCount = 0u;
            sNativeRtxBudgetHysteresis.suppressedFrames = 0u;
            sNativeRtxBudgetHysteresis.prePauseSlabReclaimFrames = 0u;
            sNativeRtxBudgetHysteresis.healthyHeadroomSince = {};
            sNativeRtxBudgetHysteresis.userEnableGraceUntil = {};
            sNativeRtxBudgetHysteresis.focusRestoreGraceUntil = {};
            sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil = {};
            sNativeRtxBudgetHysteresis.backgroundFocusVramPaused = false;
            sNativeRtxBudgetHysteresis.reservedVramForResumeBytes.store(0u, std::memory_order_relaxed);
            sNativeRtxBudgetHysteresis.urgentSlabReclaimRequested.store(false, std::memory_order_relaxed);
        }
    }
    else if (userDxrJustEnabled)
    {
        const auto enableNow = std::chrono::steady_clock::now();
        mNativeRtxBudgetSuppressed = false;
        mNativeRtxBudgetPressure.reset();
        sNativeRtxBudgetSuppressedFlag.store(false, std::memory_order_relaxed);
        sNativePtVramSoftPressureFlag.store(false, std::memory_order_relaxed);
        sNativeRtxBudgetHysteresis.holdCooldownActive = false;
        sNativeRtxBudgetHysteresis.recentFlapCount = 0u;
        sNativeRtxBudgetHysteresis.suppressedFrames = 0u;
        sNativeRtxBudgetHysteresis.prePauseSlabReclaimFrames = 0u;
        sNativeRtxBudgetHysteresis.healthyHeadroomSince = {};
        sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil = {};
        sNativeRtxBudgetHysteresis.backgroundFocusVramPaused = false;
        // Give slab compaction & world texture budget a 3.5s grace window while staging PT
        // allocations over 4 warmup frames so empty texture slabs (often 1-2 GiB slack after PT Off)
        // reap back to DXGI before the VRAM guard can prematurely re-suppress a fresh Off -> On toggle.
        sNativeRtxBudgetHysteresis.userEnableGraceUntil = enableNow + std::chrono::milliseconds(3500);
        if (!hasAnyDxrAccelerationCaches() && !mRTReflectionSharedD3D12)
        {
            sNativeRtxBudgetHysteresis.resumeWarmupFramesRemaining.store(4u, std::memory_order_release);
        }
        sNativeRtxBudgetHysteresis.urgentSlabReclaimRequested.store(true, std::memory_order_relaxed);
        const UINT64 peakEst = std::clamp<UINT64>(
            std::max<UINT64>(
                sNativeRtxBudgetHysteresis.peakDxrFootprintBytes.load(std::memory_order_relaxed),
                1024ULL * 1024ULL * 1024ULL),
            768ULL * 1024ULL * 1024ULL,
            2048ULL * 1024ULL * 1024ULL);
        sNativeRtxBudgetHysteresis.reservedVramForResumeBytes.store(peakEst, std::memory_order_relaxed);
    }
    if (!probeControlled)
    {
        if (!viewerHasFocus)
        {
            sNativeRtxBudgetHysteresis.wasUnfocusedLastFrame = true;
        }
        else if (sNativeRtxBudgetHysteresis.wasUnfocusedLastFrame)
        {
            // Returning from Alt-Tab: WDDM restores full foreground DXGI budget over the next few
            // frames. Clear any temporary background pause immediately and grant a short grace window
            // so a 1-frame stale unfocused budget snapshot never triggers a 12s VRAM lockout.
            sNativeRtxBudgetHysteresis.wasUnfocusedLastFrame = false;
            sNativeRtxBudgetHysteresis.backgroundFocusVramPaused = false;
            sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil = {};
            sNativeRtxBudgetHysteresis.focusRestoreGraceUntil =
                std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
            mNativeRtxBudgetPressure.reset();
        }
    }
    bool foregroundAllowCacheRetire = sAllowDxrCacheRetireWhileSuppressed.load(std::memory_order_relaxed);
    if (nativeDxrRequested || (worldStarted && isFullCutoverActive && mNativeRtxBudgetSuppressed))
    {
        firedodo_gpu::BudgetSnapshot sample{};
        const bool measured = getGpuBudgetSnapshot(sample);
        bool testInput = false;
        if (budgetProbe)
        {
            budgetProbe->measured = sample;
            if (measured && sample.local.known && sample.local.result >= 0 && sample.local.budgetBytes > 0)
            {
                switch (budgetProbe->sampleMode)
                {
                case firedodo_gpu::NativeRtxBudgetSampleMode::ReplaceLocal:
                    sample.local.budgetBytes = budgetProbe->localBudgetBytes;
                    sample.local.usageBytes = budgetProbe->localUsageBytes;
                    testInput = true;
                    break;
                case firedodo_gpu::NativeRtxBudgetSampleMode::MissingLocal:
                    sample.local = {};
                    testInput = true;
                    break;
                case firedodo_gpu::NativeRtxBudgetSampleMode::Stale:
                    sample.ageSeconds = firedodo_gpu::TexturePressureController::maxAgeSeconds + 1.0;
                    testInput = true;
                    break;
                default:
                    break;
                }
            }
        }
        if (!probeControlled && !viewerHasFocus)
        {
            // While Alt-Tabbed away, Windows WDDM temporarily shrinks background apps' DXGI budget.
            // Never let that artificial background shrinkage latch the 12-60s foreground VRAM suppression
            // cooldown or retire warm DXR BLAS/RT caches; pause DXR dispatch with multi-second hysteresis
            // so a second-monitor window does not strobe PT on/off multiple times per second, then
            // resume seamlessly on Frame 1 when focus returns.
            const auto bgNow = std::chrono::steady_clock::now();
            const bool bgBudgetValid =
                measured && sample.local.known && sample.local.result >= 0 && sample.local.budgetBytes > 0;
            const bool bgBudgetTight =
                bgBudgetValid &&
                (sample.local.overBudget() == 1 || sample.local.headroom() < (256ULL * 1024ULL * 1024ULL));
            const bool bgBudgetComfortablyFree =
                bgBudgetValid &&
                (sample.local.overBudget() == 0 && sample.local.headroom() >= (512ULL * 1024ULL * 1024ULL));
            if (bgBudgetTight)
            {
                sNativeRtxBudgetHysteresis.backgroundFocusVramPaused = true;
                sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil = bgNow + std::chrono::seconds(8);
            }
            else if (sNativeRtxBudgetHysteresis.backgroundFocusVramPaused)
            {
                const bool holdExpired =
                    (sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil.time_since_epoch().count() == 0) ||
                    (bgNow >= sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil);
                if (holdExpired && bgBudgetComfortablyFree)
                {
                    sNativeRtxBudgetHysteresis.backgroundFocusVramPaused = false;
                    sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil = {};
                }
            }
            if (sNativeRtxBudgetHysteresis.backgroundFocusVramPaused)
            {
                sAllowDxrCacheRetireWhileSuppressed.store(false, std::memory_order_relaxed);
            }
        }
        else
        {
        sNativeRtxBudgetHysteresis.backgroundFocusVramPaused = false;
        sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil = {};
        auto next = mNativeRtxBudgetPressure;
        const auto pressure = next.update(sample);
        const bool wasSuppressed = mNativeRtxBudgetSuppressed;
        const char* effectiveReason = pressure.reason;
        // A missing or stale observation cannot count as a healthy recovery sample.
        // If no pressure was observed, retain the ordinary optional-effect behavior.
        if (pressure.valid || !wasSuppressed)
        {
            mNativeRtxBudgetPressure = next;
            if (probeControlled || !pressure.valid)
            {
                mNativeRtxBudgetSuppressed = pressure.active;
            }
            else
            {
                const auto now = std::chrono::steady_clock::now();
                const bool inUserEnableGrace =
                    (sNativeRtxBudgetHysteresis.userEnableGraceUntil.time_since_epoch().count() != 0) &&
                    (now < sNativeRtxBudgetHysteresis.userEnableGraceUntil);
                const bool inFocusRestoreGrace =
                    (sNativeRtxBudgetHysteresis.focusRestoreGraceUntil.time_since_epoch().count() != 0) &&
                    (now < sNativeRtxBudgetHysteresis.focusRestoreGraceUntil);
                std::uint32_t curRenderW = 0u, curRenderH = 0u, curOutW = 0u, curOutH = 0u;
                if (!firedodoGetNativeD3D12ActiveRenderSize(&curRenderW, &curRenderH, &curOutW, &curOutH) ||
                    curRenderW == 0u || curRenderH == 0u)
                {
                    curRenderW = mSwapChainWidth;
                    curRenderH = mSwapChainHeight;
                }
                const UINT64 curDenoiseBytes = firedodoEstimateDxrDenoiseTargetBytes(
                    curRenderW, curRenderH, firedodoQueryDirectNativeDxrRestirDiEnabled());
                const UINT64 liveDxrTotalNow =
                    std::max<UINT64>(estimateLiveDxrAccelerationCacheBytes(), firedodoQueryDxrGpuVramBytes()) +
                    curDenoiseBytes;
                if (!wasSuppressed && !pressure.active)
                {
                    sNativeRtxBudgetHysteresis.recordPeakFootprint(liveDxrTotalNow);
                }
                // Arm urgent texture-slab compaction & reaping as soon as VRAM approaches pressure
                // or while a fresh user PT Off -> On toggle is reclaiming dead slab slack.
                const bool wantUrgentSlabReclaim =
                    (pressure.nearSamples >= 1u) || pressure.active || wasSuppressed || inUserEnableGrace;
                sNativeRtxBudgetHysteresis.urgentSlabReclaimRequested.store(
                    wantUrgentSlabReclaim, std::memory_order_relaxed);

                if (!wasSuppressed && pressure.active)
                {
                    const UINT64 curSlabSlackBytes = firedodoQueryWorldSlabSlackBytes();
                    const UINT64 hardEmergThreshold =
                        (curSlabSlackBytes >= (512ULL * 1024ULL * 1024ULL))
                            ? (1024ULL * 1024ULL * 1024ULL)
                            : (512ULL * 1024ULL * 1024ULL);
                    const bool hardEmergencyOverBudget =
                        sample.local.known && (sample.local.excess() >= hardEmergThreshold);
                    const bool graceAllowsReclaim =
                        (inUserEnableGrace || inFocusRestoreGrace) &&
                        !(sample.local.known &&
                          sample.local.excess() >= (1024ULL * 1024ULL * 1024ULL) &&
                          curSlabSlackBytes < (128ULL * 1024ULL * 1024ULL));
                    if (graceAllowsReclaim)
                    {
                        mNativeRtxBudgetSuppressed = false;
                        effectiveReason = inUserEnableGrace ? "user-enable-grace" : "focus-restore-grace";
                    }
                    else if (!hardEmergencyOverBudget &&
                        curSlabSlackBytes >= (256ULL * 1024ULL * 1024ULL) &&
                        sNativeRtxBudgetHysteresis.prePauseSlabReclaimFrames < 45u)
                    {
                        ++sNativeRtxBudgetHysteresis.prePauseSlabReclaimFrames;
                        mNativeRtxBudgetSuppressed = false;
                        effectiveReason = "reclaiming-slab-slack";
                    }
                    else
                    {
                        sNativeRtxBudgetHysteresis.prePauseSlabReclaimFrames = 0u;
                        if (sNativeRtxBudgetHysteresis.lastEnteredAt.time_since_epoch().count() != 0 &&
                            (now - sNativeRtxBudgetHysteresis.lastEnteredAt) < std::chrono::seconds(90))
                        {
                            sNativeRtxBudgetHysteresis.recentFlapCount =
                                std::min<U32>(sNativeRtxBudgetHysteresis.recentFlapCount + 1u, 4u);
                        }
                        else
                        {
                            sNativeRtxBudgetHysteresis.recentFlapCount = 0u;
                        }
                        sNativeRtxBudgetHysteresis.suppressedAt = now;
                        sNativeRtxBudgetHysteresis.lastEnteredAt = now;
                        sNativeRtxBudgetHysteresis.healthyHeadroomSince = {};
                        sNativeRtxBudgetHysteresis.suppressedFrames = 0u;
                        sNativeRtxBudgetHysteresis.cachesRetiredInEpisode.store(false, std::memory_order_release);
                        sNativeRtxBudgetHysteresis.recordPeakFootprint(liveDxrTotalNow);
                        sNativeRtxBudgetHysteresis.retiredCacheBytes.store(
                            std::max<UINT64>(
                                sNativeRtxBudgetHysteresis.retiredCacheBytes.load(std::memory_order_relaxed),
                                liveDxrTotalNow),
                            std::memory_order_release);
                        sNativeRtxBudgetHysteresis.holdCooldownActive = true;
                        mNativeRtxBudgetSuppressed = true;
                    }
                }
                else if (wasSuppressed)
                {
                    sNativeRtxBudgetHysteresis.prePauseSlabReclaimFrames = 0u;
                    const UINT64 recordedFootprint = std::max<UINT64>(
                        sNativeRtxBudgetHysteresis.retiredCacheBytes.load(std::memory_order_acquire),
                        sNativeRtxBudgetHysteresis.peakDxrFootprintBytes.load(std::memory_order_relaxed));
                    const UINT64 minFullPtRebuildBytes = curDenoiseBytes + (384ULL * 1024ULL * 1024ULL);
                    const UINT64 fullRebuildEstimate = std::clamp<UINT64>(
                        std::max<UINT64>(recordedFootprint, minFullPtRebuildBytes),
                        512ULL * 1024ULL * 1024ULL,
                        4096ULL * 1024ULL * 1024ULL);
                    // Keep reserving PT's rebuild VRAM in the texture budget while suppressed.
                    sNativeRtxBudgetHysteresis.reservedVramForResumeBytes.store(
                        fullRebuildEstimate, std::memory_order_relaxed);

                    if (pressure.active || pressure.nearSamples > 0u || sample.local.overBudget() == 1)
                    {
                        if (pressure.active || sample.local.overBudget() == 1)
                        {
                            sNativeRtxBudgetHysteresis.suppressedAt = now;
                        }
                        sNativeRtxBudgetHysteresis.healthyHeadroomSince = {};
                        sNativeRtxBudgetHysteresis.holdCooldownActive = true;
                        mNativeRtxBudgetSuppressed = true;
                    }
                    else
                    {
                        const double minCooldownSec = (sNativeRtxBudgetHysteresis.recentFlapCount == 0u)
                            ? 12.0
                            : std::min(60.0, 15.0 * static_cast<double>(
                                  1u << std::min<U32>(sNativeRtxBudgetHysteresis.recentFlapCount, 2u)));
                        const double elapsedSec =
                            std::chrono::duration<double>(now - sNativeRtxBudgetHysteresis.suppressedAt).count();
                        const bool cachesRetired =
                            sNativeRtxBudgetHysteresis.cachesRetiredInEpisode.load(std::memory_order_acquire);
                        const UINT64 rebuildAllowance = cachesRetired ? fullRebuildEstimate : curDenoiseBytes;
                        const UINT64 requiredHeadroom = 2ULL * pressure.reserveBytes + rebuildAllowance;
                        const UINT64 pendingBridgeDeferred = firedodoQueryBridgeDeferredReleaseBytes();
                        const bool headroomHealthyNow =
                            (sample.local.headroom() >= requiredHeadroom) &&
                            (pendingBridgeDeferred < (64ULL * 1024ULL * 1024ULL));
                        if (!headroomHealthyNow)
                        {
                            sNativeRtxBudgetHysteresis.healthyHeadroomSince = {};
                        }
                        else if (sNativeRtxBudgetHysteresis.healthyHeadroomSince.time_since_epoch().count() == 0)
                        {
                            sNativeRtxBudgetHysteresis.healthyHeadroomSince = now;
                        }
                        const double sustainedHealthySec =
                            (sNativeRtxBudgetHysteresis.healthyHeadroomSince.time_since_epoch().count() != 0)
                                ? std::chrono::duration<double>(now - sNativeRtxBudgetHysteresis.healthyHeadroomSince).count()
                                : 0.0;
                        constexpr double kMinSustainedHealthyHeadroomSec = 5.0;
                        const bool abundantFocusRestoreNow =
                            inFocusRestoreGrace &&
                            headroomHealthyNow &&
                            (sample.local.headroom() >= requiredHeadroom + (512ULL * 1024ULL * 1024ULL));
                        if (abundantFocusRestoreNow ||
                            (elapsedSec >= minCooldownSec &&
                             headroomHealthyNow &&
                             sustainedHealthySec >= kMinSustainedHealthyHeadroomSec))
                        {
                            sNativeRtxBudgetHysteresis.holdCooldownActive = false;
                            sNativeRtxBudgetHysteresis.healthyHeadroomSince = {};
                            sNativeRtxBudgetHysteresis.reservedVramForResumeBytes.store(0u, std::memory_order_relaxed);
                            sNativeRtxBudgetHysteresis.urgentSlabReclaimRequested.store(false, std::memory_order_relaxed);
                            if (cachesRetired)
                            {
                                sNativeRtxBudgetHysteresis.resumeWarmupFramesRemaining.store(
                                    4u, std::memory_order_release);
                            }
                            mNativeRtxBudgetSuppressed = false;
                        }
                        else
                        {
                            sNativeRtxBudgetHysteresis.holdCooldownActive = true;
                            mNativeRtxBudgetSuppressed = true;
                            effectiveReason = headroomHealthyNow ? "cooldown-sustained-headroom" : "cooldown-hysteresis";
                        }
                    }
                }
                else
                {
                    sNativeRtxBudgetHysteresis.prePauseSlabReclaimFrames = 0u;
                    sNativeRtxBudgetHysteresis.healthyHeadroomSince = {};
                    if (!inUserEnableGrace || liveDxrTotalNow >= (512ULL * 1024ULL * 1024ULL))
                    {
                        sNativeRtxBudgetHysteresis.reservedVramForResumeBytes.store(0u, std::memory_order_relaxed);
                    }
                    sNativeRtxBudgetHysteresis.holdCooldownActive = false;
                    mNativeRtxBudgetSuppressed = false;
                }
            }
            // Wildfire R158 + R159f: Two-stage VRAM guard with sustained hysteresis — shed Path Tracing
            // (ReSTIR DI + RadCache) down to RT-only (Tier 1 Hybrid) only when local VRAM headroom is
            // genuinely tight (never on transient >800 MB headroom ticks), and hold a 15s cooldown once
            // latched so Auto mode never flaps tier=2 <-> tier=1 every few seconds with 60-110ms alloc stalls.
            static std::chrono::steady_clock::time_point sPtSoftPressureLatchedAt{};
            const auto ptSoftNowClock = std::chrono::steady_clock::now();
            const bool ptSoftWasLatched = sNativePtVramSoftPressureFlag.load(std::memory_order_relaxed);
            const UINT64 ptSoftEnterHeadroomBytes =
                pressure.reserveBytes + (256ULL * 1024ULL * 1024ULL);
            const UINT64 ptSoftReleaseHeadroomBytes =
                std::max<UINT64>(2ULL * pressure.reserveBytes, pressure.reserveBytes + (512ULL * 1024ULL * 1024ULL));
            const bool ptSoftNow =
                !probeControlled &&
                pressure.valid &&
                (mNativeRtxBudgetSuppressed ||
                 pressure.active ||
                 (pressure.nearSamples >= 3u && sample.local.headroom() < ptSoftEnterHeadroomBytes));
            const double ptSoftElapsedSec = (sPtSoftPressureLatchedAt.time_since_epoch().count() != 0)
                ? std::chrono::duration<double>(ptSoftNowClock - sPtSoftPressureLatchedAt).count()
                : 100.0;
            const bool ptSoftHealthyRelease =
                !probeControlled &&
                pressure.valid &&
                !mNativeRtxBudgetSuppressed &&
                !pressure.active &&
                pressure.nearSamples == 0u &&
                (ptSoftElapsedSec >= 15.0) &&
                (sample.local.headroom() >= ptSoftReleaseHeadroomBytes);
            if (ptSoftNow)
            {
                if (!ptSoftWasLatched)
                {
                    sPtSoftPressureLatchedAt = ptSoftNowClock;
                }
                sNativePtVramSoftPressureFlag.store(true, std::memory_order_relaxed);
            }
            else if (ptSoftHealthyRelease || probeControlled || !pressure.valid)
            {
                sNativePtVramSoftPressureFlag.store(false, std::memory_order_relaxed);
            }
        }
        if (!probeControlled && mNativeRtxBudgetSuppressed && nativeDxrRequested)
        {
            ++sNativeRtxBudgetHysteresis.suppressedFrames;
            const U32 retireGraceFrames =
                (sample.local.known && sample.local.excess() >= (512ULL * 1024ULL * 1024ULL))
                    ? 12u
                    : 90u;
            foregroundAllowCacheRetire =
                sNativeRtxBudgetHysteresis.cachesRetiredInEpisode.load(std::memory_order_acquire) ||
                (sNativeRtxBudgetHysteresis.suppressedFrames >= retireGraceFrames);
        }
        if (wasSuppressed != mNativeRtxBudgetSuppressed)
        {
            LL_INFOS("Firedodo") << "[D3D12NativeRtxBudget] suppressed=" << mNativeRtxBudgetSuppressed
                << " epoch=" << sample.backendEpoch << " serial=" << sample.serial
                << " reason=" << effectiveReason << " testInput=" << testInput << LL_ENDL;
        }
        if (budgetProbe)
        {
            budgetProbe->evaluated = true;
            budgetProbe->testInput = testInput;
            budgetProbe->effective = sample;
            budgetProbe->pressure = pressure;
        }
        }
    }
    if (!nativeDxrRequested)
    {
        sNativeRtxBudgetHysteresis.backgroundFocusVramPaused = false;
        sNativeRtxBudgetHysteresis.backgroundFocusVramPauseHoldUntil = {};
    }
    const auto suppressionPolicy = firedodo_gpu::evaluateDxrBudgetSuppressionPolicy(
        nativeDxrRequested,
        mNativeRtxBudgetSuppressed,
        sNativeRtxBudgetHysteresis.backgroundFocusVramPaused,
        probeControlled,
        foregroundAllowCacheRetire);
    // Publish cache-retire permission BEFORE the release store to sNativeRtxBudgetSuppressedFlag
    // so concurrent worker threads acquiring the suppression flag can never observe a stale
    // allowRetire=true during background-only focus pause or Frame 1 of foreground suppression.
    sAllowDxrCacheRetireWhileSuppressed.store(
        suppressionPolicy.allowCacheRetireWhileSuppressed, std::memory_order_relaxed);
    const bool effectiveDxrBudgetSuppressed = suppressionPolicy.effectiveSuppressed;
    sNativeRtxBudgetSuppressedFlag.store(effectiveDxrBudgetSuppressed, std::memory_order_release);
    const bool runNativeDXR =
        nativeDxrRequested && !mNativeRtxBudgetSuppressed && !sNativeRtxBudgetHysteresis.backgroundFocusVramPaused;
    const bool runNativeDLSSRR = runNativeDXR && isDLSSRREnabled();
    if (budgetProbe)
    {
        budgetProbe->nativeDxrAdmitted = runNativeDXR;
        budgetProbe->nativeRrAdmitted = runNativeDLSSRR;
        budgetProbe->suppressed = effectiveDxrBudgetSuppressed;
    }
    FiredodoRenderSettingsSnapshot settingsSnap = firedodoCaptureRenderSettingsSnapshotMainThread();
    // A film is only even if every picture waits for the screen.
    settingsSnap.renderVSyncEnable = settingsSnap.renderVSyncEnable || WildfireFilm::pace() > 0.;
    FiredodoCameraAndWindowSnapshot camWinSnap{};
    camWinSnap.waitForNextPicture = WildfireFilm::pace() > 0.;
    if (LLViewerCamera* const cam = LLViewerCamera::getInstance())
    {
        const LLVector3 pos = cam->getOrigin();
        const LLVector3 fwd = cam->getAtAxis();
        camWinSnap.cameraPosition = {pos.mV[0], pos.mV[1], pos.mV[2]};
        camWinSnap.cameraForward = {fwd.mV[0], fwd.mV[1], fwd.mV[2]};
        camWinSnap.nearClip = cam->getNear();
        camWinSnap.farClip = cam->getFar();
        camWinSnap.fieldOfViewRad = cam->getView();
        const LLMatrix4& curVp = cam->getCurrentViewProjMatrix();
        const LLMatrix4& prevVp = cam->getPrevViewProjMatrix();
        std::memcpy(camWinSnap.currentViewProj.data(), &curVp.mMatrix[0][0], sizeof(camWinSnap.currentViewProj));
        std::memcpy(camWinSnap.previousViewProj.data(), &prevVp.mMatrix[0][0], sizeof(camWinSnap.previousViewProj));
        const LLVector2 jit = cam->getCurrentJitter();
        camWinSnap.cameraJitter = {jit.mV[0], jit.mV[1]};
        camWinSnap.zoomFactor = cam->getZoomFactor();
        camWinSnap.hasCamera = true;
    }
    camWinSnap.hwnd = mainHwnd ? mainHwnd : gViewerWindow->getPlatformWindow();
    camWinSnap.width = mSwapChainWidth;
    camWinSnap.height = mSwapChainHeight;
    {
        LLWindow* const curWin = gViewerWindow->getWindow();
        camWinSnap.minimized = (curWin != nullptr && curWin->getMinimized());
        camWinSnap.windowVisible = (curWin != nullptr && curWin->getVisible());
    }

    camWinSnap.startupStarted = worldStarted;
    camWinSnap.worldStarted = worldStarted;
    camWinSnap.isFullCutoverActive = isFullCutoverActive;
    camWinSnap.showProgress = gViewerWindow->getShowProgress();
    camWinSnap.hasSavedFinalSnapshot =
        (LLAppViewer::instance() != nullptr) && LLAppViewer::instance()->hasSavedFinalSnapshot();
    camWinSnap.disconnected = gDisconnected;
    camWinSnap.snapshot = gSnapshot;
    camWinSnap.cubeSnapshot = gCubeSnapshot;
    camWinSnap.reflectionRender = LLPipeline::sReflectionRender;
    camWinSnap.shadowRender = LLPipeline::sShadowRender;
    camWinSnap.impostorRender = LLPipeline::sImpostorRender;
    camWinSnap.renderingHUDs = LLPipeline::sRenderingHUDs;
    camWinSnap.headlessClient = gHeadlessClient;
    camWinSnap.curCameraId = static_cast<std::uint32_t>(LLViewerCamera::sCurCameraID);

    camWinSnap.viewerFrame = static_cast<std::uint64_t>(LLFrameTimer::getFrameCount());
    camWinSnap.elapsedSeconds = static_cast<double>(LLFrameTimer::getElapsedSeconds());

    if (worldStarted && isFullCutoverActive && runNativeFrameGenRequested && mReflexMode <= 0 &&
        !camWinSnap.cubeSnapshot && !camWinSnap.snapshot && !camWinSnap.reflectionRender &&
        !camWinSnap.shadowRender && !camWinSnap.impostorRender &&
        (firedodo_streamline::isLiveFrameGenSupported() ||
         (firedodo_sl::sRuntime.initialized &&
          firedodo_sl::sRuntime.interposerHooksActive &&
          firedodo_sl::sRuntime.dlssGSupported &&
          firedodo_sl::sRuntime.slDLSSGSetOptions != nullptr)))
    {
        // R78 (B15): Force effective Reflex mode for Frame Generation without overwriting saved RenderNVIDIAReflex.
        setReflexMode(1, false);
    }

    camWinSnap.reflexActive = mReflexActive;
    camWinSnap.reflexMode = mReflexMode;
    camWinSnap.reflexBackendStreamline = (sReflexPacer.backend == ReflexBackendKind::Streamline);

    camWinSnap.nativeDxrRequested = nativeDxrRequested;
    // Already while the user signs in, so that the world does not have to wait for it.
    camWinSnap.makeDxrPipelines = isFullCutoverActive && mDXRSupported && mD3D12Device5 != nullptr &&
        firedodo_d3d12_cutover::firedodoRayTracingAwaited() && gSavedSettings.getBOOL("RenderDirectXRaytracing");
    camWinSnap.gpuBudgetSuppressed = effectiveDxrBudgetSuppressed;
    camWinSnap.runNativeDxr = runNativeDXR;
    camWinSnap.runNativeDlssRr = runNativeDLSSRR;
    camWinSnap.runNativeFrameGen = runNativeFrameGenRequested;
    camWinSnap.activePilot = firedodo_streamline::frameGenPilotRequestedForTest();
    camWinSnap.deliveryTest = firedodo_streamline::frameGenDeliveryRequestedForTest();

    BridgeDispatchExtra& dispatchExtra =
        sBridgeDispatchExtras[sNextBridgeDispatchSlot.fetch_add(1u, std::memory_order_relaxed) % kBridgeDispatchExtraSlots];
    dispatchExtra.bridge = this;
    dispatchExtra.observer = tNativePresentObserver;
    dispatchExtra.rrGuideProof = tNativeRrGuideProof;
    dispatchExtra.probeControlled = probeControlled;
    dispatchExtra.workerExecuted.store(false, std::memory_order_relaxed);

    // Transfer Streamline frame scope and detached token ownership to the render execution callback.
    camWinSnap.streamlineFrameToken = camWinSnap.reflexBackendStreamline
        ? firedodo_streamline::detachReflexFrameTokenForPresent()
        : nullptr;
    streamlineFrame.active = false;

    const auto dispatchPresentWorker = [](FiredodoRenderFramePacket& pkt) noexcept -> bool {
        auto* const extra = static_cast<BridgeDispatchExtra*>(pkt.bridgeContext);
        FiredodoRenderBridge* const bridge = extra ? extra->bridge : nullptr;
        if (!bridge)
        {
            return false;
        }
        struct ScopedWorkerPresentContext
        {
            const FiredodoRenderFramePacket* prevWorkerPkt = nullptr;
            const FiredodoRenderFramePacket* prevBridgePkt = nullptr;
            FiredodoNativePresentObserver prevObserver{};
            firedodo_rr::NativeGuideProof* prevProof = nullptr;
            explicit ScopedWorkerPresentContext(
                FiredodoRenderFramePacket& activePkt,
                const BridgeDispatchExtra& ex) noexcept
                : prevWorkerPkt(tActiveWorkerPresentPkt)
                , prevBridgePkt(tActiveBridgeRenderPacket)
                , prevObserver(tNativePresentObserver)
                , prevProof(tNativeRrGuideProof)
            {
                tActiveWorkerPresentPkt = &activePkt;
                tActiveBridgeRenderPacket = &activePkt;
                tNativePresentObserver = ex.observer;
                tNativeRrGuideProof = ex.rrGuideProof;
            }
            ~ScopedWorkerPresentContext() noexcept
            {
                tNativeRrGuideProof = prevProof;
                tNativePresentObserver = prevObserver;
                tActiveBridgeRenderPacket = prevBridgePkt;
                tActiveWorkerPresentPkt = prevWorkerPkt;
            }
        } const workerCtx{pkt, *extra};
        return bridge->presentD3D12();
    };

    const auto setupEnd = std::chrono::steady_clock::now();
    static thread_local std::chrono::steady_clock::time_point nextSetupReport{};
    if (worldStarted && setupEnd - setupStart >= std::chrono::milliseconds(50) && setupEnd >= nextSetupReport)
    {
        nextSetupReport = setupEnd + std::chrono::seconds(2);
        LL_WARNS("Firedodo") << "[D3D12PresentSetupSlow] frame=" << camWinSnap.viewerFrame
            << " setupMs=" << std::chrono::duration<double, std::milli>(setupEnd - setupStart).count() << LL_ENDL;
    }
    const bool dispatched = firedodoDispatchRenderFrameViaRenderThread(
        settingsSnap,
        camWinSnap,
        &dispatchExtra,
        dispatchPresentWorker);
    if (!dispatched &&
        !dispatchExtra.workerExecuted.load(std::memory_order_acquire) &&
        camWinSnap.reflexBackendStreamline &&
        camWinSnap.streamlineFrameToken != nullptr)
    {
        WorkerStreamlineFrameScope cleanupScope{true, camWinSnap.streamlineFrameToken};
    }
    return dispatched;
}

// ============================================================================
// <FS:Firedodo> Retired VRS Stubs (Zero-Allocation / ABI-Preserving)
// ============================================================================

bool FiredodoRenderBridge::isVRSEnabled() const
{
    return false;
}

void FiredodoRenderBridge::setVRSEnabled(bool enabled)
{
    if (gSavedSettings.controlExists("RenderVariableRateShading"))
    {
        gSavedSettings.setBOOL("RenderVariableRateShading", enabled);
    }
    mVRSActive = false;
}

bool FiredodoRenderBridge::initVRS()
{
    mVRSSupported = false;
    mVRSTier = 0;
    mVRSActive = false;
    return false;
}

void FiredodoRenderBridge::shutdownVRS()
{
    releaseVRSResources();
    mVRSActive = false;
}

bool FiredodoRenderBridge::allocateVRSResources(U32 renderWidth, U32 renderHeight)
{
    (void)renderWidth;
    (void)renderHeight;
    return false;
}

void FiredodoRenderBridge::releaseVRSResources()
{
    if (auto* owner = static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge))
    {
        owner->setHardwareVrsState(nullptr, 0u, 0u, mVRSTileSize, false);
    }
    if (mVRSUploadBuffer || mVRSImageD3D12)
    {
        if (!waitBridgeD3D12QueueForRelease(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "vrs-resource-release"))
        {
            return;
        }
    }
    if (mVRSUploadBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mVRSUploadBuffer)->Release();
        mVRSUploadBuffer = nullptr;
    }
    if (mVRSImageD3D12)
    {
        reinterpret_cast<ID3D12Resource*>(mVRSImageD3D12)->Release();
        mVRSImageD3D12 = nullptr;
    }
    mVRSImageWidth = 0;
    mVRSImageHeight = 0;
    mVRSImageState = 0;
}

bool FiredodoRenderBridge::updateShadingRateMap(const Firedodo3DGuidancePack& pack)
{
    (void)pack;
    mVRSActive = false;
    return false;
}

// ============================================================================
// <FS:Firedodo> Retired RTXDI / RTX VSR / Mesh Shaders Stubs (ABI-Preserving)
// ============================================================================

bool FiredodoRenderBridge::isRTXDIEnabled() const
{
    return false;
}

void FiredodoRenderBridge::setRTXDIEnabled(bool enabled)
{
    (void)enabled;
    mRTXDIActive = false;
}

bool FiredodoRenderBridge::initRTXDI()
{
    mRTXDISupported = false;
    mRTXDIInitialized = false;
    mRTXDIActive = false;
    return false;
}

void FiredodoRenderBridge::releaseRTXDIResources()
{
    if (mRTXDILightingSharedD3D12 ||
        mRTXDIReservoirBuffer || mRTXDILightBuffer || mRTXDILightUploadBuffer)
    {
        if (!waitBridgeD3D12QueueForRelease(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "rtxdi-resource-release"))
        {
            return;
        }
    }

    destroySharedD3D12GLTexture(mRTXDILightingSharedD3D12, mRTXDILightingGL, mRTXDILightingGLHandle);

    if (mRTXDIReservoirBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mRTXDIReservoirBuffer)->Release();
        mRTXDIReservoirBuffer = nullptr;
    }

    if (mRTXDILightBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mRTXDILightBuffer)->Release();
        mRTXDILightBuffer = nullptr;
    }

    if (mRTXDILightUploadBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mRTXDILightUploadBuffer)->Release();
        mRTXDILightUploadBuffer = nullptr;
    }

    mRTXDILightCount = 0;
    mRTXDIWidth = 0;
    mRTXDIHeight = 0;
}

void FiredodoRenderBridge::shutdownRTXDI()
{
    releaseRTXDIResources();
    mRTXDIInitialized = false;
    mRTXDIActive = false;
}

bool FiredodoRenderBridge::allocateRTXDIResources(U32 w, U32 h)
{
    (void)w;
    (void)h;
    return false;
}

bool FiredodoRenderBridge::updateRTXDILights(const std::vector<FiredodoRTXDILight>& lights)
{
    (void)lights;
    mRTXDILightCount = 0;
    return false;
}

bool FiredodoRenderBridge::dispatchRTXDI(const Firedodo3DGuidancePack& pack)
{
    (void)pack;
    mRTXDIActive = false;
    return false;
}

bool FiredodoRenderBridge::isRTXVSREnabled() const
{
    return false;
}

void FiredodoRenderBridge::setRTXVSREnabled(bool enabled)
{
    if (gSavedSettings.controlExists("RenderRTXVideoSuperResolution"))
    {
        gSavedSettings.setBOOL("RenderRTXVideoSuperResolution", enabled);
    }
    mRTXVSRActive = false;
}

U32 FiredodoRenderBridge::getRTXVSRQuality() const
{
    if (gSavedSettings.controlExists("RenderRTXVSRQuality"))
    {
        U32 q = gSavedSettings.getU32("RenderRTXVSRQuality");
        if (q < 1) q = 1;
        if (q > 4) q = 4;
        return q;
    }
    return 2;
}

void FiredodoRenderBridge::setRTXVSRQuality(U32 quality)
{
    if (quality < 1) quality = 1;
    if (quality > 4) quality = 4;
    if (gSavedSettings.controlExists("RenderRTXVSRQuality"))
    {
        gSavedSettings.setU32("RenderRTXVSRQuality", quality);
    }
}

bool FiredodoRenderBridge::initRTXVSR()
{
    mRTXVSRSupported = false;
    mRTXVSRInitialized = false;
    mRTXVSRActive = false;
    return false;
}

void FiredodoRenderBridge::shutdownRTXVSR()
{
    releaseVSRResources();
    mRTXVSRInitialized = false;
    mRTXVSRActive = false;
}

void FiredodoRenderBridge::releaseVSRResources()
{
    if (mVSRScratchBuffer)
    {
        delete[] reinterpret_cast<U8*>(mVSRScratchBuffer);
        mVSRScratchBuffer = nullptr;
    }
    mVSRBufferWidth = 0;
    mVSRBufferHeight = 0;
}

bool FiredodoRenderBridge::allocateVSRResources(U32 width, U32 height)
{
    (void)width;
    (void)height;
    return false;
}

bool FiredodoRenderBridge::processVideoSuperResolution(U8* pPixels, S32 width, S32 height, S32 components)
{
    (void)pPixels;
    (void)width;
    (void)height;
    (void)components;
    mRTXVSRActive = false;
    return false;
}

bool FiredodoRenderBridge::isMeshShaderEnabled() const
{
    return false;
}

void FiredodoRenderBridge::setMeshShaderEnabled(bool enabled)
{
    if (gSavedSettings.controlExists("RenderMeshShaders"))
    {
        gSavedSettings.setBOOL("RenderMeshShaders", enabled);
    }
    mMeshShaderActive = false;
}

bool FiredodoRenderBridge::initMeshShaders()
{
    mMeshShaderSupported = false;
    mMeshShaderTier = 0;
    mMeshShaderInitialized = false;
    mMeshShaderActive = false;
    return false;
}

void FiredodoRenderBridge::shutdownMeshShaders()
{
    if (mMeshletCullOutputBuffer || mMeshletBuffer)
    {
        if (!waitBridgeD3D12QueueForRelease(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "mesh-shader-resource-release"))
        {
            mMeshShaderActive = false;
            return;
        }
    }
    if (mMeshletCullOutputBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mMeshletCullOutputBuffer)->Release();
        mMeshletCullOutputBuffer = nullptr;
    }
    if (mMeshletBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mMeshletBuffer)->Release();
        mMeshletBuffer = nullptr;
    }

    mMeshShaderInitialized = false;
    mMeshShaderActive = false;
}

bool FiredodoRenderBridge::processMeshletCulling(U32 meshletCount, U32& outVisibleMeshlets)
{
    outVisibleMeshlets = meshletCount;
    mMeshShaderActive = false;
    return false;
}

bool FiredodoRenderBridge::dispatchRayTracingForSnapshot(
    const float camPos[3],
    const float camFwd[3],
    void** outReflectionTex) noexcept
{
    if (outReflectionTex)
    {
        *outReflectionTex = nullptr;
    }
    if (gCubeSnapshot)
    {
        return false;
    }
    sLastDxrShadowHitDistRes.store(nullptr, std::memory_order_relaxed);
    if (!isDXREnabled() || firedodoIsNativeRtxBudgetSuppressed())
    {
        sPrevFrameDxrShadowMaskRes.store(nullptr, std::memory_order_release);
        return false;
    }
    ScopedRtxPresentFrameAllocator rtxFrameAllocGuard;
    Firedodo3DGuidancePack pack{};
    if (camPos)
    {
        pack.mCameraPosition = LLVector3(camPos[0], camPos[1], camPos[2]);
    }
    if (camFwd)
    {
        pack.mCameraForward = LLVector3(camFwd[0], camFwd[1], camFwd[2]);
    }
    pack.mAllowSnapshotDispatch = true;
    const bool traceDxrSunShadow =
        gSavedSettings.controlExists("RenderDXRTraceShadowMask") &&
        static_cast<bool>(gSavedSettings.getBOOL("RenderDXRTraceShadowMask"));
    if (dispatchRayTracing(pack))
    {
        if (outReflectionTex)
        {
            *outReflectionTex = mRTReflectionSharedD3D12;
        }
        ID3D12Resource* const shRes = reinterpret_cast<ID3D12Resource*>(mRTShadowSharedD3D12);
        sLastDxrShadowHitDistRes.store(shRes, std::memory_order_release);
        sPrevFrameDxrShadowMaskRes.store(traceDxrSunShadow ? shRes : nullptr, std::memory_order_release);
        return true;
    }
    sPrevFrameDxrShadowMaskRes.store(nullptr, std::memory_order_release);
    return false;
}

bool FiredodoRenderBridge::dispatchMeshShaders(const Firedodo3DGuidancePack& pack)
{
    (void)pack;
    mMeshShaderActive = false;
    return false;
}
// </FS:Firedodo>
