// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "llviewerprecompiledheaders.h"
#include "firedodo_fsr3_runtime.h"

#if defined(LL_WINDOWS) || defined(_WIN32)
#include "llwin32headers.h"
#pragma warning(push)
#pragma warning(disable : 4369)
#include <d3d12.h>
#include <dxgi1_5.h>

#include "api/include/ffx_api_loader.h"
#include "api/include/dx12/ffx_api_dx12.h"
#include "upscalers/include/ffx_upscale.h"
#include "framegeneration/include/ffx_framegeneration.h"
#include "framegeneration/include/dx12/ffx_api_framegeneration_dx12.h"
#if defined(__has_include) && __has_include("denoisers/include/ffx_denoiser.h")
#include "denoisers/include/ffx_denoiser.h"
#define FIREDODO_HAS_FFX_DENOISER_SDK 1
#else
#define FIREDODO_HAS_FFX_DENOISER_SDK 0
#endif
#pragma warning(pop)

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace firedodo_fsr3
{
namespace
{
struct RuntimeState
{
    std::mutex mutex;
    HMODULE loaderModule = nullptr;
    ffxFunctions ffx{};
    bool initAttempted = false;
    bool loaderReady = false;
    bool upscalerAvailable = false;
    bool frameGenAvailable = false;
    bool rayRegenProbed = false;
    bool rayRegenRuntimePresent = false;
    bool rayRegenAvailable = false;
    uint32_t gpuVendorId = 0u;

    std::string upscalerVersionStr;
    std::string frameGenVersionStr;
    std::string rayRegenVersionStr;
    std::string rayRegenStatusStr = "uninitialized";

    // Upscaler context state
    ffxContext upscaleCtx = nullptr;
    ID3D12Device* upscaleDevice = nullptr;
    std::uint32_t upscaleMaxRenderW = 0u;
    std::uint32_t upscaleMaxRenderH = 0u;
    std::uint32_t upscaleMaxOutputW = 0u;
    std::uint32_t upscaleMaxOutputH = 0u;
    bool upscaleReverseZ = true;
    bool upscaleAutoExposure = true;
    bool upscaleInitFailed = false;
    std::atomic<bool> upscalerEvaluatedRecently{false};
    std::atomic<std::uint64_t> upscaleGpuMemBytes{0u};

    // Frame Generation context & swapchain state
    ffxContext fgSwapChainCtx = nullptr;
    ffxContext fgCtx = nullptr;
    ID3D12Device* fgDevice = nullptr;
    IDXGISwapChain4* fgWrappedSwapChain = nullptr;
    std::uint32_t fgDisplayW = 0u;
    std::uint32_t fgDisplayH = 0u;
    std::uint32_t fgMaxRenderW = 0u;
    std::uint32_t fgMaxRenderH = 0u;
    DXGI_FORMAT fgBackBufferFmt = DXGI_FORMAT_UNKNOWN;
    std::uint32_t fgHudlessFmt = 0u;
    bool fgCreatedHdr = false;
    bool fgReverseZ = true;
    bool fgInitFailed = false;
    std::atomic<std::uint32_t> fgTransferFunc{0u}; // FfxApiBackbufferTransferFunction
    std::atomic<float> fgMinLuminanceNits{0.0f};
    std::atomic<float> fgMaxLuminanceNits{1000.0f};
    std::atomic<bool> fgResetNext{false};
    std::atomic<bool> fgFirstGeneratedLogged{false};
    std::uint64_t fgFrameId = 0u;
    std::atomic<bool> fgActive{false};
    std::atomic<bool> fgSwapChainWrapped{false};
    std::atomic<ID3D12Resource*> fgLastDirectUiRes{nullptr};
    std::atomic<std::uint64_t> fgGeneratedFrames{0u};
    std::atomic<std::uint64_t> fgGpuMemBytes{0u};
};

RuntimeState sState;

void ffxLogCallback(uint32_t type, const wchar_t* message)
{
    if (!message || message[0] == L'\0')
    {
        return;
    }
    char utf8[512] = {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, message, -1, utf8, static_cast<int>(sizeof(utf8) - 1u), nullptr, nullptr);
    if (n <= 0)
    {
        return;
    }
    if (type == FFX_API_MESSAGE_TYPE_ERROR || type == FFX_API_MESSAGE_TYPE_WARNING)
    {
        LL_WARNS("Firedodo") << "[FSR3] " << utf8 << LL_ENDL;
    }
    else
    {
        LL_DEBUGS("Firedodo") << "[FSR3] " << utf8 << LL_ENDL;
    }
}

void normalizeVec3OrFallback(const float in[3], float out[3], float fbX, float fbY, float fbZ) noexcept
{
    const float x = std::isfinite(in[0]) ? in[0] : 0.0f;
    const float y = std::isfinite(in[1]) ? in[1] : 0.0f;
    const float z = std::isfinite(in[2]) ? in[2] : 0.0f;
    const float lenSq = x * x + y * y + z * z;
    if (lenSq > 1e-8f && std::isfinite(lenSq))
    {
        const float invLen = 1.0f / std::sqrt(lenSq);
        out[0] = x * invLen;
        out[1] = y * invLen;
        out[2] = z * invLen;
    }
    else
    {
        out[0] = fbX;
        out[1] = fbY;
        out[2] = fbZ;
    }
}

void registerSwapChainUiResourceLocked(ID3D12Resource* uiRes) noexcept
{
    if (sState.fgSwapChainCtx && sState.ffx.Configure)
    {
        ffxConfigureDescFrameGenerationSwapChainRegisterUiResourceDX12 uiCfg{};
        uiCfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_REGISTERUIRESOURCE_DX12;
        if (uiRes)
        {
            uiCfg.uiResource = ffxApiGetResourceDX12(uiRes, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
            uiCfg.flags = FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_USE_PREMUL_ALPHA |
                          FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_ENABLE_INTERNAL_UI_DOUBLE_BUFFERING;
        }
        else
        {
            uiCfg.uiResource = {};
            uiCfg.flags = 0u;
        }
        (void)sState.ffx.Configure(&sState.fgSwapChainCtx, &uiCfg.header);
    }
}

void registerEmptySwapChainUiLocked() noexcept
{
    registerSwapChainUiResourceLocked(nullptr);
}

std::wstring queryExecutableDirectoryW()
{
    wchar_t exePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(_countof(exePath)));
    if (len == 0u || len >= _countof(exePath))
    {
        return {};
    }
    std::wstring path(exePath, len);
    const size_t sep = path.find_last_of(L"\\/");
    if (sep == std::wstring::npos)
    {
        return {};
    }
    return path.substr(0u, sep);
}

bool detectRayRegenRuntimeDll(const std::wstring& exeDir) noexcept
{
    if (!exeDir.empty())
    {
        const std::wstring localDll = exeDir + L"\\amd_fidelityfx_denoiser_dx12.dll";
        const DWORD attrs = GetFileAttributesW(localDll.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0u)
        {
            return true;
        }
    }
    wchar_t found[MAX_PATH] = {};
    const DWORD len = SearchPathW(nullptr, L"amd_fidelityfx_denoiser_dx12.dll", nullptr, static_cast<DWORD>(_countof(found)), found, nullptr);
    return len > 0u && len < _countof(found);
}

uint32_t queryAdapterVendorId(ID3D12Device* device) noexcept
{
    if (!device)
    {
        return 0u;
    }
    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory))) || !factory)
    {
        return 0u;
    }
    uint32_t vendorId = 0u;
    IDXGIAdapter1* adapter = nullptr;
    if (SUCCEEDED(factory->EnumAdapterByLuid(device->GetAdapterLuid(), __uuidof(IDXGIAdapter1), reinterpret_cast<void**>(&adapter))) && adapter)
    {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)))
        {
            vendorId = static_cast<uint32_t>(desc.VendorId);
        }
        adapter->Release();
    }
    factory->Release();
    return vendorId;
}

bool queryTopProviderVersionLocked(ID3D12Device* device, uint64_t createDescType, std::string& outName)
{
    outName.clear();
    if (!sState.loaderReady || !sState.ffx.Query || !device)
    {
        return false;
    }

    uint64_t count = 0u;
    ffxQueryDescGetVersions qCount{};
    qCount.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    qCount.createDescType = createDescType;
    qCount.device = device;
    qCount.outputCount = &count;
    if (sState.ffx.Query(nullptr, &qCount.header) != FFX_API_RETURN_OK || count == 0u)
    {
        return false;
    }

    std::vector<uint64_t> ids(static_cast<size_t>(count), 0u);
    std::vector<const char*> names(static_cast<size_t>(count), nullptr);
    ffxQueryDescGetVersions qList{};
    qList.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    qList.createDescType = createDescType;
    qList.device = device;
    qList.outputCount = &count;
    qList.versionIds = ids.data();
    qList.versionNames = names.data();
    if (sState.ffx.Query(nullptr, &qList.header) != FFX_API_RETURN_OK || count == 0u)
    {
        return false;
    }

    if (names[0] && names[0][0] != '\0')
    {
        outName = names[0];
    }
    else
    {
        outName = "Auto";
    }
    return true;
}

void pushBarrierIfNeeded(
    std::vector<D3D12_RESOURCE_BARRIER>& barriers,
    ID3D12Resource* res,
    D3D12_RESOURCE_STATES before,
    D3D12_RESOURCE_STATES after)
{
    if (!res || before == after)
    {
        return;
    }
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    barriers.push_back(b);
}

void destroyUpscaleContextLocked()
{
    if (sState.upscaleCtx && sState.ffx.DestroyContext)
    {
        (void)sState.ffx.DestroyContext(&sState.upscaleCtx, nullptr);
    }
    sState.upscaleCtx = nullptr;
    sState.upscaleDevice = nullptr;
    sState.upscaleMaxRenderW = 0u;
    sState.upscaleMaxRenderH = 0u;
    sState.upscaleMaxOutputW = 0u;
    sState.upscaleMaxOutputH = 0u;
    sState.upscaleInitFailed = false;
    sState.upscalerEvaluatedRecently.store(false, std::memory_order_relaxed);
    sState.upscaleGpuMemBytes.store(0u, std::memory_order_relaxed);
}

void destroyFrameGenContextLocked()
{
    if (sState.fgCtx && sState.ffx.DestroyContext)
    {
        (void)sState.ffx.DestroyContext(&sState.fgCtx, nullptr);
    }
    sState.fgCtx = nullptr;
    sState.fgDevice = nullptr;
    sState.fgDisplayW = 0u;
    sState.fgDisplayH = 0u;
    sState.fgMaxRenderW = 0u;
    sState.fgMaxRenderH = 0u;
    sState.fgBackBufferFmt = DXGI_FORMAT_UNKNOWN;
    sState.fgHudlessFmt = 0u;
    sState.fgCreatedHdr = false;
    sState.fgInitFailed = false;
    sState.fgFirstGeneratedLogged.store(false, std::memory_order_relaxed);
    sState.fgActive.store(false, std::memory_order_relaxed);
    sState.fgGpuMemBytes.store(0u, std::memory_order_relaxed);
}

ffxReturnCode_t fsr3FrameGenDispatchCallback(ffxDispatchDescFrameGeneration* params, void* pUserCtx)
{
    auto* st = static_cast<RuntimeState*>(pUserCtx);
    if (!st || !params || !st->fgCtx || !st->ffx.Dispatch)
    {
        return FFX_API_RETURN_ERROR_PARAMETER;
    }

    params->backbufferTransferFunction = st->fgTransferFunc.load(std::memory_order_relaxed);
    params->minMaxLuminance[0] = st->fgMinLuminanceNits.load(std::memory_order_relaxed);
    params->minMaxLuminance[1] = std::max(st->fgMaxLuminanceNits.load(std::memory_order_relaxed), 100.0f);
    params->reset = st->fgResetNext.exchange(false, std::memory_order_acq_rel);

    const ffxReturnCode_t rc = st->ffx.Dispatch(&st->fgCtx, &params->header);
    if (rc == FFX_API_RETURN_OK && params->numGeneratedFrames > 0u)
    {
        st->fgGeneratedFrames.fetch_add(params->numGeneratedFrames, std::memory_order_relaxed);
        if (!st->fgFirstGeneratedLogged.exchange(true, std::memory_order_relaxed))
        {
            LL_INFOS("Firedodo") << "[FSR3] Frame Generation active: first interpolated frame generated (provider="
                                 << st->frameGenVersionStr << ", numGenerated=" << params->numGeneratedFrames << ")." << LL_ENDL;
        }
    }
    else if (rc != FFX_API_RETURN_OK)
    {
        LL_WARNS_ONCE("Firedodo") << "[FSR3] ffxDispatch(FrameGeneration) callback failed: rc=" << rc << LL_ENDL;
    }
    return rc;
}

} // namespace

bool initialize(ID3D12Device* device) noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (sState.loaderReady && (sState.upscalerAvailable || sState.frameGenAvailable))
    {
        return true;
    }
    if (!sState.loaderReady && !sState.initAttempted)
    {
        sState.initAttempted = true;
        const std::wstring exeDir = queryExecutableDirectoryW();
        if (!exeDir.empty())
        {
            const std::wstring loaderPath = exeDir + L"\\amd_fidelityfx_loader_dx12.dll";
            const DWORD attrs = GetFileAttributesW(loaderPath.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0u)
            {
                sState.loaderModule = LoadLibraryExW(
                    loaderPath.c_str(),
                    nullptr,
                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (sState.loaderModule)
                {
                    ffxLoadFunctions(&sState.ffx, sState.loaderModule);
                    if (sState.ffx.CreateContext &&
                        sState.ffx.DestroyContext &&
                        sState.ffx.Configure &&
                        sState.ffx.Query &&
                        sState.ffx.Dispatch)
                    {
                        sState.loaderReady = true;
                        const uint64_t kDebugEffects[] = {
                            FFX_API_EFFECT_ID_FRAMEGENERATION,
                            FFX_API_EFFECT_ID_FRAMEGENERATIONSWAPCHAIN,
#ifdef FFX_API_EFFECT_ID_DENOISER
                            FFX_API_EFFECT_ID_DENOISER,
#endif
                        };
                        for (uint64_t eff : kDebugEffects)
                        {
                            ffxConfigureDescGlobalDebug dbg{};
                            dbg.header.type = FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG;
                            dbg.effectId = eff;
                            dbg.fpMessage = &ffxLogCallback;
                            dbg.debugLevel = FFX_API_CONFIGURE_GLOBALDEBUG_LEVEL_WARNINGS;
                            (void)sState.ffx.Configure(nullptr, &dbg.header);
                        }
                    }
                    else
                    {
                        LL_WARNS("Firedodo") << "[FSR3] amd_fidelityfx_loader_dx12.dll loaded but missing FFX API exports." << LL_ENDL;
                        FreeLibrary(sState.loaderModule);
                        sState.loaderModule = nullptr;
                        sState.ffx = {};
                    }
                }
                else
                {
                    LL_WARNS("Firedodo") << "[FSR3] Failed to load amd_fidelityfx_loader_dx12.dll (err="
                                         << GetLastError() << ")." << LL_ENDL;
                }
            }
            else
            {
                LL_INFOS("Firedodo") << "[FSR3] amd_fidelityfx_loader_dx12.dll not present alongside executable; FSR 3.1 disabled." << LL_ENDL;
            }
        }
    }

    if (!sState.loaderReady || !device)
    {
        return sState.loaderReady;
    }

    if (!sState.upscalerAvailable)
    {
        sState.upscalerAvailable = queryTopProviderVersionLocked(
            device, FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, sState.upscalerVersionStr);
    }
    if (!sState.frameGenAvailable)
    {
        sState.frameGenAvailable = queryTopProviderVersionLocked(
            device, FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, sState.frameGenVersionStr);
    }

    if (!sState.rayRegenProbed)
    {
        sState.rayRegenProbed = true;
        sState.gpuVendorId = queryAdapterVendorId(device);
        const std::wstring exeDir = queryExecutableDirectoryW();
        sState.rayRegenRuntimePresent = detectRayRegenRuntimeDll(exeDir);
#if FIREDODO_HAS_FFX_DENOISER_SDK && defined(FFX_API_CREATE_CONTEXT_DESC_TYPE_DENOISER)
        sState.rayRegenAvailable = queryTopProviderVersionLocked(
            device, FFX_API_CREATE_CONTEXT_DESC_TYPE_DENOISER, sState.rayRegenVersionStr);
        sState.rayRegenStatusStr = sState.rayRegenAvailable
            ? "provider_detected_dispatch_pending_sdk_binding"
            : "provider_unavailable_fallback_reblur";
#else
        sState.rayRegenAvailable = false;
        sState.rayRegenVersionStr.clear();
        sState.rayRegenStatusStr = sState.rayRegenRuntimePresent
            ? "sdk_header_missing_dll_present_fallback_reblur"
            : "sdk_and_dll_missing_fallback_reblur";
#endif
        LL_INFOS("Firedodo") << "[FSR] RayRegen: vendor=0x" << std::hex << sState.gpuVendorId << std::dec
                             << " header=" << FIREDODO_HAS_FFX_DENOISER_SDK
                             << " dll=" << (sState.rayRegenRuntimePresent ? 1 : 0)
                             << " available=" << (sState.rayRegenAvailable ? 1 : 0)
                             << " provider=" << (sState.rayRegenVersionStr.empty() ? "none" : sState.rayRegenVersionStr)
                             << " status=" << sState.rayRegenStatusStr
                             << " fallback=ReBLUR" << LL_ENDL;
    }

    LL_INFOS("Firedodo") << "[FSR3] AMD FidelityFX Runtime initialized: upscaler="
                         << (sState.upscalerAvailable ? sState.upscalerVersionStr : "unavailable")
                         << ", frameGen="
                         << (sState.frameGenAvailable ? sState.frameGenVersionStr : "unavailable")
                         << LL_ENDL;
    return sState.upscalerAvailable || sState.frameGenAvailable;
}

void shutdown() noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (sState.fgSwapChainCtx && sState.ffx.Dispatch)
    {
        ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 waitDesc{};
        waitDesc.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12;
        (void)sState.ffx.Dispatch(&sState.fgSwapChainCtx, &waitDesc.header);
    }
    destroyFrameGenContextLocked();
    if (sState.fgSwapChainCtx && sState.ffx.DestroyContext)
    {
        (void)sState.ffx.DestroyContext(&sState.fgSwapChainCtx, nullptr);
    }
    sState.fgSwapChainCtx = nullptr;
    sState.fgWrappedSwapChain = nullptr;
    sState.fgSwapChainWrapped.store(false, std::memory_order_relaxed);

    destroyUpscaleContextLocked();

    if (sState.loaderModule)
    {
        FreeLibrary(sState.loaderModule);
        sState.loaderModule = nullptr;
    }
    sState.ffx = {};
    sState.loaderReady = false;
    sState.initAttempted = false;
    sState.upscalerAvailable = false;
    sState.frameGenAvailable = false;
    sState.rayRegenProbed = false;
    sState.rayRegenRuntimePresent = false;
    sState.rayRegenAvailable = false;
    sState.gpuVendorId = 0u;
    sState.upscalerVersionStr.clear();
    sState.frameGenVersionStr.clear();
    sState.rayRegenVersionStr.clear();
    sState.rayRegenStatusStr = "uninitialized";
}

bool isUpscalerAvailable() noexcept
{
    return sState.loaderReady && sState.upscalerAvailable;
}

bool isFrameGenAvailable() noexcept
{
    return sState.loaderReady && sState.frameGenAvailable;
}

bool isRayRegenerationAvailable() noexcept
{
    return sState.loaderReady && sState.rayRegenAvailable;
}

bool isFrameGenSwapChainWrapped() noexcept
{
    return sState.fgSwapChainWrapped.load(std::memory_order_relaxed);
}

bool isFrameGenActive() noexcept
{
    return sState.fgActive.load(std::memory_order_relaxed);
}

const char* upscalerProviderName() noexcept
{
    return sState.upscalerVersionStr.empty() ? "Upscaling" : sState.upscalerVersionStr.c_str();
}

const char* frameGenProviderName() noexcept
{
    return sState.frameGenVersionStr.empty() ? "Frame Generation" : sState.frameGenVersionStr.c_str();
}

const char* rayRegenerationProviderName() noexcept
{
    return sState.rayRegenVersionStr.empty() ? "Unavailable" : sState.rayRegenVersionStr.c_str();
}

const char* rayRegenerationStatusReason() noexcept
{
    return sState.rayRegenStatusStr.c_str();
}

void queryTelemetry(LiveTelemetry& out) noexcept
{
    out.loaderReady = sState.loaderReady;
    out.upscalerAvailable = sState.upscalerAvailable;
    out.frameGenAvailable = sState.frameGenAvailable;
    out.upscalerActive = sState.upscalerEvaluatedRecently.load(std::memory_order_relaxed);
    out.frameGenSwapWrapped = sState.fgSwapChainWrapped.load(std::memory_order_relaxed);
    out.frameGenActive = sState.fgActive.load(std::memory_order_relaxed);
    out.rayRegenHeaderPresent = (FIREDODO_HAS_FFX_DENOISER_SDK != 0);
    out.rayRegenRuntimePresent = sState.rayRegenRuntimePresent;
    out.rayRegenAvailable = sState.rayRegenAvailable;
    out.generatedFrames = sState.fgGeneratedFrames.load(std::memory_order_relaxed);
    out.gpuMemoryBytes =
        sState.upscaleGpuMemBytes.load(std::memory_order_relaxed) +
        sState.fgGpuMemBytes.load(std::memory_order_relaxed);
    out.upscalerVersion = upscalerProviderName();
    out.frameGenVersion = frameGenProviderName();
    out.rayRegenVersion = rayRegenerationProviderName();
    out.rayRegenStatus = rayRegenerationStatusReason();
}

bool evaluateRayRegeneration(const RayRegenEvalParams& params) noexcept
{
    (void)params;
#if FIREDODO_HAS_FFX_DENOISER_SDK && defined(FFX_API_CREATE_CONTEXT_DESC_TYPE_DENOISER)
    LL_INFOS_ONCE("Firedodo") << "[FSR] RayRegen header detected (provider="
                              << rayRegenerationProviderName()
                              << "); wire ffxCreateContextDescDenoiser/dispatch against the installed SDK header, falling back to ReBLUR." << LL_ENDL;
#else
    LL_INFOS_ONCE("Firedodo") << "[FSR] RayRegen unavailable (status="
                              << rayRegenerationStatusReason()
                              << "); using built-in vendor-agnostic ReBLUR denoiser." << LL_ENDL;
#endif
    return false;
}

bool queryOptimalRenderSize(
    std::uint32_t displayWidth,
    std::uint32_t displayHeight,
    UpscaleQualityMode mode,
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight) noexcept
{
    if (!outRenderWidth || !outRenderHeight || displayWidth == 0u || displayHeight == 0u)
    {
        return false;
    }

    float ratio = 1.0f;
    switch (mode)
    {
        case UpscaleQualityMode::NativeAA:         ratio = 1.0f; break;
        case UpscaleQualityMode::Quality:          ratio = 1.5f; break;
        case UpscaleQualityMode::Balanced:         ratio = 1.7f; break;
        case UpscaleQualityMode::Performance:      ratio = 2.0f; break;
        case UpscaleQualityMode::UltraPerformance: ratio = 3.0f; break;
        default:                                   ratio = 1.5f; break;
    }

    {
        std::lock_guard<std::mutex> lock(sState.mutex);
        if (sState.upscaleCtx && sState.ffx.Query)
        {
            uint32_t rw = 0u, rh = 0u;
            ffxQueryDescUpscaleGetRenderResolutionFromQualityMode q{};
            q.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETRENDERRESOLUTIONFROMQUALITYMODE;
            q.displayWidth = displayWidth;
            q.displayHeight = displayHeight;
            q.qualityMode = static_cast<uint32_t>(mode);
            q.pOutRenderWidth = &rw;
            q.pOutRenderHeight = &rh;
            if (sState.ffx.Query(&sState.upscaleCtx, &q.header) == FFX_API_RETURN_OK &&
                rw >= 64u && rh >= 64u && rw <= displayWidth && rh <= displayHeight)
            {
                *outRenderWidth = (rw & ~1u);
                *outRenderHeight = (rh & ~1u);
                return true;
            }
        }
    }

    const std::uint32_t rw = std::clamp<std::uint32_t>(
        static_cast<std::uint32_t>(std::lround(static_cast<double>(displayWidth) / ratio)) & ~1u,
        64u,
        displayWidth);
    const std::uint32_t rh = std::clamp<std::uint32_t>(
        static_cast<std::uint32_t>(std::lround(static_cast<double>(displayHeight) / ratio)) & ~1u,
        64u,
        displayHeight);
    *outRenderWidth = rw;
    *outRenderHeight = rh;
    return true;
}

bool hasUpscaleContext() noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    return sState.upscaleCtx != nullptr;
}

void destroyUpscaleContext() noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    destroyUpscaleContextLocked();
}

bool evaluateUpscale(const UpscaleParams& p) noexcept
{
    if (!p.device || !p.cmdList || !p.colorInput || !p.colorOutput || !p.depthInput || !p.motionVectorsInput ||
        p.renderWidth < 64u || p.renderHeight < 64u || p.outputWidth < 64u || p.outputHeight < 64u)
    {
        return false;
    }

    std::lock_guard<std::mutex> lock(sState.mutex);
    if (!sState.loaderReady || !sState.upscalerAvailable || !sState.ffx.CreateContext || !sState.ffx.Dispatch)
    {
        return false;
    }

    const bool wantAutoExposure = (p.exposureInput == nullptr);
    const bool needCreate =
        !sState.upscaleCtx ||
        sState.upscaleDevice != p.device ||
        sState.upscaleMaxOutputW != p.outputWidth ||
        sState.upscaleMaxOutputH != p.outputHeight ||
        sState.upscaleMaxRenderW < p.renderWidth ||
        sState.upscaleMaxRenderH < p.renderHeight ||
        sState.upscaleReverseZ != p.reverseZ ||
        sState.upscaleAutoExposure != wantAutoExposure;

    if (needCreate)
    {
        if (sState.upscaleInitFailed &&
            sState.upscaleDevice == p.device &&
            sState.upscaleMaxOutputW == p.outputWidth &&
            sState.upscaleMaxOutputH == p.outputHeight)
        {
            return false;
        }
        destroyUpscaleContextLocked();

        ffxCreateContextDescUpscale createDesc{};
        createDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
        createDesc.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_DYNAMIC_RESOLUTION;
        if (p.reverseZ)
        {
            createDesc.flags |= FFX_UPSCALE_ENABLE_DEPTH_INVERTED;
        }
        if (wantAutoExposure)
        {
            createDesc.flags |= FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
        }
        createDesc.maxRenderSize = { p.outputWidth, p.outputHeight };
        createDesc.maxUpscaleSize = { p.outputWidth, p.outputHeight };
        createDesc.fpMessage = &ffxLogCallback;

        ffxCreateBackendDX12Desc backendDesc{};
        backendDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
        backendDesc.device = p.device;

        ffxCreateContextDescUpscaleVersion verDesc{};
        verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
        verDesc.version = FFX_UPSCALER_VERSION;

        createDesc.header.pNext = &backendDesc.header;
        backendDesc.header.pNext = &verDesc.header;

        const ffxReturnCode_t rc = sState.ffx.CreateContext(&sState.upscaleCtx, &createDesc.header, nullptr);
        if (rc != FFX_API_RETURN_OK || !sState.upscaleCtx)
        {
            LL_WARNS("Firedodo") << "[FSR3] ffxCreateContext(Upscale) failed: rc=" << rc
                                 << " (" << p.renderWidth << "x" << p.renderHeight
                                 << " -> " << p.outputWidth << "x" << p.outputHeight << ")." << LL_ENDL;
            sState.upscaleDevice = p.device;
            sState.upscaleMaxOutputW = p.outputWidth;
            sState.upscaleMaxOutputH = p.outputHeight;
            sState.upscaleInitFailed = true;
            return false;
        }

        sState.upscaleDevice = p.device;
        sState.upscaleMaxRenderW = p.outputWidth;
        sState.upscaleMaxRenderH = p.outputHeight;
        sState.upscaleMaxOutputW = p.outputWidth;
        sState.upscaleMaxOutputH = p.outputHeight;
        sState.upscaleReverseZ = p.reverseZ;
        sState.upscaleAutoExposure = wantAutoExposure;
        sState.upscaleInitFailed = false;

        ffxQueryGetProviderVersion provVer{};
        provVer.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
        if (sState.ffx.Query(&sState.upscaleCtx, &provVer.header) == FFX_API_RETURN_OK &&
            provVer.versionName && provVer.versionName[0] != '\0')
        {
            sState.upscalerVersionStr = provVer.versionName;
        }

        FfxApiEffectMemoryUsage memUsage{};
        ffxQueryDescUpscaleGetGPUMemoryUsage memQ{};
        memQ.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GPU_MEMORY_USAGE;
        memQ.gpuMemoryUsageUpscaler = &memUsage;
        if (sState.ffx.Query(&sState.upscaleCtx, &memQ.header) == FFX_API_RETURN_OK)
        {
            sState.upscaleGpuMemBytes.store(memUsage.totalUsageInBytes, std::memory_order_relaxed);
        }

        LL_INFOS("Firedodo") << "[FSR3] Upscale context created (provider=" << sState.upscalerVersionStr
                             << ", max=" << p.outputWidth << "x" << p.outputHeight
                             << ", reverseZ=" << (p.reverseZ ? 1 : 0)
                             << ", VRAM=" << (sState.upscaleGpuMemBytes.load(std::memory_order_relaxed) / (1024u * 1024u))
                             << " MB)." << LL_ENDL;
    }

    const bool generateNativeReactiveMask =
        (p.colorOpaqueOnlyInput != nullptr && p.reactiveMaskInput != nullptr);
    if (generateNativeReactiveMask)
    {
        // Generate an FSR 3.1-tuned smooth continuous reactive mask directly from opaque-only vs
        // post-alpha HDR instead of feeding DLSS's 3x3 max-dilated high-gain mask, which strips
        // temporal anti-aliasing off fine alpha hair/eyelash/lace strands in FSR 3.1.
        std::vector<D3D12_RESOURCE_BARRIER> reactPreBarriers;
        reactPreBarriers.reserve(3u);
        pushBarrierIfNeeded(reactPreBarriers, p.colorInput, p.colorInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        pushBarrierIfNeeded(reactPreBarriers, p.colorOpaqueOnlyInput, p.colorOpaqueOnlyInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        pushBarrierIfNeeded(reactPreBarriers, p.reactiveMaskInput, p.reactiveMaskInputState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (!reactPreBarriers.empty())
        {
            p.cmdList->ResourceBarrier(static_cast<UINT>(reactPreBarriers.size()), reactPreBarriers.data());
        }

        ffxDispatchDescUpscaleGenerateReactiveMask genReact{};
        genReact.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE_GENERATEREACTIVEMASK;
        genReact.commandList = p.cmdList;
        genReact.colorOpaqueOnly = ffxApiGetResourceDX12(p.colorOpaqueOnlyInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        genReact.colorPreUpscale = ffxApiGetResourceDX12(p.colorInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        genReact.outReactive = ffxApiGetResourceDX12(p.reactiveMaskInput, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        genReact.renderSize = { p.renderWidth, p.renderHeight };
        genReact.scale = 0.50f;
        genReact.cutoffThreshold = 0.25f;
        genReact.binaryValue = 0.70f;
        genReact.flags =
            FFX_UPSCALE_AUTOREACTIVEFLAGS_APPLY_TONEMAP |
            FFX_UPSCALE_AUTOREACTIVEFLAGS_APPLY_INVERSETONEMAP |
            FFX_UPSCALE_AUTOREACTIVEFLAGS_USE_COMPONENTS_MAX;
        (void)sState.ffx.Dispatch(&sState.upscaleCtx, &genReact.header);
    }

    std::vector<D3D12_RESOURCE_BARRIER> preBarriers;
    preBarriers.reserve(6u);
    if (!generateNativeReactiveMask)
    {
        pushBarrierIfNeeded(preBarriers, p.colorInput, p.colorInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    pushBarrierIfNeeded(preBarriers, p.depthInput, p.depthInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    pushBarrierIfNeeded(preBarriers, p.motionVectorsInput, p.motionVectorsInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (p.reactiveMaskInput)
    {
        const D3D12_RESOURCE_STATES reactBefore = generateNativeReactiveMask
            ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
            : p.reactiveMaskInputState;
        pushBarrierIfNeeded(preBarriers, p.reactiveMaskInput, reactBefore, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (p.exposureInput)
    {
        pushBarrierIfNeeded(preBarriers, p.exposureInput, p.exposureInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    pushBarrierIfNeeded(preBarriers, p.colorOutput, p.colorOutputStateBefore, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (!preBarriers.empty())
    {
        p.cmdList->ResourceBarrier(static_cast<UINT>(preBarriers.size()), preBarriers.data());
    }

    ffxDispatchDescUpscale dispatch{};
    dispatch.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    dispatch.commandList = p.cmdList;
    dispatch.color = ffxApiGetResourceDX12(p.colorInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    dispatch.depth = ffxApiGetResourceDX12(p.depthInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    if (dispatch.depth.description.format == FFX_API_SURFACE_FORMAT_R32_TYPELESS)
    {
        dispatch.depth.description.format = FFX_API_SURFACE_FORMAT_R32_FLOAT;
        dispatch.depth.description.usage |= FFX_API_RESOURCE_USAGE_DEPTHTARGET;
    }
    dispatch.motionVectors = ffxApiGetResourceDX12(p.motionVectorsInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    if (p.exposureInput)
    {
        dispatch.exposure = ffxApiGetResourceDX12(p.exposureInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    }
    if (p.reactiveMaskInput)
    {
        dispatch.reactive = ffxApiGetResourceDX12(p.reactiveMaskInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    }
    dispatch.output = ffxApiGetResourceDX12(p.colorOutput, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    dispatch.jitterOffset = { p.jitterOffsetPxX, p.jitterOffsetPxY };
    dispatch.motionVectorScale = { p.mvScaleX, p.mvScaleY };
    dispatch.renderSize = { p.renderWidth, p.renderHeight };
    dispatch.upscaleSize = { p.outputWidth, p.outputHeight };
    dispatch.enableSharpening = (p.sharpness > 1e-3f);
    dispatch.sharpness = std::clamp(p.sharpness, 0.0f, 1.0f);
    dispatch.frameTimeDelta = std::clamp(p.frameTimeDeltaMs, 0.5f, 250.0f);
    dispatch.preExposure = std::max(p.preExposure, 1e-4f);
    dispatch.reset = p.resetHistory;
    dispatch.cameraNear = std::max(p.cameraNear, 0.08f);
    dispatch.cameraFar = std::max(p.cameraFar, dispatch.cameraNear + 1.0f);
    dispatch.cameraFovAngleVertical = std::clamp(p.cameraFovYRadians, 0.05f, 3.0f);
    dispatch.viewSpaceToMetersFactor = 1.0f;
    dispatch.flags = 0u;

    const ffxReturnCode_t rc = sState.ffx.Dispatch(&sState.upscaleCtx, &dispatch.header);

    std::vector<D3D12_RESOURCE_BARRIER> postBarriers;
    postBarriers.reserve(7u);
    pushBarrierIfNeeded(postBarriers, p.colorInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.colorInputState);
    if (generateNativeReactiveMask)
    {
        pushBarrierIfNeeded(postBarriers, p.colorOpaqueOnlyInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.colorOpaqueOnlyInputState);
    }
    pushBarrierIfNeeded(postBarriers, p.depthInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.depthInputState);
    pushBarrierIfNeeded(postBarriers, p.motionVectorsInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.motionVectorsInputState);
    if (p.reactiveMaskInput)
    {
        pushBarrierIfNeeded(postBarriers, p.reactiveMaskInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.reactiveMaskInputState);
    }
    if (p.exposureInput)
    {
        pushBarrierIfNeeded(postBarriers, p.exposureInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.exposureInputState);
    }
    pushBarrierIfNeeded(postBarriers, p.colorOutput, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, p.colorOutputStateAfter);
    if (!postBarriers.empty())
    {
        p.cmdList->ResourceBarrier(static_cast<UINT>(postBarriers.size()), postBarriers.data());
    }

    if (rc != FFX_API_RETURN_OK)
    {
        LL_WARNS_ONCE("Firedodo") << "[FSR3] ffxDispatch(Upscale) failed: rc=" << rc << LL_ENDL;
        sState.upscalerEvaluatedRecently.store(false, std::memory_order_relaxed);
        return false;
    }

    sState.upscalerEvaluatedRecently.store(true, std::memory_order_relaxed);
    return true;
}

bool createSwapChainForHwndFrameGen(
    ID3D12Device* device,
    IDXGIFactory4* dxgiFactory,
    ID3D12CommandQueue* queue,
    void* hwnd,
    DXGI_SWAP_CHAIN_DESC1* desc,
    IDXGISwapChain4** outSwapChain) noexcept
{
    if (outSwapChain)
    {
        *outSwapChain = nullptr;
    }
    if (!device || !dxgiFactory || !queue || !hwnd || !desc || !outSwapChain)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (!sState.loaderReady || !sState.frameGenAvailable || !sState.ffx.CreateContext)
    {
        return false;
    }

    if (sState.fgSwapChainCtx)
    {
        if (sState.ffx.Dispatch)
        {
            ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 waitDesc{};
            waitDesc.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12;
            (void)sState.ffx.Dispatch(&sState.fgSwapChainCtx, &waitDesc.header);
        }
        destroyFrameGenContextLocked();
        (void)sState.ffx.DestroyContext(&sState.fgSwapChainCtx, nullptr);
        sState.fgSwapChainCtx = nullptr;
        sState.fgWrappedSwapChain = nullptr;
        sState.fgSwapChainWrapped.store(false, std::memory_order_relaxed);
    }

    IDXGISwapChain4* createdSc = nullptr;
    ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 createDesc{};
    createDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12;
    createDesc.swapchain = &createdSc;
    createDesc.hwnd = static_cast<HWND>(hwnd);
    createDesc.desc = desc;
    createDesc.fullscreenDesc = nullptr;
    createDesc.dxgiFactory = dxgiFactory;
    createDesc.gameQueue = queue;

    ffxCreateContextDescFrameGenerationSwapChainVersionDX12 verDesc{};
    verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12;
    verDesc.version = FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION;
    createDesc.header.pNext = &verDesc.header;

    const ffxReturnCode_t rc = sState.ffx.CreateContext(&sState.fgSwapChainCtx, &createDesc.header, nullptr);
    if (rc != FFX_API_RETURN_OK || !sState.fgSwapChainCtx || !createdSc)
    {
        LL_WARNS("Firedodo") << "[FSR3] FrameGenerationSwapChainForHwndDX12 failed: rc=" << rc
                             << " (" << desc->Width << "x" << desc->Height
                             << ", fmt=" << static_cast<int>(desc->Format)
                             << ", flags=0x" << std::hex << desc->Flags << std::dec << ")." << LL_ENDL;
        if (sState.fgSwapChainCtx && sState.ffx.DestroyContext)
        {
            (void)sState.ffx.DestroyContext(&sState.fgSwapChainCtx, nullptr);
        }
        if (createdSc)
        {
            createdSc->Release();
        }
        sState.fgSwapChainCtx = nullptr;
        sState.fgWrappedSwapChain = nullptr;
        sState.fgSwapChainWrapped.store(false, std::memory_order_relaxed);
        return false;
    }

    *outSwapChain = createdSc;
    sState.fgWrappedSwapChain = createdSc;
    sState.fgDisplayW = desc->Width;
    sState.fgDisplayH = desc->Height;
    sState.fgBackBufferFmt = desc->Format;
    sState.fgInitFailed = false;
    sState.fgGeneratedFrames.store(0u, std::memory_order_relaxed);
    sState.fgFirstGeneratedLogged.store(false, std::memory_order_relaxed);
    registerEmptySwapChainUiLocked();
    sState.fgSwapChainWrapped.store(true, std::memory_order_relaxed);
    LL_INFOS("Firedodo") << "[FSR3] Created AMD FSR 3.1/4 Frame Generation DX12 swapchain ("
                         << desc->Width << "x" << desc->Height
                         << ", fmt=" << static_cast<int>(desc->Format)
                         << ", buffers=" << desc->BufferCount << ")." << LL_ENDL;
    return true;
}

bool wrapSwapChainForFrameGen(
    ID3D12Device* device,
    ID3D12CommandQueue* queue,
    IDXGISwapChain4** ioSwapChain,
    std::uint32_t displayWidth,
    std::uint32_t displayHeight,
    DXGI_FORMAT backBufferFormat) noexcept
{
    if (!device || !queue || !ioSwapChain || !(*ioSwapChain))
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (!sState.loaderReady || !sState.frameGenAvailable || !sState.ffx.CreateContext)
    {
        return false;
    }

    if (sState.fgSwapChainCtx)
    {
        destroyFrameGenContextLocked();
        (void)sState.ffx.DestroyContext(&sState.fgSwapChainCtx, nullptr);
        sState.fgSwapChainCtx = nullptr;
        sState.fgWrappedSwapChain = nullptr;
        sState.fgSwapChainWrapped.store(false, std::memory_order_relaxed);
    }

    ffxCreateContextDescFrameGenerationSwapChainWrapDX12 wrapDesc{};
    wrapDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WRAP_DX12;
    wrapDesc.swapchain = ioSwapChain;
    wrapDesc.gameQueue = queue;

    ffxCreateContextDescFrameGenerationSwapChainVersionDX12 verDesc{};
    verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12;
    verDesc.version = FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION;
    wrapDesc.header.pNext = &verDesc.header;

    const ffxReturnCode_t rc = sState.ffx.CreateContext(&sState.fgSwapChainCtx, &wrapDesc.header, nullptr);
    if (rc != FFX_API_RETURN_OK || !sState.fgSwapChainCtx || !(*ioSwapChain))
    {
        LL_WARNS("Firedodo") << "[FSR3] FrameGenerationSwapChainWrapDX12 failed: rc=" << rc << LL_ENDL;
        sState.fgSwapChainCtx = nullptr;
        sState.fgSwapChainWrapped.store(false, std::memory_order_relaxed);
        return false;
    }

    sState.fgWrappedSwapChain = *ioSwapChain;
    sState.fgDisplayW = displayWidth;
    sState.fgDisplayH = displayHeight;
    sState.fgBackBufferFmt = backBufferFormat;
    sState.fgInitFailed = false;
    sState.fgGeneratedFrames.store(0u, std::memory_order_relaxed);
    sState.fgFirstGeneratedLogged.store(false, std::memory_order_relaxed);
    registerEmptySwapChainUiLocked();
    sState.fgSwapChainWrapped.store(true, std::memory_order_relaxed);
    LL_INFOS("Firedodo") << "[FSR3] Wrapped DX12 swapchain for AMD FSR 3.1/4 Frame Generation ("
                         << displayWidth << "x" << displayHeight << ")." << LL_ENDL;
    return true;
}

void waitForFrameGenPresents() noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (sState.fgSwapChainCtx && sState.ffx.Dispatch)
    {
        ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 waitDesc{};
        waitDesc.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12;
        (void)sState.ffx.Dispatch(&sState.fgSwapChainCtx, &waitDesc.header);
    }
}

void destroyFrameGenContext() noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (sState.fgSwapChainCtx && sState.ffx.Dispatch)
    {
        ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 waitDesc{};
        waitDesc.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12;
        (void)sState.ffx.Dispatch(&sState.fgSwapChainCtx, &waitDesc.header);
    }
    if (sState.fgCtx && sState.fgWrappedSwapChain && sState.ffx.Configure)
    {
        ffxConfigureDescFrameGeneration cfg{};
        cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        cfg.swapChain = sState.fgWrappedSwapChain;
        cfg.frameGenerationEnabled = false;
        cfg.frameID = ++sState.fgFrameId;
        (void)sState.ffx.Configure(&sState.fgCtx, &cfg.header);
    }
    destroyFrameGenContextLocked();
}

void releaseFrameGenSwapChain() noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (sState.fgSwapChainCtx && sState.ffx.Dispatch)
    {
        ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 waitDesc{};
        waitDesc.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12;
        (void)sState.ffx.Dispatch(&sState.fgSwapChainCtx, &waitDesc.header);
    }
    if (sState.fgCtx && sState.fgWrappedSwapChain && sState.ffx.Configure)
    {
        ffxConfigureDescFrameGeneration cfg{};
        cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        cfg.swapChain = sState.fgWrappedSwapChain;
        cfg.frameGenerationEnabled = false;
        cfg.frameID = ++sState.fgFrameId;
        (void)sState.ffx.Configure(&sState.fgCtx, &cfg.header);
    }
    destroyFrameGenContextLocked();
    if (sState.fgSwapChainCtx && sState.ffx.DestroyContext)
    {
        (void)sState.ffx.DestroyContext(&sState.fgSwapChainCtx, nullptr);
    }
    sState.fgSwapChainCtx = nullptr;
    sState.fgWrappedSwapChain = nullptr;
    sState.fgLastDirectUiRes.store(nullptr, std::memory_order_relaxed);
    sState.fgGeneratedFrames.store(0u, std::memory_order_relaxed);
    sState.fgSwapChainWrapped.store(false, std::memory_order_relaxed);
}

void setLastFrameDirectUiResource(ID3D12Resource* uiRes) noexcept
{
    sState.fgLastDirectUiRes.store(uiRes, std::memory_order_release);
}

ID3D12Resource* lastFrameDirectUiResource() noexcept
{
    return sState.fgLastDirectUiRes.load(std::memory_order_acquire);
}

void disableFrameGenForFrame(IDXGISwapChain4* swapChain, ID3D12Resource* keepDirectUiResource) noexcept
{
    std::lock_guard<std::mutex> lock(sState.mutex);
    if (sState.fgCtx && sState.ffx.Configure)
    {
        ffxConfigureDescFrameGeneration cfg{};
        cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        cfg.swapChain = swapChain ? swapChain : sState.fgWrappedSwapChain;
        cfg.frameGenerationEnabled = false;
        cfg.frameID = ++sState.fgFrameId;
        (void)sState.ffx.Configure(&sState.fgCtx, &cfg.header);
    }
    registerSwapChainUiResourceLocked(keepDirectUiResource);
    sState.fgActive.store(false, std::memory_order_relaxed);
}

bool prepareFrameGenPresent(const FrameGenFrameParams& p) noexcept
{
    const bool useDirectUi = p.useDirectUiResource && (p.uiResource != nullptr);
    if (!p.device || !p.cmdList || !p.swapChain || (!useDirectUi && !p.hudLessColor) || !p.depthInput || !p.motionVectorsInput ||
        p.displayWidth < 64u || p.displayHeight < 64u || p.renderWidth < 64u || p.renderHeight < 64u)
    {
        return false;
    }

    std::lock_guard<std::mutex> lock(sState.mutex);
    if (!sState.loaderReady || !sState.frameGenAvailable || !sState.fgSwapChainCtx ||
        !sState.ffx.CreateContext || !sState.ffx.Configure || !sState.ffx.Dispatch)
    {
        return false;
    }

    FfxApiResource hudlessRes{};
    if (!useDirectUi && p.hudLessColor)
    {
        hudlessRes = ffxApiGetResourceDX12(p.hudLessColor, FFX_API_RESOURCE_STATE_COMMON);
        if (hudlessRes.description.format == FFX_API_SURFACE_FORMAT_R8G8B8A8_TYPELESS)
        {
            hudlessRes.description.format = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
        }
        else if (hudlessRes.description.format == FFX_API_SURFACE_FORMAT_R10G10B10A2_TYPELESS)
        {
            hudlessRes.description.format = FFX_API_SURFACE_FORMAT_R10G10B10A2_UNORM;
        }
    }

    const bool isHdrBackBuffer = p.hdr10PQ || (p.backBufferFormat == DXGI_FORMAT_R16G16B16A16_FLOAT);
    const std::uint32_t hudlessFmt = hudlessRes.description.format;

    const bool needCreate =
        !sState.fgCtx ||
        sState.fgDevice != p.device ||
        sState.fgDisplayW != p.displayWidth ||
        sState.fgDisplayH != p.displayHeight ||
        sState.fgMaxRenderW < p.renderWidth ||
        sState.fgMaxRenderH < p.renderHeight ||
        sState.fgBackBufferFmt != p.backBufferFormat ||
        sState.fgHudlessFmt != hudlessFmt ||
        sState.fgCreatedHdr != isHdrBackBuffer ||
        sState.fgReverseZ != p.reverseZ;

    bool resetThisFrame = p.resetHistory;

    if (needCreate)
    {
        if (sState.fgInitFailed &&
            sState.fgDevice == p.device &&
            sState.fgDisplayW == p.displayWidth &&
            sState.fgDisplayH == p.displayHeight &&
            sState.fgBackBufferFmt == p.backBufferFormat &&
            sState.fgCreatedHdr == isHdrBackBuffer)
        {
            return false;
        }
        destroyFrameGenContextLocked();

        ffxCreateContextDescFrameGeneration createFg{};
        createFg.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
        createFg.flags = 0u;
        if (isHdrBackBuffer)
        {
            createFg.flags |= FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE;
        }
        if (p.reverseZ)
        {
            createFg.flags |= FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
        }
        createFg.displaySize = { p.displayWidth, p.displayHeight };
        createFg.maxRenderSize = { p.displayWidth, p.displayHeight };
        createFg.backBufferFormat = ffxApiGetSurfaceFormatDX12(p.backBufferFormat);

        ffxCreateBackendDX12Desc backendDesc{};
        backendDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
        backendDesc.device = p.device;

        ffxCreateContextDescFrameGenerationVersion verDesc{};
        verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
        verDesc.version = FFX_FRAMEGENERATION_VERSION;

        ffxCreateContextDescFrameGenerationHudless hudlessDesc{};
        hudlessDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_HUDLESS;
        hudlessDesc.hudlessBackBufferFormat = hudlessFmt;

        createFg.header.pNext = &backendDesc.header;
        backendDesc.header.pNext = &verDesc.header;
        if (hudlessFmt != FFX_API_SURFACE_FORMAT_UNKNOWN && hudlessFmt != createFg.backBufferFormat)
        {
            verDesc.header.pNext = &hudlessDesc.header;
        }

        const ffxReturnCode_t rc = sState.ffx.CreateContext(&sState.fgCtx, &createFg.header, nullptr);
        if (rc != FFX_API_RETURN_OK || !sState.fgCtx)
        {
            LL_WARNS("Firedodo") << "[FSR3] ffxCreateContext(FrameGeneration) failed: rc=" << rc
                                 << " (display=" << p.displayWidth << "x" << p.displayHeight
                                 << ", fmt=" << static_cast<int>(p.backBufferFormat)
                                 << ", hdr=" << (isHdrBackBuffer ? 1 : 0)
                                 << ", reverseZ=" << (p.reverseZ ? 1 : 0) << ")." << LL_ENDL;
            sState.fgDevice = p.device;
            sState.fgDisplayW = p.displayWidth;
            sState.fgDisplayH = p.displayHeight;
            sState.fgBackBufferFmt = p.backBufferFormat;
            sState.fgCreatedHdr = isHdrBackBuffer;
            sState.fgInitFailed = true;
            return false;
        }

        sState.fgDevice = p.device;
        sState.fgDisplayW = p.displayWidth;
        sState.fgDisplayH = p.displayHeight;
        sState.fgMaxRenderW = p.displayWidth;
        sState.fgMaxRenderH = p.displayHeight;
        sState.fgBackBufferFmt = p.backBufferFormat;
        sState.fgHudlessFmt = hudlessFmt;
        sState.fgCreatedHdr = isHdrBackBuffer;
        sState.fgReverseZ = p.reverseZ;
        sState.fgInitFailed = false;
        resetThisFrame = true;

        ffxQueryGetProviderVersion provVer{};
        provVer.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
        if (sState.ffx.Query(&sState.fgCtx, &provVer.header) == FFX_API_RETURN_OK &&
            provVer.versionName && provVer.versionName[0] != '\0')
        {
            sState.frameGenVersionStr = provVer.versionName;
        }

        FfxApiEffectMemoryUsage memUsage{};
        ffxQueryDescFrameGenerationGetGPUMemoryUsage memQ{};
        memQ.header.type = FFX_API_QUERY_DESC_TYPE_FRAMEGENERATION_GPU_MEMORY_USAGE;
        memQ.gpuMemoryUsageFrameGeneration = &memUsage;
        if (sState.ffx.Query(&sState.fgCtx, &memQ.header) == FFX_API_RETURN_OK)
        {
            sState.fgGpuMemBytes.store(memUsage.totalUsageInBytes, std::memory_order_relaxed);
        }

        LL_INFOS("Firedodo") << "[FSR3] Frame Generation context created (provider=" << sState.frameGenVersionStr
                             << ", display=" << p.displayWidth << "x" << p.displayHeight
                             << ", render=" << p.renderWidth << "x" << p.renderHeight
                             << ", fmt=" << static_cast<int>(p.backBufferFormat)
                             << ", hdr=" << (isHdrBackBuffer ? 1 : 0)
                             << ", reverseZ=" << (p.reverseZ ? 1 : 0)
                             << ", VRAM=" << (sState.fgGpuMemBytes.load(std::memory_order_relaxed) / (1024u * 1024u))
                             << " MB)." << LL_ENDL;
    }

    const std::uint32_t transferFn = p.hdr10PQ
        ? FFX_API_BACKBUFFER_TRANSFER_FUNCTION_PQ
        : ((p.backBufferFormat == DXGI_FORMAT_R16G16B16A16_FLOAT)
            ? FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SCRGB
            : FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB);
    sState.fgTransferFunc.store(transferFn, std::memory_order_relaxed);
    sState.fgMinLuminanceNits.store(p.minLuminanceNits, std::memory_order_relaxed);
    sState.fgMaxLuminanceNits.store(std::max(p.maxLuminanceNits, 100.0f), std::memory_order_relaxed);
    sState.fgResetNext.store(resetThisFrame, std::memory_order_release);

    const std::uint64_t fid = ++sState.fgFrameId;

    // On SDR when useDirectUi is active, swapChainBackBuffer contains the pure HUD-less world and
    // AMD's FrameInterpolationSwapChain composites premultiplied UI via RegisterUiResourceDX12 with
    // internal double-buffering (zero UI-extraction flashing during menu scroll, zero single-buffer race).
    // On HDR10/fallback, UI is already composited into swapChainBackBuffer and HUDLessColor is supplied.
    ffxConfigureDescFrameGeneration cfg{};
    cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    cfg.swapChain = p.swapChain;
    cfg.presentCallback = nullptr;
    cfg.presentCallbackUserContext = nullptr;
    cfg.frameGenerationCallback = &fsr3FrameGenDispatchCallback;
    cfg.frameGenerationCallbackUserContext = &sState;
    cfg.frameGenerationEnabled = true;
    cfg.allowAsyncWorkloads = false;
    cfg.HUDLessColor = useDirectUi ? FfxApiResource{} : hudlessRes;
    cfg.flags = 0u;
    cfg.onlyPresentGenerated = false;
    cfg.generationRect = { 0, 0, static_cast<int32_t>(p.displayWidth), static_cast<int32_t>(p.displayHeight) };
    cfg.frameID = fid;

    const ffxReturnCode_t cfgRc = sState.ffx.Configure(&sState.fgCtx, &cfg.header);
    if (cfgRc != FFX_API_RETURN_OK)
    {
        LL_WARNS_ONCE("Firedodo") << "[FSR3] ffxConfigure(FrameGeneration) failed: rc=" << cfgRc << LL_ENDL;
        sState.fgActive.store(false, std::memory_order_relaxed);
        return false;
    }

    registerSwapChainUiResourceLocked(useDirectUi ? p.uiResource : nullptr);

    std::vector<D3D12_RESOURCE_BARRIER> preBarriers;
    preBarriers.reserve(2u);
    pushBarrierIfNeeded(preBarriers, p.depthInput, p.depthInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    pushBarrierIfNeeded(preBarriers, p.motionVectorsInput, p.motionVectorsInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (!preBarriers.empty())
    {
        p.cmdList->ResourceBarrier(static_cast<UINT>(preBarriers.size()), preBarriers.data());
    }

    ffxDispatchDescFrameGenerationPrepareV2 prep{};
    prep.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
    prep.frameID = fid;
    prep.flags = 0u;
    prep.commandList = p.cmdList;
    prep.renderSize = { p.renderWidth, p.renderHeight };
    prep.jitterOffset = { p.jitterOffsetPxX, p.jitterOffsetPxY };
    prep.motionVectorScale = { p.mvScaleX, p.mvScaleY };
    prep.frameTimeDelta = std::clamp(p.frameTimeDeltaMs, 0.5f, 250.0f);
    prep.reset = resetThisFrame;
    prep.cameraNear = std::max(p.cameraNear, 0.08f);
    prep.cameraFar = std::max(p.cameraFar, prep.cameraNear + 1.0f);
    prep.cameraFovAngleVertical = std::clamp(p.cameraFovYRadians, 0.05f, 3.0f);
    prep.viewSpaceToMetersFactor = 1.0f;
    prep.depth = ffxApiGetResourceDX12(p.depthInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    if (prep.depth.description.format == FFX_API_SURFACE_FORMAT_R32_TYPELESS)
    {
        prep.depth.description.format = FFX_API_SURFACE_FORMAT_R32_FLOAT;
        prep.depth.description.usage |= FFX_API_RESOURCE_USAGE_DEPTHTARGET;
    }
    prep.motionVectors = ffxApiGetResourceDX12(p.motionVectorsInput, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    for (int i = 0; i < 3; ++i)
    {
        prep.cameraPosition[i] = std::isfinite(p.cameraPosition[i]) ? p.cameraPosition[i] : 0.0f;
    }
    normalizeVec3OrFallback(p.cameraUp, prep.cameraUp, 0.0f, 0.0f, 1.0f);
    normalizeVec3OrFallback(p.cameraRight, prep.cameraRight, 1.0f, 0.0f, 0.0f);
    normalizeVec3OrFallback(p.cameraForward, prep.cameraForward, 0.0f, 1.0f, 0.0f);

    const ffxReturnCode_t rc = sState.ffx.Dispatch(&sState.fgCtx, &prep.header);

    std::vector<D3D12_RESOURCE_BARRIER> postBarriers;
    postBarriers.reserve(2u);
    pushBarrierIfNeeded(postBarriers, p.depthInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.depthInputState);
    pushBarrierIfNeeded(postBarriers, p.motionVectorsInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, p.motionVectorsInputState);
    if (!postBarriers.empty())
    {
        p.cmdList->ResourceBarrier(static_cast<UINT>(postBarriers.size()), postBarriers.data());
    }

    if (rc != FFX_API_RETURN_OK)
    {
        LL_WARNS_ONCE("Firedodo") << "[FSR3] ffxDispatch(FrameGenerationPrepareV2) failed: rc=" << rc << LL_ENDL;
        sState.fgActive.store(false, std::memory_order_relaxed);
        return false;
    }

    sState.fgActive.store(true, std::memory_order_relaxed);
    return true;
}

} // namespace firedodo_fsr3

#else

namespace firedodo_fsr3
{
bool initialize(ID3D12Device*) noexcept { return false; }
void shutdown() noexcept {}
bool isUpscalerAvailable() noexcept { return false; }
bool isFrameGenAvailable() noexcept { return false; }
bool isRayRegenerationAvailable() noexcept { return false; }
bool isFrameGenSwapChainWrapped() noexcept { return false; }
bool isFrameGenActive() noexcept { return false; }
const char* upscalerProviderName() noexcept { return "Unavailable"; }
const char* frameGenProviderName() noexcept { return "Unavailable"; }
const char* rayRegenerationProviderName() noexcept { return "Unavailable"; }
const char* rayRegenerationStatusReason() noexcept { return "unsupported_platform"; }
void queryTelemetry(LiveTelemetry& out) noexcept { out = {}; }
bool queryOptimalRenderSize(std::uint32_t w, std::uint32_t h, UpscaleQualityMode, std::uint32_t* rw, std::uint32_t* rh) noexcept { if (rw) *rw = w; if (rh) *rh = h; return false; }
bool hasUpscaleContext() noexcept { return false; }
void destroyUpscaleContext() noexcept {}
bool evaluateUpscale(const UpscaleParams&) noexcept { return false; }
bool evaluateRayRegeneration(const RayRegenEvalParams&) noexcept { return false; }
bool createSwapChainForHwndFrameGen(ID3D12Device*, IDXGIFactory4*, ID3D12CommandQueue*, void*, DXGI_SWAP_CHAIN_DESC1*, IDXGISwapChain4**) noexcept { return false; }
bool wrapSwapChainForFrameGen(ID3D12Device*, ID3D12CommandQueue*, IDXGISwapChain4**, std::uint32_t, std::uint32_t, DXGI_FORMAT) noexcept { return false; }
void waitForFrameGenPresents() noexcept {}
void destroyFrameGenContext() noexcept {}
void releaseFrameGenSwapChain() noexcept {}
void setLastFrameDirectUiResource(ID3D12Resource*) noexcept {}
ID3D12Resource* lastFrameDirectUiResource() noexcept { return nullptr; }
void disableFrameGenForFrame(IDXGISwapChain4*, ID3D12Resource*) noexcept {}
bool prepareFrameGenPresent(const FrameGenFrameParams&) noexcept { return false; }
} // namespace firedodo_fsr3

#endif
