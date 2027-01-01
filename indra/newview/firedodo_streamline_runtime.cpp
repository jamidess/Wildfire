// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "llviewerprecompiledheaders.h"

#include "firedodo_streamline_runtime.h"
#include "firedodo_streamline_framegen_delivery.h"
#include "firedodo_streamline_fg_active_pilot.h"

namespace
{
thread_local firedodo_streamline::ReflexCallReceipt* tReflexCallReceipt = nullptr;
thread_local firedodo_streamline::FrameGenDeliveryReceipt* tFrameGenDeliveryReceipt = nullptr;
thread_local firedodo_streamline::FrameGenPilotFrame* tFrameGenPilotFrame = nullptr;
}

#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <bcrypt.h>
#include <dxgi1_4.h>
#include <filesystem>
#include <shlobj.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_d.h>
#include <sl_dlss_g.h>
#include <sl_matrix_helpers.h>
#include <sl_pcl.h>
#include <sl_reflex.h>

#include <array>
#include <cwchar>
#include <exception>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace
{
static_assert(sl::kSDKVersion == 0x0002000e0010fedcull);

struct CloseFile
{
    void operator()(void* file) const noexcept { CloseHandle(file); }
};
using File = std::unique_ptr<void, CloseFile>;

struct Runtime
{
    std::vector<File> lockedFiles;
    std::wstring activePluginDir;
    std::string statusMessage = "Not installed (optional)";
    bool interposerFound = false;
    bool dlssSrFilesPresent = false;
    bool dlssRrFilesPresent = false;
    bool dlssFgFilesPresent = false;
    bool reflexFilesPresent = false;
    HMODULE module = nullptr;
    PFun_slShutdown* shutdown = nullptr;
    PFun_slGetFeatureRequirements* requirements = nullptr;
    PFun_slIsFeatureSupported* supports = nullptr;
    PFun_slSetD3DDevice* setDevice = nullptr;
    PFun_slGetFeatureFunction* getFeatureFunction = nullptr;
    PFun_slGetNativeInterface* getNativeInterface = nullptr;
    PFun_slGetNewFrameToken* getNewFrameToken = nullptr;
    PFun_slSetConstants* setFrameConstants = nullptr;
    PFun_slSetTagForFrame* setFrameTags = nullptr;
    PFun_slEvaluateFeature* evaluateFeature = nullptr;
    PFun_slAllocateResources* allocateResources = nullptr;
    PFun_slFreeResources* freeFeatureResources = nullptr;
    PFun_slGetFeatureVersion* getFeatureVersion = nullptr;
    PFun_slDLSSGetOptimalSettings* getDlssOptimalSettings = nullptr;
    PFun_slDLSSGetState* getDlssState = nullptr;
    PFun_slDLSSSetOptions* setDlssOptions = nullptr;
    PFun_slDLSSDGetOptimalSettings* getDlssDOptimalSettings = nullptr;
    PFun_slDLSSDGetState* getDlssDState = nullptr;
    PFun_slDLSSDSetOptions* setDlssDOptions = nullptr;
    PFun_slReflexSetOptions* setReflexOptions = nullptr;
    PFun_slReflexSleep* reflexSleep = nullptr;
    PFun_slReflexGetState* getReflexState = nullptr;
    PFun_slPCLSetMarker* pclMarker = nullptr;
    PFun_slDLSSGSetOptions* setFrameGenOptions = nullptr;
    PFun_slDLSSGGetState* getFrameGenState = nullptr;
    IDXGISwapChain3* pilotProxy = nullptr;
    ID3D12CommandQueue* pilotQueue = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Fence> pilotFence;
    std::uint64_t pilotFenceValue = 0u;
    std::uint64_t pilotPreviousSerial = 0u;
    std::uint32_t pilotMinDimension = 0u;
    std::uint32_t pilotWidth = 0u;
    std::uint32_t pilotHeight = 0u;
    bool pilotQualified = false;
    bool pilotEnabled = false;
    bool pilotInputsInFlight = false;
    bool pilotBlocked = false;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 4> deliveryResources;
    bool deliveryTagsPending = false;
    bool deliveryCleanupFailed = false;
    firedodo_streamline::Hooks hooks;
    IDXGISwapChain3* reflexSwapChain = nullptr;
    sl::FrameToken* reflexFrameToken = nullptr;
    std::uint32_t nextFrameIndex = 1;
    std::uint32_t firstSwapChainFrameIndex = 1;
    bool reflexModeApplied = false;
    bool initialized = false;
    bool deviceRegistered = false;
    bool dlssSrAdapterSupported = false;
    bool dlssRrAdapterSupported = false;
    bool dlssGAdapterSupported = false;
    bool reflexAdapterSupported = false;
    bool dlssSrActive = false;
    bool dlssSrResourcesAllocated = false;
    bool dlssSrFailed = false;
    std::uint32_t dlssSrTransientFailures = 0u;
    std::uint32_t dlssSrHealthyFrames = 0u;
    std::uint64_t dlssSrRetryNotBeforeTick = 0u;
    std::uint64_t dlssSrLastVramWarnTick = 0u;
    int dlssSrMode = 0;
    std::uint32_t dlssSrOutputWidth = 0u;
    std::uint32_t dlssSrOutputHeight = 0u;
    std::uint32_t dlssSrPreset = 0u;
    bool dlssSrUseAutoExposure = true;
    float dlssSrExposureScale = 1.0f;
    bool dlssRrActive = false;
    bool dlssRrResourcesAllocated = false;
    bool dlssRrFailed = false;
    std::uint32_t dlssRrTransientFailures = 0u;
    std::uint32_t dlssRrHealthyFrames = 0u;
    std::uint64_t dlssRrRetryNotBeforeTick = 0u;
    std::uint64_t dlssRrLastVramWarnTick = 0u;
    bool dlssRrTransparencyHintSupported = true;
    bool dlssRrLoggedTransHintActive = false;
    bool dlssRrSssGuideSupported = true;
    bool dlssRrLoggedSssGuideActive = false;
    std::uint32_t dlssGMinDimension = 0u;
    bool liveFgEnabled = false;
    bool liveFgInFlight = false;
    bool liveFgFailed = false;
    std::uint32_t liveFgTransientFailures = 0u;
    std::uint32_t liveFgHealthyFrames = 0u;
    std::uint64_t liveFgRetryNotBeforeTick = 0u;
    std::uint32_t liveFgWidth = 0u;
    std::uint32_t liveFgHeight = 0u;
    std::uint32_t liveFgRenderWidth = 0u;
    std::uint32_t liveFgRenderHeight = 0u;
    std::uint32_t liveFgFormat = 0u;
    bool liveFgUiRecomp = false;
    std::uint64_t liveFgPresentedTotal = 0u;
    std::uint64_t liveFgGeneratedTotal = 0u;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 4> liveFgResources;
    bool liveFgTagsPending = false;
    sl::FrameToken* liveFgToken = nullptr;
    sl::FrameToken* deliveryToken = nullptr;
    std::uint32_t lastConstantsFrameToken = 0u;
    bool lastConstantsFrameTokenValid = false;
};
Runtime runtime;
std::atomic<std::uint64_t> sStreamlineDlssVramBytes{0u};
std::mutex sReflexStateMutex;
thread_local sl::FrameToken* tBoundWorkerReflexToken = nullptr;
thread_local bool tHasBoundWorkerReflexScope = false;
const char* sLiveFgUnavailableReason = "Optional Streamline/DLSS binaries not installed";

sl::FrameToken* activeReflexTokenLocked() noexcept
{
    return tHasBoundWorkerReflexScope ? tBoundWorkerReflexToken : runtime.reflexFrameToken;
}

sl::Result setFrameConstantsOnce(
    const sl::Constants& constants,
    const sl::FrameToken& token,
    const sl::ViewportHandle& viewport) noexcept
{
    if (!runtime.setFrameConstants)
    {
        return sl::Result::eErrorMissingInputParameter;
    }
    const std::uint32_t tokenId = static_cast<std::uint32_t>(token);
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        if (runtime.lastConstantsFrameTokenValid && runtime.lastConstantsFrameToken == tokenId)
        {
            return sl::Result::eOk;
        }
    }
    const sl::Result res = runtime.setFrameConstants(constants, token, viewport);
    if (res == sl::Result::eOk || res == sl::Result::eErrorDuplicatedConstants)
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        runtime.lastConstantsFrameToken = tokenId;
        runtime.lastConstantsFrameTokenValid = true;
        return sl::Result::eOk;
    }
    return res;
}

// The SDK may report asynchronous DXGI failures from its pacer thread.
std::atomic<std::uint32_t> pilotApiErrors{0u};
std::atomic<HRESULT> pilotLastApiError{S_OK};

void pilotApiError(const sl::APIError& error)
{
    if (FAILED(error.hres))
    {
        pilotLastApiError.store(error.hres, std::memory_order_relaxed);
        pilotApiErrors.fetch_add(1u, std::memory_order_release);
    }
}

bool pilotOff(std::int32_t& result) noexcept
{
    if (!runtime.initialized || !runtime.setFrameGenOptions) return false;
    sl::DLSSGOptions options{};
    options.mode = sl::DLSSGMode::eOff;
    const auto off = runtime.setFrameGenOptions(sl::ViewportHandle{0u}, options);
    result = static_cast<std::int32_t>(off);
    if (off != sl::Result::eOk) return false;
    runtime.pilotEnabled = false;
    return true;
}

bool waitPilotQueueFence(ID3D12CommandQueue& queue, firedodo_streamline::FrameGenPilotFrame& receipt) noexcept
{
    if (!runtime.pilotFence || &queue != runtime.pilotQueue) return false;
    const auto value = ++runtime.pilotFenceValue;
    receipt.queueFenceValue = value;
    receipt.queueSignalResult = static_cast<std::int32_t>(queue.Signal(runtime.pilotFence.Get(), value));
    if (FAILED(receipt.queueSignalResult)) return false;
    const auto started = GetTickCount64();
    auto completed = runtime.pilotFence->GetCompletedValue();
    while (completed < value && GetTickCount64() - started < 3000u)
    {
        Sleep(1);
        completed = runtime.pilotFence->GetCompletedValue();
    }
    receipt.queueFenceCompleted = completed;
    receipt.queueCompleted = completed != UINT64_MAX && completed >= value;
    return receipt.queueCompleted;
}

bool samePilotDevice(ID3D12Resource& resource, ID3D12CommandQueue& queue) noexcept
{
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D12Device> resourceDevice, queueDevice;
    if (FAILED(resource.GetDevice(IID_PPV_ARGS(&resourceDevice))) ||
        FAILED(queue.GetDevice(IID_PPV_ARGS(&queueDevice)))) return false;
    const auto resourceNative = firedodo_streamline::nativeInterface(resourceDevice.Get());
    const auto queueNative = firedodo_streamline::nativeInterface(queueDevice.Get());
    ComPtr<IUnknown> resourceIdentity, queueIdentity;
    return SUCCEEDED(resourceNative.get()->QueryInterface(IID_PPV_ARGS(&resourceIdentity))) &&
        SUCCEEDED(queueNative.get()->QueryInterface(IID_PPV_ARGS(&queueIdentity))) &&
        resourceIdentity.Get() == queueIdentity.Get();
}

constexpr sl::BufferType kFrameGenDeliveryTypes[] = {
    sl::kBufferTypeHUDLessColor, sl::kBufferTypeUIColorAndAlpha,
    sl::kBufferTypeDepth, sl::kBufferTypeMotionVectors,
};

void clearFrameGenDeliveryTagsLocked(std::unique_lock<std::mutex>& lock) noexcept
{
    sl::FrameToken* const tok = runtime.deliveryToken ? runtime.deliveryToken : activeReflexTokenLocked();
    if (!runtime.deliveryTagsPending || !tok || !runtime.setFrameTags)
    {
        return;
    }
    const auto setTagsFn = runtime.setFrameTags;
    runtime.deliveryTagsPending = false;
    runtime.deliveryToken = nullptr;
    lock.unlock();

    constexpr auto lifetime = sl::ResourceLifecycle::eValidUntilPresent;
    const sl::ResourceTag tags[]{
        {nullptr, kFrameGenDeliveryTypes[0], lifetime},
        {nullptr, kFrameGenDeliveryTypes[1], lifetime},
        {nullptr, kFrameGenDeliveryTypes[2], lifetime},
        {nullptr, kFrameGenDeliveryTypes[3], lifetime},
    };
    const auto result = setTagsFn(*tok, sl::ViewportHandle{0u},
                                  tags, static_cast<std::uint32_t>(std::size(tags)), nullptr);

    lock.lock();
    if (tFrameGenDeliveryReceipt)
        tFrameGenDeliveryReceipt->clearedTagsResult = static_cast<std::int32_t>(result);
    if (tFrameGenPilotFrame)
        tFrameGenPilotFrame->delivery.clearedTagsResult = static_cast<std::int32_t>(result);
    runtime.deliveryCleanupFailed = result != sl::Result::eOk;
    if (!runtime.deliveryCleanupFailed)
    {
        runtime.deliveryResources = {};
    }
}

void clearFrameGenDeliveryTags() noexcept
{
    std::unique_lock<std::mutex> lock(sReflexStateMutex);
    clearFrameGenDeliveryTagsLocked(lock);
}

void clearLiveFrameGenTagsLocked(std::unique_lock<std::mutex>& lock) noexcept
{
    sl::FrameToken* const tok = runtime.liveFgToken ? runtime.liveFgToken : activeReflexTokenLocked();
    if (!runtime.liveFgTagsPending || !tok || !runtime.setFrameTags)
    {
        runtime.liveFgResources = {};
        runtime.liveFgTagsPending = false;
        runtime.liveFgToken = nullptr;
        return;
    }
    const auto setTagsFn = runtime.setFrameTags;
    runtime.liveFgTagsPending = false;
    runtime.liveFgToken = nullptr;
    lock.unlock();

    constexpr auto lifetime = sl::ResourceLifecycle::eValidUntilPresent;
    const sl::ResourceTag tags[]{
        {nullptr, kFrameGenDeliveryTypes[0], lifetime},
        {nullptr, kFrameGenDeliveryTypes[1], lifetime},
        {nullptr, kFrameGenDeliveryTypes[2], lifetime},
        {nullptr, kFrameGenDeliveryTypes[3], lifetime},
    };
    (void)setTagsFn(*tok, sl::ViewportHandle{0u},
                    tags, static_cast<std::uint32_t>(std::size(tags)), nullptr);

    lock.lock();
    runtime.liveFgResources = {};
}

void clearLiveFrameGenTags() noexcept
{
    std::unique_lock<std::mutex> lock(sReflexStateMutex);
    clearLiveFrameGenTagsLocked(lock);
}

const char* mapStreamlineSupportReason(sl::Result res) noexcept
{
    switch (res)
    {
    case sl::Result::eErrorOSDisabledHWS:
        return "Enable Windows HAGS (Hardware GPU Scheduling)";
    case sl::Result::eErrorDriverOutOfDate:
        return "NVIDIA driver update required";
    case sl::Result::eErrorOSOutOfDate:
        return "Windows update required";
    case sl::Result::eErrorAdapterNotSupported:
        return "RTX 40+ GPU required for DLSS-G";
    case sl::Result::eErrorNoPlugins:
    case sl::Result::eErrorFeatureMissing:
    case sl::Result::eErrorFeatureNotSupported:
        return "Streamline DLSS-G plugin unavailable";
    default:
        return "Streamline adapter support unavailable";
    }
}

bool checkedFrameGenMatrices(const float (&source)[16], sl::float4x4& matrix, sl::float4x4& inverse) noexcept
{
    // Firedodo exports column-vector (M * v) matrices; Streamline 2.14.16 expects row-vector (v * M).
    for (std::uint32_t row = 0u; row < 4u; ++row)
    {
        matrix.setRow(row, {
            source[0u * 4u + row],
            source[1u * 4u + row],
            source[2u * 4u + row],
            source[3u * 4u + row]});
    }
    sl::matrixFullInvert(inverse, matrix);
    sl::float4x4 product;
    sl::matrixMul(product, matrix, inverse);
    for (std::uint32_t row = 0u; row < 4u; ++row)
    {
        const auto& p = product.getRow(row);
        const float values[]{p.x, p.y, p.z, p.w};
        for (std::uint32_t column = 0u; column < 4u; ++column)
        {
            if (!std::isfinite(values[column]) ||
                std::abs(values[column] - (row == column ? 1.f : 0.f)) > .003f)
            {
                return false;
            }
        }
    }
    return true;
}

bool buildFrameGenDeliveryConstants(const FiredodoFrameGenInputsV2& inputs, sl::Constants& constants) noexcept
{
    const auto finite3 = [](const float (&v)[3])
    {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    if (!finite3(inputs.cameraPosWorld) || !finite3(inputs.cameraFwd) ||
        !finite3(inputs.cameraUp) || !finite3(inputs.cameraRight) ||
        !std::isfinite(inputs.jitterOffsetPxX) || !std::isfinite(inputs.jitterOffsetPxY) ||
        !std::isfinite(inputs.motionVecScaleToUvX) || inputs.motionVecScaleToUvX == 0.f ||
        !std::isfinite(inputs.motionVecScaleToUvY) || inputs.motionVecScaleToUvY == 0.f ||
        !std::isfinite(inputs.nearZ) || !std::isfinite(inputs.farZ) || !(inputs.nearZ > 0.f) ||
        !(inputs.farZ > inputs.nearZ) || !std::isfinite(inputs.fovYRadians) || !(inputs.fovYRadians > 0.f) ||
        !std::isfinite(inputs.aspectRatio) || !(inputs.aspectRatio > 0.f) ||
        !checkedFrameGenMatrices(inputs.currProj, constants.cameraViewToClip, constants.clipToCameraView) ||
        !checkedFrameGenMatrices(inputs.clipToPrevClip, constants.clipToPrevClip, constants.prevClipToClip))
    {
        return false;
    }
    constants.clipToLensClip.setRow(0u, {1.f, 0.f, 0.f, 0.f});
    constants.clipToLensClip.setRow(1u, {0.f, 1.f, 0.f, 0.f});
    constants.clipToLensClip.setRow(2u, {0.f, 0.f, 1.f, 0.f});
    constants.clipToLensClip.setRow(3u, {0.f, 0.f, 0.f, 1.f});
    constants.jitterOffset = {inputs.jitterOffsetPxX, inputs.jitterOffsetPxY};
    constants.mvecScale = {inputs.motionVecScaleToUvX, inputs.motionVecScaleToUvY};
    constants.cameraPinholeOffset = {0.f, 0.f};
    constants.cameraPos = {inputs.cameraPosWorld[0], inputs.cameraPosWorld[1], inputs.cameraPosWorld[2]};
    constants.cameraUp = {inputs.cameraUp[0], inputs.cameraUp[1], inputs.cameraUp[2]};
    constants.cameraRight = {inputs.cameraRight[0], inputs.cameraRight[1], inputs.cameraRight[2]};
    constants.cameraFwd = {inputs.cameraFwd[0], inputs.cameraFwd[1], inputs.cameraFwd[2]};
    constants.cameraNear = inputs.nearZ;
    constants.cameraFar = inputs.farZ;
    constants.cameraFOV = inputs.fovYRadians;
    constants.cameraAspectRatio = inputs.aspectRatio;
    constants.depthInverted = inputs.reverseZ ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.cameraMotionIncluded = sl::Boolean::eTrue;
    constants.motionVectors3D = sl::Boolean::eFalse;
    constants.reset = inputs.cameraCutReset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.orthographicProjection = sl::Boolean::eFalse;
    constants.motionVectorsDilated = sl::Boolean::eFalse;
    constants.motionVectorsJittered = sl::Boolean::eFalse;
    return true;
}

template<class Function>
Function* function(HMODULE module, const char* name)
{
    return reinterpret_cast<Function*>(GetProcAddress(module, name));
}

template<class Function>
Function* featureFunction(sl::Feature feature, const char* name)
{
    void* address = nullptr;
    const sl::Result result = runtime.getFeatureFunction(feature, name, address);
    if (result == sl::Result::eOk && reinterpret_cast<Function*>(address))
    {
        return reinterpret_cast<Function*>(address);
    }
    LL_WARNS("Firedodo") << "[StreamlinePilot] missing function " << name
                        << " result=" << static_cast<int>(result) << LL_ENDL;
    return nullptr;
}

bool requested()
{
    wchar_t value[16]{};
    SetLastError(ERROR_SUCCESS);
    const DWORD length = GetEnvironmentVariableW(L"FIREDODO_D3D12_STREAMLINE", value, ARRAYSIZE(value));
    if (length == 0u && GetLastError() == ERROR_ENVVAR_NOT_FOUND)
    {
        return true;
    }
    const bool enabled = length > 0u && length < ARRAYSIZE(value) &&
        (wcscmp(value, L"1") == 0 || _wcsicmp(value, L"on") == 0 || _wcsicmp(value, L"true") == 0);
    if (!enabled)
    {
        sLiveFgUnavailableReason = "Disabled by FIREDODO_D3D12_STREAMLINE";
    }
    return enabled;
}

std::string wideToUtf8(const std::wstring& w)
{
    if (w.empty())
    {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0)
    {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring ensureTrailingBackslash(std::wstring path)
{
    if (!path.empty() && path.back() != L'\\' && path.back() != L'/')
    {
        path.push_back(L'\\');
    }
    return path;
}

std::wstring executableDirectory()
{
    wchar_t path[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path))
    {
        return {};
    }
    const wchar_t* separator = wcsrchr(path, L'\\');
    return separator ? std::wstring(path, static_cast<std::size_t>(separator - path + 1)) : std::wstring{};
}

std::wstring defaultUserPluginDirectory()
{
    PWSTR localAppData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData)) && localAppData)
    {
        std::wstring dir(localAppData);
        CoTaskMemFree(localAppData);
#if defined(OPENSIM)
        dir += L"\\WildfireOS_x64\\plugins\\streamline\\";
#else
        dir += L"\\Wildfire_x64\\plugins\\streamline\\";
#endif
        return dir;
    }
    if (localAppData)
    {
        CoTaskMemFree(localAppData);
    }
    const std::wstring exeDir = executableDirectory();
    return exeDir.empty() ? std::wstring{} : (exeDir + L"plugins\\streamline\\");
}

bool regularFileExists(const std::wstring& path)
{
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES &&
        (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0;
}

std::wstring findPluginDirectory()
{
    // 1. Explicit developer/test override
    wchar_t envBuf[32768]{};
    const DWORD envLen = GetEnvironmentVariableW(
        L"WILDFIRE_STREAMLINE_PLUGIN_DIR", envBuf, ARRAYSIZE(envBuf));
    if (envLen > 0u && envLen < ARRAYSIZE(envBuf))
    {
        const std::wstring envDir = ensureTrailingBackslash(std::wstring(envBuf, envLen));
        if (regularFileExists(envDir + L"sl.interposer.dll"))
        {
            return envDir;
        }
    }

    // 2. Per-user BYO plugin folder (survives viewer updates, no admin needed)
    const std::wstring userDir = defaultUserPluginDirectory();
    if (!userDir.empty() && regularFileExists(userDir + L"sl.interposer.dll"))
    {
        return userDir;
    }

    // 3. Portable plugin folder beside executable
    const std::wstring exeDir = executableDirectory();
    if (!exeDir.empty())
    {
        const std::wstring portableDir = exeDir + L"plugins\\streamline\\";
        if (regularFileExists(portableDir + L"sl.interposer.dll"))
        {
            return portableDir;
        }
    }

    return {};
}

bool verifyNvidiaAuthenticodeOnHandle(HANDLE hFile, const std::wstring& path, std::string& outError)
{
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    if (!GetFileInformationByHandleEx(hFile, FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
        (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
    {
        outError = "Not a regular file or is a symlink";
        return false;
    }

    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = path.c_str();
    fileInfo.hFile = hFile;

    WINTRUST_DATA trustData{};
    trustData.cbStruct = sizeof(trustData);
    trustData.dwUIChoice = WTD_UI_NONE;
    trustData.fdwRevocationChecks = WTD_REVOKE_NONE;
    trustData.dwUnionChoice = WTD_CHOICE_FILE;
    trustData.pFile = &fileInfo;
    trustData.dwStateAction = WTD_STATEACTION_VERIFY;
    trustData.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;

    GUID policyGuid = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(
        static_cast<HWND>(INVALID_HANDLE_VALUE), &policyGuid, &trustData);

    bool signerOk = false;
    if (status == ERROR_SUCCESS && trustData.hWVTStateData)
    {
        CRYPT_PROVIDER_DATA* provData = WTHelperProvDataFromStateData(trustData.hWVTStateData);
        CRYPT_PROVIDER_SGNR* provSigner = provData
            ? WTHelperGetProvSignerFromChain(provData, 0, FALSE, 0)
            : nullptr;
        CRYPT_PROVIDER_CERT* provCert = provSigner
            ? WTHelperGetProvCertFromChain(provSigner, 0)
            : nullptr;
        if (provCert && provCert->pCert)
        {
            wchar_t subjectName[256]{};
            const DWORD nameLen = CertGetNameStringW(
                provCert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr,
                subjectName, ARRAYSIZE(subjectName));
            if (nameLen > 1u && _wcsicmp(subjectName, L"NVIDIA Corporation") == 0)
            {
                signerOk = true;
            }
            else
            {
                outError = "Signer is not NVIDIA Corporation (" + wideToUtf8(subjectName) + ")";
            }
        }
        else
        {
            outError = "Missing signer certificate";
        }
    }
    else
    {
        outError = "Invalid Authenticode signature";
    }

    trustData.dwStateAction = WTD_STATEACTION_CLOSE;
    (void)WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &policyGuid, &trustData);
    return status == ERROR_SUCCESS && signerOk;
}

bool lockAndVerifyNvidiaDll(const std::wstring& directory, const wchar_t* fileName, std::string& outError)
{
    if (GetModuleHandleW(fileName) != nullptr)
    {
        outError = "DLL already loaded in process: " + wideToUtf8(fileName);
        return false;
    }
    const std::wstring path = directory + fileName;
    HANDLE file = CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        outError = "Missing required file: " + wideToUtf8(fileName);
        return false;
    }
    File locked(file);
    std::string sigErr;
    if (!verifyNvidiaAuthenticodeOnHandle(file, path, sigErr))
    {
        outError = wideToUtf8(fileName) + ": " + sigErr;
        return false;
    }
    runtime.lockedFiles.push_back(std::move(locked));
    return true;
}

bool scanAndVerifyPluginDirectory(const std::wstring& directory, std::vector<sl::Feature>& outFeatures)
{
    runtime.lockedFiles.clear();
    runtime.dlssSrFilesPresent = false;
    runtime.dlssRrFilesPresent = false;
    runtime.dlssFgFilesPresent = false;
    runtime.reflexFilesPresent = false;
    outFeatures.clear();

    // Reject any .json plugin override files inside the BYO directory.
    {
        WIN32_FIND_DATAW found{};
        HANDLE scan = FindFirstFileW((directory + L"sl.*.json").c_str(), &found);
        if (scan != INVALID_HANDLE_VALUE)
        {
            FindClose(scan);
            runtime.statusMessage = "Blocked: unexpected Streamline .json override in plugin folder";
            LL_WARNS("Firedodo") << "[StreamlineBYO] " << runtime.statusMessage << LL_ENDL;
            return false;
        }
    }

    // Verify EVERY sl.*.dll and nvngx_*.dll present in the directory is genuinely signed by NVIDIA Corporation.
    const wchar_t* patterns[] = { L"sl.*.dll", L"nvngx_*.dll" };
    bool foundInterposer = false;
    bool foundCommon = false;
    bool foundSlDlss = false;
    bool foundNvngxDlss = false;
    bool foundSlDlssD = false;
    bool foundNvngxDlssD = false;
    bool foundSlDlssG = false;
    bool foundNvngxDlssG = false;
    bool foundSlReflex = false;
    bool foundSlPcl = false;

    for (const wchar_t* pat : patterns)
    {
        WIN32_FIND_DATAW found{};
        HANDLE scan = FindFirstFileW((directory + pat).c_str(), &found);
        if (scan == INVALID_HANDLE_VALUE)
        {
            continue;
        }
        bool ok = true;
        do
        {
            if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                continue;
            }
            // Never load Nsight Perf DLL if user unzipped everything.
            if (_wcsicmp(found.cFileName, L"sl.nvperf.dll") == 0 ||
                _wcsicmp(found.cFileName, L"sl_nvperf.dll") == 0)
            {
                continue;
            }
            std::string err;
            if (!lockAndVerifyNvidiaDll(directory, found.cFileName, err))
            {
                runtime.statusMessage = "Blocked: " + err;
                LL_WARNS("Firedodo") << "[StreamlineBYO] " << runtime.statusMessage << LL_ENDL;
                ok = false;
                break;
            }
            if (_wcsicmp(found.cFileName, L"sl.interposer.dll") == 0) foundInterposer = true;
            else if (_wcsicmp(found.cFileName, L"sl.common.dll") == 0) foundCommon = true;
            else if (_wcsicmp(found.cFileName, L"sl.dlss.dll") == 0) foundSlDlss = true;
            else if (_wcsicmp(found.cFileName, L"nvngx_dlss.dll") == 0) foundNvngxDlss = true;
            else if (_wcsicmp(found.cFileName, L"sl.dlss_d.dll") == 0) foundSlDlssD = true;
            else if (_wcsicmp(found.cFileName, L"nvngx_dlssd.dll") == 0) foundNvngxDlssD = true;
            else if (_wcsicmp(found.cFileName, L"sl.dlss_g.dll") == 0) foundSlDlssG = true;
            else if (_wcsicmp(found.cFileName, L"nvngx_dlssg.dll") == 0) foundNvngxDlssG = true;
            else if (_wcsicmp(found.cFileName, L"sl.reflex.dll") == 0) foundSlReflex = true;
            else if (_wcsicmp(found.cFileName, L"sl.pcl.dll") == 0) foundSlPcl = true;
        } while (FindNextFileW(scan, &found));
        FindClose(scan);
        if (!ok)
        {
            runtime.lockedFiles.clear();
            return false;
        }
    }

    if (!foundInterposer || !foundCommon)
    {
        runtime.lockedFiles.clear();
        runtime.statusMessage = "Incomplete install: sl.interposer.dll and sl.common.dll are required";
        LL_WARNS("Firedodo") << "[StreamlineBYO] " << runtime.statusMessage << LL_ENDL;
        return false;
    }

    runtime.dlssSrFilesPresent = foundSlDlss && foundNvngxDlss;
    runtime.dlssRrFilesPresent = foundSlDlssD && foundNvngxDlssD;
    runtime.reflexFilesPresent = foundSlReflex && foundSlPcl;
    runtime.dlssFgFilesPresent = foundSlDlssG && foundNvngxDlssG && runtime.reflexFilesPresent;

    if (runtime.dlssSrFilesPresent) outFeatures.push_back(sl::kFeatureDLSS);
    if (runtime.dlssRrFilesPresent) outFeatures.push_back(sl::kFeatureDLSS_RR);
    if (runtime.reflexFilesPresent)
    {
        outFeatures.push_back(sl::kFeatureReflex);
        outFeatures.push_back(sl::kFeaturePCL);
    }
    if (runtime.dlssFgFilesPresent) outFeatures.push_back(sl::kFeatureDLSS_G);

    if (outFeatures.empty())
    {
        runtime.lockedFiles.clear();
        runtime.statusMessage = "No DLSS or Reflex plugin pairs found in plugin folder";
        LL_WARNS("Firedodo") << "[StreamlineBYO] " << runtime.statusMessage << LL_ENDL;
        return false;
    }

    return true;
}

void logMessage(sl::LogType type, const char* message)
{
    LL_INFOS("Firedodo") << "[StreamlineBYO] SDK type=" << static_cast<int>(type)
                        << ' ' << (message ? message : "") << LL_ENDL;
}

PFun_slInit* loadInterposer(const std::wstring& directory, std::vector<sl::Feature>& outFeatures)
{
    if (directory.empty() || !scanAndVerifyPluginDirectory(directory, outFeatures))
    {
        return nullptr;
    }
    const std::wstring path = directory + L"sl.interposer.dll";
    runtime.module = LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!runtime.module)
    {
        runtime.statusMessage = "Failed to load sl.interposer.dll (Win32 error " + std::to_string(GetLastError()) + ")";
        LL_WARNS("Firedodo") << "[StreamlineBYO] " << runtime.statusMessage << LL_ENDL;
        return nullptr;
    }
    const auto module = runtime.module;
    runtime.shutdown = function<PFun_slShutdown>(module, "slShutdown");
    runtime.requirements = function<PFun_slGetFeatureRequirements>(module, "slGetFeatureRequirements");
    runtime.supports = function<PFun_slIsFeatureSupported>(module, "slIsFeatureSupported");
    runtime.setDevice = function<PFun_slSetD3DDevice>(module, "slSetD3DDevice");
    runtime.getFeatureFunction = function<PFun_slGetFeatureFunction>(module, "slGetFeatureFunction");
    runtime.getNativeInterface = function<PFun_slGetNativeInterface>(module, "slGetNativeInterface");
    runtime.getNewFrameToken = function<PFun_slGetNewFrameToken>(module, "slGetNewFrameToken");
    runtime.setFrameConstants = function<PFun_slSetConstants>(module, "slSetConstants");
    runtime.setFrameTags = function<PFun_slSetTagForFrame>(module, "slSetTagForFrame");
    runtime.evaluateFeature = function<PFun_slEvaluateFeature>(module, "slEvaluateFeature");
    runtime.allocateResources = function<PFun_slAllocateResources>(module, "slAllocateResources");
    runtime.freeFeatureResources = function<PFun_slFreeResources>(module, "slFreeResources");
    runtime.getFeatureVersion = function<PFun_slGetFeatureVersion>(module, "slGetFeatureVersion");
    runtime.hooks.createDevice = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(GetProcAddress(module, "D3D12CreateDevice"));
    runtime.hooks.createFactory = reinterpret_cast<firedodo_streamline::CreateFactory>(GetProcAddress(module, "CreateDXGIFactory1"));
    if (!runtime.shutdown || !runtime.requirements || !runtime.supports || !runtime.setDevice ||
        !runtime.getFeatureFunction || !runtime.getNativeInterface ||
        !runtime.hooks.createDevice || !runtime.hooks.createFactory ||
        !runtime.getNewFrameToken || !runtime.setFrameConstants || !runtime.setFrameTags ||
        !runtime.evaluateFeature)
    {
        runtime.statusMessage = "Incompatible sl.interposer.dll (missing required Streamline v2 exports)";
        LL_WARNS("Firedodo") << "[StreamlineBYO] " << runtime.statusMessage << LL_ENDL;
        return nullptr;
    }
    return function<PFun_slInit>(module, "slInit");
}

void updateStatusMessage()
{
    if (!runtime.initialized)
    {
        return;
    }
    if (!runtime.deviceRegistered)
    {
        runtime.statusMessage = "Loaded; awaiting NVIDIA D3D12 device";
        return;
    }
    std::string active;
    auto append = [&](const char* label) {
        if (!active.empty()) active += ", ";
        active += label;
    };
    if (runtime.dlssSrAdapterSupported && runtime.setDlssOptions) append("DLSS SR");
    if (runtime.dlssRrAdapterSupported && runtime.setDlssDOptions) append("DLSS RR");
    if (runtime.dlssGAdapterSupported && runtime.setFrameGenOptions) append("Frame Gen");
    if (runtime.reflexAdapterSupported && runtime.setReflexOptions) append("Reflex");
    if (active.empty())
    {
        runtime.statusMessage = "Loaded, but no features supported by current GPU/driver";
    }
    else
    {
        runtime.statusMessage = "Active (" + active + ")";
    }
}

sl::DLSSMode mapDlssMode(int mode) noexcept
{
    // Matches EFiredodoDLSSMode: 0=Disabled, 1=Quality, 2=Balanced, 3=Performance, 4=UltraPerformance, 5=DLAA
    switch (mode)
    {
    case 1: return sl::DLSSMode::eMaxQuality;
    case 2: return sl::DLSSMode::eBalanced;
    case 3: return sl::DLSSMode::eMaxPerformance;
    case 4: return sl::DLSSMode::eUltraPerformance;
    case 5: return sl::DLSSMode::eDLAA;
    default: return sl::DLSSMode::eOff;
    }
}

sl::DLSSPreset resolveDlssPreset(std::uint32_t setting, sl::DLSSPreset autoPreset) noexcept
{
    switch (setting)
    {
    case 10u: return sl::DLSSPreset::ePresetJ;
    case 11u: return sl::DLSSPreset::ePresetK;
    case 12u: return sl::DLSSPreset::ePresetL;
    case 13u: return sl::DLSSPreset::ePresetM;
    default:  return autoPreset;
    }
}

sl::DLSSDPreset resolveDlssDPreset(std::uint32_t setting, sl::DLSSDPreset autoPreset) noexcept
{
    switch (setting)
    {
    case 4u: return sl::DLSSDPreset::ePresetD;
    case 5u: return sl::DLSSDPreset::ePresetE;
    case 6u: return sl::DLSSDPreset::ePresetF;
    default: return autoPreset;
    }
}

void fillDlssCameraConstants(
    const firedodo_streamline::DlssCameraConstants& cam,
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    sl::Constants& constants) noexcept
{
    auto setIdentity = [](sl::float4x4& m) {
        m.setRow(0u, {1.f, 0.f, 0.f, 0.f});
        m.setRow(1u, {0.f, 1.f, 0.f, 0.f});
        m.setRow(2u, {0.f, 0.f, 1.f, 0.f});
        m.setRow(3u, {0.f, 0.f, 0.f, 1.f});
    };
    setIdentity(constants.cameraViewToClip);
    setIdentity(constants.clipToCameraView);
    setIdentity(constants.clipToLensClip);
    setIdentity(constants.clipToPrevClip);
    setIdentity(constants.prevClipToClip);

    if (cam.hasValidCamera)
    {
        if (!checkedFrameGenMatrices(cam.currProj, constants.cameraViewToClip, constants.clipToCameraView))
        {
            setIdentity(constants.cameraViewToClip);
            setIdentity(constants.clipToCameraView);
        }
        if (!checkedFrameGenMatrices(cam.clipToPrevClip, constants.clipToPrevClip, constants.prevClipToClip))
        {
            setIdentity(constants.clipToPrevClip);
            setIdentity(constants.prevClipToClip);
        }
        constants.cameraPos = {
            std::isfinite(cam.cameraPosWorld[0]) ? cam.cameraPosWorld[0] : 0.f,
            std::isfinite(cam.cameraPosWorld[1]) ? cam.cameraPosWorld[1] : 0.f,
            std::isfinite(cam.cameraPosWorld[2]) ? cam.cameraPosWorld[2] : 0.f};
        constants.cameraUp = {
            std::isfinite(cam.cameraUp[0]) ? cam.cameraUp[0] : 0.f,
            std::isfinite(cam.cameraUp[1]) ? cam.cameraUp[1] : 1.f,
            std::isfinite(cam.cameraUp[2]) ? cam.cameraUp[2] : 0.f};
        constants.cameraRight = {
            std::isfinite(cam.cameraRight[0]) ? cam.cameraRight[0] : 1.f,
            std::isfinite(cam.cameraRight[1]) ? cam.cameraRight[1] : 0.f,
            std::isfinite(cam.cameraRight[2]) ? cam.cameraRight[2] : 0.f};
        constants.cameraFwd = {
            std::isfinite(cam.cameraFwd[0]) ? cam.cameraFwd[0] : 0.f,
            std::isfinite(cam.cameraFwd[1]) ? cam.cameraFwd[1] : 0.f,
            std::isfinite(cam.cameraFwd[2]) ? cam.cameraFwd[2] : -1.f};
    }
    else
    {
        constants.cameraPos = {0.f, 0.f, 0.f};
        constants.cameraUp = {0.f, 1.f, 0.f};
        constants.cameraRight = {1.f, 0.f, 0.f};
        constants.cameraFwd = {0.f, 0.f, -1.f};
    }

    const float safeJitterX = std::isfinite(cam.jitterOffsetPxX) ? cam.jitterOffsetPxX : 0.f;
    const float safeJitterY = std::isfinite(cam.jitterOffsetPxY) ? cam.jitterOffsetPxY : 0.f;
    const float fallbackMvX = -1.f / static_cast<float>(std::max<std::uint32_t>(1u, renderWidth));
    const float fallbackMvY = -1.f / static_cast<float>(std::max<std::uint32_t>(1u, renderHeight));
    const float safeMvX = (std::isfinite(cam.motionVecScaleToUvX) && std::fabs(cam.motionVecScaleToUvX) > 1e-8f)
        ? cam.motionVecScaleToUvX : fallbackMvX;
    const float safeMvY = (std::isfinite(cam.motionVecScaleToUvY) && std::fabs(cam.motionVecScaleToUvY) > 1e-8f)
        ? cam.motionVecScaleToUvY : fallbackMvY;

    constants.jitterOffset = {safeJitterX, safeJitterY};
    constants.mvecScale = {safeMvX, safeMvY};
    constants.cameraPinholeOffset = {0.f, 0.f};
    constants.cameraNear = (std::isfinite(cam.nearZ) && cam.nearZ > 0.f) ? cam.nearZ : 0.1f;
    constants.cameraFar = (std::isfinite(cam.farZ) && cam.farZ > constants.cameraNear) ? cam.farZ : (constants.cameraNear + 1024.f);
    constants.cameraFOV = (std::isfinite(cam.fovYRadians) && cam.fovYRadians > 0.f) ? cam.fovYRadians : 1.04719755f;
    constants.cameraAspectRatio = (std::isfinite(cam.aspectRatio) && cam.aspectRatio > 0.f)
        ? cam.aspectRatio
        : (static_cast<float>(std::max<std::uint32_t>(1u, renderWidth)) /
           static_cast<float>(std::max<std::uint32_t>(1u, renderHeight)));
    constants.depthInverted = cam.reverseZ ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.cameraMotionIncluded = sl::Boolean::eTrue;
    constants.motionVectors3D = sl::Boolean::eFalse;
    constants.reset = cam.resetHistory ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.orthographicProjection = sl::Boolean::eFalse;
    constants.motionVectorsDilated = sl::Boolean::eFalse;
    constants.motionVectorsJittered = sl::Boolean::eFalse;
}

void appendUniqueSlBarrier(
    D3D12_RESOURCE_BARRIER* barriers,
    UINT& count,
    UINT capacity,
    ID3D12Resource* res,
    D3D12_RESOURCE_STATES before,
    D3D12_RESOURCE_STATES after) noexcept
{
    if (!res || before == after || count >= capacity)
    {
        return;
    }
    for (UINT i = 0u; i < count; ++i)
    {
        if (barriers[i].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION &&
            barriers[i].Transition.pResource == res)
        {
            return;
        }
    }
    D3D12_RESOURCE_BARRIER& b = barriers[count++];
    b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
}

sl::FrameToken* acquireEvalFrameToken() noexcept
{
    std::uint32_t frameIdx = 0u;
    PFun_slGetNewFrameToken* getTokenFn = nullptr;
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        if (sl::FrameToken* existing = activeReflexTokenLocked())
        {
            return existing;
        }
        getTokenFn = runtime.getNewFrameToken;
        frameIdx = runtime.nextFrameIndex++;
    }
    if (!getTokenFn)
    {
        return nullptr;
    }
    sl::FrameToken* token = nullptr;
    if (getTokenFn(token, &frameIdx) == sl::Result::eOk && token)
    {
        return token;
    }
    return nullptr;
}

void refreshDlssVramUsageLocked() noexcept
{
    std::uint64_t totalBytes = 0u;
    const sl::ViewportHandle viewport{0u};
    if (runtime.dlssSrActive && runtime.getDlssState)
    {
        sl::DLSSState st{};
        if (runtime.getDlssState(viewport, st) == sl::Result::eOk)
        {
            totalBytes += st.estimatedVRAMUsageInBytes;
        }
    }
    if (runtime.dlssRrActive && runtime.getDlssDState)
    {
        sl::DLSSDState st{};
        if (runtime.getDlssDState(viewport, st) == sl::Result::eOk)
        {
            totalBytes += st.estimatedVRAMUsageInBytes;
        }
    }
    sStreamlineDlssVramBytes.store(totalBytes, std::memory_order_relaxed);
}
}
#endif

namespace firedodo_streamline
{
std::string defaultPluginDirectoryUtf8() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    try
    {
        return wideToUtf8(defaultUserPluginDirectory());
    }
    catch (...)
    {
    }
#endif
    return {};
}

bool ensurePluginDirectoryExists(std::string* outDirectoryUtf8) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    try
    {
        const std::wstring dir = defaultUserPluginDirectory();
        if (dir.empty())
        {
            return false;
        }
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(dir), ec);
        if (outDirectoryUtf8)
        {
            *outDirectoryUtf8 = wideToUtf8(dir);
        }
        return !ec && std::filesystem::is_directory(std::filesystem::path(dir), ec);
    }
    catch (...)
    {
    }
#else
    (void)outDirectoryUtf8;
#endif
    return false;
}

void queryByoRuntimeStatus(ByoRuntimeStatus& out) noexcept
{
    out = {};
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    try
    {
        out.defaultPluginDirectoryUtf8 = wideToUtf8(defaultUserPluginDirectory());
        out.activeDirectoryUtf8 = wideToUtf8(runtime.activePluginDir);
        out.interposerFound = runtime.interposerFound;
        out.initialized = runtime.initialized;
        out.deviceRegistered = runtime.deviceRegistered;
        out.dlssSrFilesPresent = runtime.dlssSrFilesPresent;
        out.dlssSrSupported = isDlssSrSupported();
        out.dlssRrFilesPresent = runtime.dlssRrFilesPresent;
        out.dlssRrSupported = isDlssRrSupported();
        out.dlssFgFilesPresent = runtime.dlssFgFilesPresent;
        out.dlssFgSupported = isLiveFrameGenSupported();
        out.reflexFilesPresent = runtime.reflexFilesPresent;
        out.reflexSupported = isReflexSupported();
        out.statusMessage = runtime.statusMessage;
    }
    catch (...)
    {
    }
#endif
}

bool initialize() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.initialized || !requested())
    {
        return runtime.initialized;
    }
    try
    {
        const std::wstring directory = findPluginDirectory();
        if (directory.empty())
        {
            runtime.interposerFound = false;
            runtime.statusMessage = "Not installed (optional)";
            sLiveFgUnavailableReason = "Optional Streamline/DLSS binaries not installed";
            LL_INFOS("Firedodo") << "[StreamlineBYO] No user-installed sl.interposer.dll found in "
                                 << wideToUtf8(defaultUserPluginDirectory())
                                 << "; running native D3D12 without DLSS." << LL_ENDL;
            return false;
        }
        runtime.interposerFound = true;
        runtime.activePluginDir = directory;
        std::vector<sl::Feature> features;
        if (const auto init = loadInterposer(directory, features))
        {
            const wchar_t* paths[] = { directory.c_str() };
            sl::Preferences preferences{};
            preferences.numPathsToPlugins = static_cast<uint32_t>(std::size(paths));
            preferences.pathsToPlugins = paths;
            preferences.numFeaturesToLoad = static_cast<uint32_t>(features.size());
            preferences.featuresToLoad = features.data();
            preferences.renderAPI = sl::RenderAPI::eD3D12;
            preferences.engine = sl::EngineType::eCustom;
            preferences.engineVersion = "7.2.5";
            preferences.projectId = "24480451-f00d-421a-ab97-8e6f1f42d2a0";
            preferences.logLevel = sl::LogLevel::eOff;
            preferences.logMessageCallback = logMessage;
            preferences.flags = sl::PreferenceFlags::eDisableCLStateTracking |
                sl::PreferenceFlags::eUseDXGIFactoryProxy | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
            const sl::Result result = init(preferences, sl::kSDKVersion);
            runtime.initialized = result == sl::Result::eOk;
            LL_INFOS("Firedodo") << "[StreamlineBYO] init dir=\"" << wideToUtf8(directory)
                                 << "\" features=" << features.size()
                                 << " result=" << static_cast<int>(result)
                                 << " srFiles=" << (runtime.dlssSrFilesPresent ? 1 : 0)
                                 << " rrFiles=" << (runtime.dlssRrFilesPresent ? 1 : 0)
                                 << " fgFiles=" << (runtime.dlssFgFilesPresent ? 1 : 0)
                                 << " reflexFiles=" << (runtime.reflexFilesPresent ? 1 : 0)
                                 << LL_ENDL;
            if (runtime.initialized)
            {
                sLiveFgUnavailableReason = runtime.dlssFgFilesPresent
                    ? "Waiting for adapter support check"
                    : "sl.dlss_g.dll / nvngx_dlssg.dll not installed";
                updateStatusMessage();
                return true;
            }
            runtime.statusMessage = std::string("Streamline init failed (") + mapStreamlineSupportReason(result) + ")";
            sLiveFgUnavailableReason = mapStreamlineSupportReason(result);
        }
        else
        {
            sLiveFgUnavailableReason = "Streamline BYO DLL verification failed";
        }
    }
    catch (const std::exception& error)
    {
        runtime.statusMessage = "Streamline initialization exception";
        sLiveFgUnavailableReason = "Streamline initialization exception";
        LL_WARNS("Firedodo") << "[StreamlineBYO] runtime initialization error: " << error.what() << LL_ENDL;
    }
    const std::string preservedStatus = runtime.statusMessage;
    const bool preservedInterposer = runtime.interposerFound;
    unload();
    runtime.statusMessage = preservedStatus;
    runtime.interposerFound = preservedInterposer;
    LL_WARNS("Firedodo") << "[StreamlineBYO] falling back to native D3D12 without Streamline" << LL_ENDL;
#endif
    return false;
}

bool supportsAdapter(LUID luid) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.initialized)
    {
        sl::AdapterInfo adapter{};
        adapter.deviceLUID = reinterpret_cast<uint8_t*>(&luid);
        adapter.deviceLUIDSizeInBytes = static_cast<uint32_t>(sizeof(luid));

        auto checkFeature = [&](sl::Feature feat, bool filesPresent, sl::Result& outRes) -> bool {
            if (!filesPresent)
            {
                outRes = sl::Result::eErrorFeatureMissing;
                return false;
            }
            sl::FeatureRequirements req{};
            const auto reqRes = runtime.requirements(feat, req);
            outRes = runtime.supports(feat, adapter);
            return reqRes == sl::Result::eOk &&
                outRes == sl::Result::eOk &&
                (req.flags & sl::FeatureRequirementFlags::eD3D12Supported);
        };

        sl::Result srRes = sl::Result::eErrorFeatureMissing;
        sl::Result rrRes = sl::Result::eErrorFeatureMissing;
        sl::Result fgRes = sl::Result::eErrorFeatureMissing;
        sl::Result reflexRes = sl::Result::eErrorFeatureMissing;
        sl::Result pclRes = sl::Result::eErrorFeatureMissing;

        runtime.dlssSrAdapterSupported = checkFeature(sl::kFeatureDLSS, runtime.dlssSrFilesPresent, srRes);
        runtime.dlssRrAdapterSupported = checkFeature(sl::kFeatureDLSS_RR, runtime.dlssRrFilesPresent, rrRes);
        const bool reflexOk = runtime.reflexFilesPresent &&
            runtime.supports(sl::kFeatureReflex, adapter) == sl::Result::eOk &&
            runtime.supports(sl::kFeaturePCL, adapter) == sl::Result::eOk;
        if (runtime.reflexFilesPresent)
        {
            reflexRes = runtime.supports(sl::kFeatureReflex, adapter);
            pclRes = runtime.supports(sl::kFeaturePCL, adapter);
        }
        runtime.reflexAdapterSupported = reflexOk;

        const bool fgFeatureOk = checkFeature(sl::kFeatureDLSS_G, runtime.dlssFgFilesPresent, fgRes);
        runtime.dlssGAdapterSupported = fgFeatureOk && reflexOk;

        if (runtime.dlssGAdapterSupported)
        {
            sLiveFgUnavailableReason = "";
        }
        else if (!runtime.dlssFgFilesPresent)
        {
            sLiveFgUnavailableReason = "sl.dlss_g.dll / nvngx_dlssg.dll not installed";
        }
        else if (fgRes != sl::Result::eOk)
        {
            sLiveFgUnavailableReason = mapStreamlineSupportReason(fgRes);
        }
        else
        {
            sLiveFgUnavailableReason = "Reflex or PCL unsupported on adapter";
        }

        const bool anySupported =
            runtime.dlssSrAdapterSupported ||
            runtime.dlssRrAdapterSupported ||
            runtime.dlssGAdapterSupported ||
            runtime.reflexAdapterSupported;

        LL_INFOS("Firedodo") << "[StreamlineBYO] adapter high=" << static_cast<uint32_t>(luid.HighPart)
                             << " low=" << luid.LowPart
                             << " dlssSr=" << static_cast<int>(srRes) << "(" << (runtime.dlssSrAdapterSupported ? 1 : 0) << ")"
                             << " dlssRr=" << static_cast<int>(rrRes) << "(" << (runtime.dlssRrAdapterSupported ? 1 : 0) << ")"
                             << " dlssG=" << static_cast<int>(fgRes) << "(" << (runtime.dlssGAdapterSupported ? 1 : 0) << ")"
                             << " reflex=" << static_cast<int>(reflexRes) << " pcl=" << static_cast<int>(pclRes)
                             << " accepted=" << (anySupported ? 1 : 0)
                             << " fgReason=\"" << sLiveFgUnavailableReason << "\"" << LL_ENDL;
        return anySupported;
    }
#else
    (void)luid;
#endif
    return false;
}

Hooks interposerHooks() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.initialized)
    {
        return runtime.hooks;
    }
#endif
    return {};
}

bool registerDevice(ID3D12Device& device) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.initialized)
    {
        const auto registered = runtime.setDevice(&device);
        if (registered == sl::Result::eOk)
        {
            if (runtime.dlssSrAdapterSupported)
            {
                runtime.getDlssOptimalSettings = featureFunction<PFun_slDLSSGetOptimalSettings>(sl::kFeatureDLSS, "slDLSSGetOptimalSettings");
                runtime.getDlssState = featureFunction<PFun_slDLSSGetState>(sl::kFeatureDLSS, "slDLSSGetState");
                runtime.setDlssOptions = featureFunction<PFun_slDLSSSetOptions>(sl::kFeatureDLSS, "slDLSSSetOptions");
                if (!runtime.getDlssOptimalSettings || !runtime.setDlssOptions)
                {
                    runtime.dlssSrAdapterSupported = false;
                }
            }
            if (runtime.dlssRrAdapterSupported)
            {
                runtime.getDlssDOptimalSettings = featureFunction<PFun_slDLSSDGetOptimalSettings>(sl::kFeatureDLSS_RR, "slDLSSDGetOptimalSettings");
                runtime.getDlssDState = featureFunction<PFun_slDLSSDGetState>(sl::kFeatureDLSS_RR, "slDLSSDGetState");
                runtime.setDlssDOptions = featureFunction<PFun_slDLSSDSetOptions>(sl::kFeatureDLSS_RR, "slDLSSDSetOptions");
                if (!runtime.setDlssDOptions)
                {
                    runtime.dlssRrAdapterSupported = false;
                }
            }
            if (runtime.reflexAdapterSupported)
            {
                runtime.setReflexOptions = featureFunction<PFun_slReflexSetOptions>(sl::kFeatureReflex, "slReflexSetOptions");
                runtime.reflexSleep = featureFunction<PFun_slReflexSleep>(sl::kFeatureReflex, "slReflexSleep");
                runtime.getReflexState = featureFunction<PFun_slReflexGetState>(sl::kFeatureReflex, "slReflexGetState");
                runtime.pclMarker = featureFunction<PFun_slPCLSetMarker>(sl::kFeaturePCL, "slPCLSetMarker");
                if (!runtime.setReflexOptions || !runtime.reflexSleep || !runtime.getReflexState || !runtime.pclMarker)
                {
                    runtime.reflexAdapterSupported = false;
                }
            }
            if (runtime.dlssGAdapterSupported)
            {
                runtime.setFrameGenOptions = featureFunction<PFun_slDLSSGSetOptions>(sl::kFeatureDLSS_G, "slDLSSGSetOptions");
                runtime.getFrameGenState = featureFunction<PFun_slDLSSGGetState>(sl::kFeatureDLSS_G, "slDLSSGGetState");
                if (!runtime.setFrameGenOptions || !runtime.getFrameGenState || !runtime.reflexAdapterSupported)
                {
                    runtime.dlssGAdapterSupported = false;
                }
            }
        }
        const bool anyResolved = registered == sl::Result::eOk &&
            (runtime.dlssSrAdapterSupported || runtime.dlssRrAdapterSupported ||
             runtime.dlssGAdapterSupported || runtime.reflexAdapterSupported);
        const auto native = nativeInterface(&device);
        runtime.deviceRegistered = anyResolved && static_cast<bool>(native.reference);
        updateStatusMessage();
        LL_INFOS("Firedodo") << "[StreamlineBYO] register device result=" << static_cast<int>(registered)
                             << " sr=" << (runtime.dlssSrAdapterSupported ? 1 : 0)
                             << " rr=" << (runtime.dlssRrAdapterSupported ? 1 : 0)
                             << " fg=" << (runtime.dlssGAdapterSupported ? 1 : 0)
                             << " reflex=" << (runtime.reflexAdapterSupported ? 1 : 0)
                             << " deviceProxy=" << (native.get() != &device)
                             << " nativeDeviceAcquired=" << static_cast<bool>(native.reference)
                             << " status=\"" << runtime.statusMessage << "\"" << LL_ENDL;
        return runtime.deviceRegistered;
    }
#else
    (void)device;
#endif
    return false;
}

bool isDlssSrSupported() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return runtime.initialized &&
           runtime.deviceRegistered &&
           runtime.dlssSrAdapterSupported &&
           runtime.setDlssOptions != nullptr &&
           runtime.evaluateFeature != nullptr &&
           !runtime.dlssSrFailed;
#else
    return false;
#endif
}

bool isDlssRrSupported() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return runtime.initialized &&
           runtime.deviceRegistered &&
           runtime.dlssRrAdapterSupported &&
           runtime.setDlssDOptions != nullptr &&
           runtime.evaluateFeature != nullptr &&
           !runtime.dlssRrFailed;
#else
    return false;
#endif
}

bool isDlssSrInRetryCooldown() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return !runtime.dlssSrFailed &&
           runtime.dlssSrRetryNotBeforeTick != 0u &&
           GetTickCount64() < runtime.dlssSrRetryNotBeforeTick;
#else
    return false;
#endif
}

bool isDlssRrInRetryCooldown() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return !runtime.dlssRrFailed &&
           runtime.dlssRrRetryNotBeforeTick != 0u &&
           GetTickCount64() < runtime.dlssRrRetryNotBeforeTick;
#else
    return false;
#endif
}

bool hasDlssRrPendingRetryReady() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return !runtime.dlssRrFailed &&
           runtime.dlssRrRetryNotBeforeTick != 0u &&
           GetTickCount64() >= runtime.dlssRrRetryNotBeforeTick;
#else
    return false;
#endif
}

bool isDlssRrPermanentlyFailed() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return runtime.dlssRrFailed;
#else
    return false;
#endif
}

void resetDlssSrFault() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    runtime.dlssSrFailed = false;
    runtime.dlssSrTransientFailures = 0u;
    runtime.dlssSrHealthyFrames = 0u;
    runtime.dlssSrRetryNotBeforeTick = 0u;
    runtime.dlssSrActive = false;
#endif
}

void resetDlssRrFault() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    runtime.dlssRrFailed = false;
    runtime.dlssRrTransientFailures = 0u;
    runtime.dlssRrHealthyFrames = 0u;
    runtime.dlssRrRetryNotBeforeTick = 0u;
    runtime.dlssRrTransparencyHintSupported = true;
    runtime.dlssRrLoggedTransHintActive = false;
    runtime.dlssRrSssGuideSupported = true;
    runtime.dlssRrLoggedSssGuideActive = false;
    runtime.dlssRrActive = false;
#endif
}

bool isReflexSupported() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return runtime.initialized &&
           runtime.deviceRegistered &&
           runtime.reflexAdapterSupported &&
           runtime.setReflexOptions != nullptr &&
           runtime.reflexSleep != nullptr &&
           runtime.getReflexState != nullptr &&
           runtime.pclMarker != nullptr;
#else
    return false;
#endif
}

bool queryDlssOptimalSettings(
    int dlssMode,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    std::uint32_t& outRenderWidth,
    std::uint32_t& outRenderHeight,
    float& outSharpness,
    std::uint32_t* outLeastWidth,
    std::uint32_t* outLeastHeight) noexcept
{
    outSharpness = 0.0f;
    if (outLeastWidth) *outLeastWidth = 0u;
    if (outLeastHeight) *outLeastHeight = 0u;
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (!isDlssSrSupported() || !runtime.getDlssOptimalSettings || outputWidth < 64u || outputHeight < 64u)
    {
        return false;
    }
    const sl::DLSSMode slMode = mapDlssMode(dlssMode);
    if (slMode == sl::DLSSMode::eOff)
    {
        return false;
    }
    sl::DLSSOptions opts{};
    opts.mode = slMode;
    opts.outputWidth = outputWidth;
    opts.outputHeight = outputHeight;
    opts.colorBuffersHDR = sl::Boolean::eTrue;
    sl::DLSSOptimalSettings settings{};
    if (runtime.getDlssOptimalSettings(opts, settings) == sl::Result::eOk &&
        settings.optimalRenderWidth >= 64u && settings.optimalRenderHeight >= 64u &&
        settings.optimalRenderWidth <= outputWidth && settings.optimalRenderHeight <= outputHeight)
    {
        outRenderWidth = std::min(outputWidth, std::max(64u, settings.optimalRenderWidth & ~1u));
        outRenderHeight = std::min(outputHeight, std::max(64u, settings.optimalRenderHeight & ~1u));
        outSharpness = std::isfinite(settings.optimalSharpness) ? settings.optimalSharpness : 0.0f;
        if (outLeastWidth && outLeastHeight &&
            settings.renderWidthMin >= 64u && settings.renderHeightMin >= 64u &&
            settings.renderWidthMin < outRenderWidth && settings.renderHeightMin < outRenderHeight)
        {
            *outLeastWidth = settings.renderWidthMin;
            *outLeastHeight = settings.renderHeightMin;
        }
        return true;
    }
#else
    (void)dlssMode;
    (void)outputWidth;
    (void)outputHeight;
    (void)outRenderWidth;
    (void)outRenderHeight;
#endif
    return false;
}

std::uint64_t queryDlssVramUsageBytes() noexcept
{
    return sStreamlineDlssVramBytes.load(std::memory_order_relaxed);
}

bool hasAllocatedDlssSrResources() noexcept
{
    return runtime.dlssSrResourcesAllocated || runtime.dlssSrActive;
}

bool hasAllocatedDlssRrResources() noexcept
{
    return runtime.dlssRrResourcesAllocated || runtime.dlssRrActive;
}

void disableDlssSr(bool freeResources) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    const sl::ViewportHandle viewport{0u};
    if (runtime.initialized && runtime.setDlssOptions && (runtime.dlssSrActive || runtime.dlssSrResourcesAllocated))
    {
        sl::DLSSOptions opts{};
        opts.mode = sl::DLSSMode::eOff;
        (void)runtime.setDlssOptions(viewport, opts);
    }
    if (freeResources && runtime.initialized && runtime.freeFeatureResources &&
        (runtime.dlssSrActive || runtime.dlssSrResourcesAllocated || runtime.dlssSrOutputWidth != 0u))
    {
        (void)runtime.freeFeatureResources(sl::kFeatureDLSS, viewport);
        runtime.dlssSrResourcesAllocated = false;
    }
    runtime.dlssSrActive = false;
    runtime.dlssSrMode = 0;
    runtime.dlssSrOutputWidth = 0u;
    runtime.dlssSrOutputHeight = 0u;
    refreshDlssVramUsageLocked();
#else
    (void)freeResources;
#endif
}

void disableDlssRr(bool freeResources) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    const sl::ViewportHandle viewport{0u};
    if (runtime.initialized && runtime.setDlssDOptions && (runtime.dlssRrActive || runtime.dlssRrResourcesAllocated))
    {
        sl::DLSSDOptions opts{};
        opts.mode = sl::DLSSMode::eOff;
        (void)runtime.setDlssDOptions(viewport, opts);
    }
    if (freeResources && runtime.initialized && runtime.freeFeatureResources &&
        (runtime.dlssRrActive || runtime.dlssRrResourcesAllocated))
    {
        (void)runtime.freeFeatureResources(sl::kFeatureDLSS_RR, viewport);
        runtime.dlssRrResourcesAllocated = false;
    }
    runtime.dlssRrActive = false;
    refreshDlssVramUsageLocked();
#else
    (void)freeResources;
#endif
}

bool evaluateDlssSr(const DlssSrEvalParams& params) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (!isDlssSrSupported() || isDlssSrInRetryCooldown() ||
        !params.cmdList || !params.worldHdrInput || !params.worldHdrOutput ||
        !params.depthInput || !params.velocityInput ||
        params.worldHdrInput == params.worldHdrOutput ||
        params.renderWidth < 64u || params.renderHeight < 64u ||
        params.outputWidth < params.renderWidth || params.outputHeight < params.renderHeight)
    {
        return false;
    }

    const sl::DLSSMode slMode = mapDlssMode(params.dlssMode);
    if (slMode == sl::DLSSMode::eOff)
    {
        return false;
    }

    sl::FrameToken* const token = acquireEvalFrameToken();
    if (!token)
    {
        return false;
    }

    const sl::ViewportHandle viewport{0u};
    const bool useAutoExposure = (params.exposureInput == nullptr);
    const float safeExpScale = (std::isfinite(params.exposureScale) && params.exposureScale > 0.0f)
        ? std::clamp(params.exposureScale, 0.05f, 16.0f)
        : 1.0f;

    const bool optsChanged =
        !runtime.dlssSrActive ||
        runtime.dlssSrMode != params.dlssMode ||
        runtime.dlssSrOutputWidth != params.outputWidth ||
        runtime.dlssSrOutputHeight != params.outputHeight ||
        runtime.dlssSrPreset != params.renderPreset ||
        runtime.dlssSrUseAutoExposure != useAutoExposure ||
        std::fabs(runtime.dlssSrExposureScale - safeExpScale) > 1e-4f;

    if (optsChanged)
    {
        sl::DLSSOptions opts{};
        opts.mode = slMode;
        opts.outputWidth = params.outputWidth;
        opts.outputHeight = params.outputHeight;
        opts.preExposure = 1.0f;
        opts.exposureScale = safeExpScale;
        opts.colorBuffersHDR = sl::Boolean::eTrue;
        opts.useAutoExposure = useAutoExposure ? sl::Boolean::eTrue : sl::Boolean::eFalse;
        opts.dlaaPreset = resolveDlssPreset(params.renderPreset, sl::DLSSPreset::ePresetK);
        opts.ultraQualityPreset = resolveDlssPreset(params.renderPreset, sl::DLSSPreset::ePresetK);
        opts.qualityPreset = resolveDlssPreset(params.renderPreset, sl::DLSSPreset::ePresetK);
        opts.balancedPreset = resolveDlssPreset(params.renderPreset, sl::DLSSPreset::ePresetK);
        opts.performancePreset = resolveDlssPreset(params.renderPreset, sl::DLSSPreset::ePresetM);
        opts.ultraPerformancePreset = resolveDlssPreset(params.renderPreset, sl::DLSSPreset::ePresetL);

        const sl::Result optRes = runtime.setDlssOptions(viewport, opts);
        if (optRes != sl::Result::eOk && optRes != sl::Result::eWarnOutOfVRAM)
        {
            constexpr std::uint32_t kMaxDlssSrTransientRetries = 3u;
            runtime.dlssSrHealthyFrames = 0u;
            ++runtime.dlssSrTransientFailures;
            if (runtime.dlssSrTransientFailures > kMaxDlssSrTransientRetries)
            {
                runtime.dlssSrFailed = true;
                runtime.dlssSrRetryNotBeforeTick = 0u;
            }
            else
            {
                runtime.dlssSrRetryNotBeforeTick =
                    GetTickCount64() + 5000ULL * static_cast<std::uint64_t>(runtime.dlssSrTransientFailures);
            }
            LL_WARNS("Firedodo") << "[StreamlineDLSS] slDLSSSetOptions failed result="
                                 << static_cast<int>(optRes)
                                 << " attempt=" << runtime.dlssSrTransientFailures
                                 << (runtime.dlssSrFailed ? " (disabled)" : " (will retry)") << LL_ENDL;
            disableDlssSr(false);
            return false;
        }
        runtime.dlssSrActive = true;
        runtime.dlssSrResourcesAllocated = true;
        runtime.dlssSrMode = params.dlssMode;
        runtime.dlssSrOutputWidth = params.outputWidth;
        runtime.dlssSrOutputHeight = params.outputHeight;
        runtime.dlssSrPreset = params.renderPreset;
        runtime.dlssSrUseAutoExposure = useAutoExposure;
        runtime.dlssSrExposureScale = safeExpScale;
        refreshDlssVramUsageLocked();
    }

    sl::Constants constants{};
    fillDlssCameraConstants(params.camera, params.renderWidth, params.renderHeight, constants);
    const sl::Result constRes = setFrameConstantsOnce(constants, *token, viewport);
    if (constRes != sl::Result::eOk)
    {
        LL_WARNS_ONCE("Firedodo") << "[StreamlineDLSS] slSetConstants failed result="
                                  << static_cast<int>(constRes) << LL_ENDL;
        return false;
    }

    D3D12_RESOURCE_BARRIER preBarriers[7]{};
    UINT preCount = 0u;
    appendUniqueSlBarrier(preBarriers, preCount, 7u, params.worldHdrInput,
        params.worldHdrInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueSlBarrier(preBarriers, preCount, 7u, params.depthInput,
        params.depthInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueSlBarrier(preBarriers, preCount, 7u, params.velocityInput,
        params.velocityInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (params.reactiveMaskInput)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 7u, params.reactiveMaskInput,
            params.reactiveMaskInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (params.exposureInput)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 7u, params.exposureInput,
            params.exposureInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    const UINT inputPreCount = preCount;
    if (params.worldHdrOutputStateBefore != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 7u, params.worldHdrOutput,
            params.worldHdrOutputStateBefore, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    else if (preCount < 7u)
    {
        D3D12_RESOURCE_BARRIER& uavPre = preBarriers[preCount++];
        uavPre = {};
        uavPre.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavPre.UAV.pResource = params.worldHdrOutput;
    }
    if (preCount > 0u)
    {
        params.cmdList->ResourceBarrier(preCount, preBarriers);
    }

    const sl::Extent renderExtent{0u, 0u, params.renderWidth, params.renderHeight};
    const sl::Extent outputExtent{0u, 0u, params.outputWidth, params.outputHeight};
    const sl::Extent exposureExtent{0u, 0u, 1u, 1u};
    sl::Resource resColorIn{sl::ResourceType::eTex2d, params.worldHdrInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resColorOut{sl::ResourceType::eTex2d, params.worldHdrOutput, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
    sl::Resource resDepth{sl::ResourceType::eTex2d, params.depthInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resMvec{sl::ResourceType::eTex2d, params.velocityInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resReactive{sl::ResourceType::eTex2d, params.reactiveMaskInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resExposure{sl::ResourceType::eTex2d, params.exposureInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};

    constexpr auto life = sl::ResourceLifecycle::eValidUntilEvaluate;
    sl::ResourceTag tagColorIn{&resColorIn, sl::kBufferTypeScalingInputColor, life, &renderExtent};
    sl::ResourceTag tagColorOut{&resColorOut, sl::kBufferTypeScalingOutputColor, life, &outputExtent};
    sl::ResourceTag tagDepth{&resDepth, sl::kBufferTypeDepth, life, &renderExtent};
    sl::ResourceTag tagMvec{&resMvec, sl::kBufferTypeMotionVectors, life, &renderExtent};
    sl::ResourceTag tagReactive{&resReactive, sl::kBufferTypeBiasCurrentColorHint, life, &renderExtent};
    sl::ResourceTag tagExposure{&resExposure, sl::kBufferTypeExposure, life, &exposureExtent};

    const sl::BaseStructure* inputs[8]{};
    std::uint32_t numInputs = 0u;
    inputs[numInputs++] = &viewport;
    inputs[numInputs++] = &tagColorIn;
    inputs[numInputs++] = &tagColorOut;
    inputs[numInputs++] = &tagDepth;
    inputs[numInputs++] = &tagMvec;
    if (params.reactiveMaskInput) inputs[numInputs++] = &tagReactive;
    if (params.exposureInput) inputs[numInputs++] = &tagExposure;

    const sl::Result evalRes = runtime.evaluateFeature(
        sl::kFeatureDLSS, *token, inputs, numInputs, params.cmdList);
    // Streamline returns eWarnOutOfVRAM (39) as a non-fatal warning when VRAM is tight while still
    // recording the DLSS compute pass onto params.cmdList (matching slDLSSSetOptions & sl.dlss_g).
    const bool evalOk = (evalRes == sl::Result::eOk || evalRes == sl::Result::eWarnOutOfVRAM);
    if (evalRes == sl::Result::eWarnOutOfVRAM)
    {
        const std::uint64_t nowTick = GetTickCount64();
        if (runtime.dlssSrLastVramWarnTick == 0u || (nowTick - runtime.dlssSrLastVramWarnTick) >= 10000ULL)
        {
            runtime.dlssSrLastVramWarnTick = nowTick;
            LL_WARNS("Firedodo") << "[StreamlineDLSS] slEvaluateFeature(kFeatureDLSS) returned eWarnOutOfVRAM (39); keeping DLSS active." << LL_ENDL;
        }
    }

    D3D12_RESOURCE_BARRIER postBarriers[7]{};
    UINT postCount = 0u;
    for (UINT i = 0u; i < inputPreCount && postCount < 6u; ++i)
    {
        const D3D12_RESOURCE_BARRIER& pb = preBarriers[i];
        if (pb.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !pb.Transition.pResource) continue;
        D3D12_RESOURCE_BARRIER& rev = postBarriers[postCount++];
        rev = pb;
        rev.Transition.StateBefore = pb.Transition.StateAfter;
        rev.Transition.StateAfter = pb.Transition.StateBefore;
    }
    const D3D12_RESOURCE_STATES targetOutState =
        evalOk ? params.worldHdrOutputStateAfter : params.worldHdrOutputStateBefore;
    if (targetOutState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        D3D12_RESOURCE_BARRIER& outPost = postBarriers[postCount++];
        outPost = {};
        outPost.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        outPost.Transition.pResource = params.worldHdrOutput;
        outPost.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        outPost.Transition.StateAfter = targetOutState;
        outPost.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }
    else
    {
        D3D12_RESOURCE_BARRIER& outUav = postBarriers[postCount++];
        outUav = {};
        outUav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        outUav.UAV.pResource = params.worldHdrOutput;
    }
    if (postCount > 0u)
    {
        params.cmdList->ResourceBarrier(postCount, postBarriers);
    }

    if (!evalOk)
    {
        constexpr std::uint32_t kMaxDlssSrTransientRetries = 3u;
        runtime.dlssSrHealthyFrames = 0u;
        ++runtime.dlssSrTransientFailures;
        if (runtime.dlssSrTransientFailures > kMaxDlssSrTransientRetries)
        {
            runtime.dlssSrFailed = true;
            runtime.dlssSrRetryNotBeforeTick = 0u;
        }
        else
        {
            runtime.dlssSrRetryNotBeforeTick =
                GetTickCount64() + 5000ULL * static_cast<std::uint64_t>(runtime.dlssSrTransientFailures);
        }
        LL_WARNS("Firedodo") << "[StreamlineDLSS] slEvaluateFeature(kFeatureDLSS) failed result="
                             << static_cast<int>(evalRes)
                             << " attempt=" << runtime.dlssSrTransientFailures
                             << (runtime.dlssSrFailed ? " (disabled)" : " (will retry)") << LL_ENDL;
        disableDlssSr(false);
        return false;
    }
    runtime.dlssSrRetryNotBeforeTick = 0u;
    if (runtime.dlssSrTransientFailures > 0u && ++runtime.dlssSrHealthyFrames >= 30u)
    {
        runtime.dlssSrTransientFailures = 0u;
        runtime.dlssSrHealthyFrames = 0u;
    }
    return true;
#else
    (void)params;
    return false;
#endif
}

bool evaluateDlssRr(const DlssRrEvalParams& params) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (!isDlssRrSupported() || isDlssRrInRetryCooldown() ||
        !params.cmdList || !params.worldHdrInput || !params.worldHdrOutput ||
        !params.depthInput || !params.velocityInput ||
        !params.diffuseAlbedoGuide || !params.specularAlbedoGuide || !params.normalRoughnessGuide ||
        params.worldHdrInput == params.worldHdrOutput ||
        params.renderWidth < 64u || params.renderHeight < 64u ||
        params.outputWidth < params.renderWidth || params.outputHeight < params.renderHeight)
    {
        return false;
    }

    const sl::DLSSMode slMode = mapDlssMode(params.dlssMode);
    if (slMode == sl::DLSSMode::eOff)
    {
        return false;
    }

    sl::FrameToken* const token = acquireEvalFrameToken();
    if (!token)
    {
        return false;
    }

    const sl::ViewportHandle viewport{0u};
    const float safeExpScale = (std::isfinite(params.exposureScale) && params.exposureScale > 0.0f)
        ? std::clamp(params.exposureScale, 0.05f, 16.0f)
        : 1.0f;

    sl::DLSSDOptions opts{};
    opts.mode = slMode;
    opts.outputWidth = params.outputWidth;
    opts.outputHeight = params.outputHeight;
    opts.sharpness = 0.0f;
    opts.preExposure = 1.0f;
    opts.exposureScale = safeExpScale;
    opts.colorBuffersHDR = sl::Boolean::eTrue;
    opts.normalRoughnessMode = sl::DLSSDNormalRoughnessMode::ePacked;
    const sl::DLSSDPreset rrPreset = resolveDlssDPreset(params.renderPreset, sl::DLSSDPreset::eDefault);
    static std::uint32_t sLastLoggedRrPreset = 0xFFFFFFFFu;
    if (sLastLoggedRrPreset != params.renderPreset)
    {
        sLastLoggedRrPreset = params.renderPreset;
        LL_INFOS("Firedodo") << "[StreamlineDLSSRR] setting renderPreset=" << params.renderPreset
                             << " dlssDPreset=" << static_cast<std::uint32_t>(rrPreset)
                             << " mode=" << static_cast<int>(slMode)
                             << " render=" << params.renderWidth << "x" << params.renderHeight
                             << " out=" << params.outputWidth << "x" << params.outputHeight
                             << " hitDist=" << (params.hitDistanceGuide ? 1 : 0)
                             << " expTex=" << (params.exposureInput ? 1 : 0)
                             << " reactTex=" << (params.reactiveMaskInput ? 1 : 0)
                             << " expScale=" << safeExpScale << LL_ENDL;
    }
    opts.dlaaPreset = rrPreset;
    opts.qualityPreset = rrPreset;
    opts.balancedPreset = rrPreset;
    opts.performancePreset = rrPreset;
    opts.ultraPerformancePreset = rrPreset;
    opts.ultraQualityPreset = rrPreset;
    if (params.hasWorldToViewRowVec)
    {
        for (std::uint32_t r = 0u; r < 4u; ++r)
        {
            opts.worldToCameraView.setRow(r, {
                params.worldToViewRowVec[r * 4u + 0u],
                params.worldToViewRowVec[r * 4u + 1u],
                params.worldToViewRowVec[r * 4u + 2u],
                params.worldToViewRowVec[r * 4u + 3u]});
        }
        sl::matrixFullInvert(opts.cameraViewToWorld, opts.worldToCameraView);
    }
    else
    {
        opts.worldToCameraView.setRow(0u, {1.f, 0.f, 0.f, 0.f});
        opts.worldToCameraView.setRow(1u, {0.f, 1.f, 0.f, 0.f});
        opts.worldToCameraView.setRow(2u, {0.f, 0.f, 1.f, 0.f});
        opts.worldToCameraView.setRow(3u, {0.f, 0.f, 0.f, 1.f});
        opts.cameraViewToWorld = opts.worldToCameraView;
    }

    const sl::Result optRes = runtime.setDlssDOptions(viewport, opts);
    if (optRes != sl::Result::eOk && optRes != sl::Result::eWarnOutOfVRAM)
    {
        constexpr std::uint32_t kMaxDlssRrTransientRetries = 3u;
        runtime.dlssRrHealthyFrames = 0u;
        ++runtime.dlssRrTransientFailures;
        if (runtime.dlssRrTransientFailures > kMaxDlssRrTransientRetries)
        {
            runtime.dlssRrFailed = true;
            runtime.dlssRrRetryNotBeforeTick = 0u;
        }
        else
        {
            runtime.dlssRrRetryNotBeforeTick =
                GetTickCount64() + 5000ULL * static_cast<std::uint64_t>(runtime.dlssRrTransientFailures);
        }
        LL_WARNS("Firedodo") << "[StreamlineDLSSRR] slDLSSDSetOptions failed result="
                             << static_cast<int>(optRes)
                             << " attempt=" << runtime.dlssRrTransientFailures
                             << (runtime.dlssRrFailed ? " (disabled)" : " (will retry)") << LL_ENDL;
        disableDlssRr(false);
        return false;
    }
    const bool rrWasActive = runtime.dlssRrActive;
    runtime.dlssRrActive = true;
    runtime.dlssRrResourcesAllocated = true;
    if (!rrWasActive)
    {
        refreshDlssVramUsageLocked();
    }

    sl::Constants constants{};
    fillDlssCameraConstants(params.camera, params.renderWidth, params.renderHeight, constants);
    if (!rrWasActive)
    {
        constants.reset = sl::Boolean::eTrue;
    }
    const sl::Result constRes = setFrameConstantsOnce(constants, *token, viewport);
    if (constRes != sl::Result::eOk)
    {
        LL_WARNS_ONCE("Firedodo") << "[StreamlineDLSSRR] slSetConstants failed result="
                                  << static_cast<int>(constRes) << LL_ENDL;
        return false;
    }

    ID3D12Resource* const transHintTex =
        runtime.dlssRrTransparencyHintSupported ? params.transparencyHintInput : nullptr;
    ID3D12Resource* const sssGuideTex =
        runtime.dlssRrSssGuideSupported ? params.sssGuideInput : nullptr;

    D3D12_RESOURCE_BARRIER preBarriers[10]{};
    UINT preCount = 0u;
    appendUniqueSlBarrier(preBarriers, preCount, 10u, params.worldHdrInput,
        params.worldHdrInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueSlBarrier(preBarriers, preCount, 10u, params.depthInput,
        params.depthInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueSlBarrier(preBarriers, preCount, 10u, params.velocityInput,
        params.velocityInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (params.reactiveMaskInput)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 10u, params.reactiveMaskInput,
            params.reactiveMaskInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (transHintTex)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 10u, transHintTex,
            params.transparencyHintInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (sssGuideTex)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 10u, sssGuideTex,
            params.sssGuideInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (params.exposureInput)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 10u, params.exposureInput,
            params.exposureInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    const UINT inputPreCount = preCount;
    if (params.worldHdrOutputStateBefore != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        appendUniqueSlBarrier(preBarriers, preCount, 10u, params.worldHdrOutput,
            params.worldHdrOutputStateBefore, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    else if (preCount < 10u)
    {
        D3D12_RESOURCE_BARRIER& uavPre = preBarriers[preCount++];
        uavPre = {};
        uavPre.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavPre.UAV.pResource = params.worldHdrOutput;
    }
    if (preCount > 0u)
    {
        params.cmdList->ResourceBarrier(preCount, preBarriers);
    }

    const sl::Extent renderExtent{0u, 0u, params.renderWidth, params.renderHeight};
    const sl::Extent outputExtent{0u, 0u, params.outputWidth, params.outputHeight};
    const sl::Extent exposureExtent{0u, 0u, 1u, 1u};
    sl::Resource resColorIn{sl::ResourceType::eTex2d, params.worldHdrInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resColorOut{sl::ResourceType::eTex2d, params.worldHdrOutput, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
    sl::Resource resDepth{sl::ResourceType::eTex2d, params.depthInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resMvec{sl::ResourceType::eTex2d, params.velocityInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resAlbedo{sl::ResourceType::eTex2d, params.diffuseAlbedoGuide, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resSpecAlbedo{sl::ResourceType::eTex2d, params.specularAlbedoGuide, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resNormRough{sl::ResourceType::eTex2d, params.normalRoughnessGuide, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resHitDist{sl::ResourceType::eTex2d, params.hitDistanceGuide, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resReactive{sl::ResourceType::eTex2d, params.reactiveMaskInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resTransHint{sl::ResourceType::eTex2d, transHintTex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resSssGuide{sl::ResourceType::eTex2d, sssGuideTex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    sl::Resource resExposure{sl::ResourceType::eTex2d, params.exposureInput, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};

    constexpr auto life = sl::ResourceLifecycle::eValidUntilEvaluate;
    sl::ResourceTag tagColorIn{&resColorIn, sl::kBufferTypeScalingInputColor, life, &renderExtent};
    sl::ResourceTag tagColorOut{&resColorOut, sl::kBufferTypeScalingOutputColor, life, &outputExtent};
    sl::ResourceTag tagDepth{&resDepth, sl::kBufferTypeDepth, life, &renderExtent};
    sl::ResourceTag tagMvec{&resMvec, sl::kBufferTypeMotionVectors, life, &renderExtent};
    sl::ResourceTag tagAlbedo{&resAlbedo, sl::kBufferTypeAlbedo, life, &renderExtent};
    sl::ResourceTag tagSpecAlbedo{&resSpecAlbedo, sl::kBufferTypeSpecularAlbedo, life, &renderExtent};
    sl::ResourceTag tagNormRough{&resNormRough, sl::kBufferTypeNormalRoughness, life, &renderExtent};
    sl::ResourceTag tagHitDist{&resHitDist, sl::kBufferTypeSpecularHitDistance, life, &renderExtent};
    sl::ResourceTag tagReactive{&resReactive, sl::kBufferTypeBiasCurrentColorHint, life, &renderExtent};
    sl::ResourceTag tagTransHint{&resTransHint, sl::kBufferTypeTransparencyHint, life, &renderExtent};
    sl::ResourceTag tagSssGuide{&resSssGuide, sl::kBufferTypeScreenSpaceSubsurfaceScatteringGuide, life, &renderExtent};
    sl::ResourceTag tagExposure{&resExposure, sl::kBufferTypeExposure, life, &exposureExtent};

    const sl::BaseStructure* inputs[14]{};
    std::uint32_t numInputs = 0u;
    inputs[numInputs++] = &viewport;
    inputs[numInputs++] = &tagColorIn;
    inputs[numInputs++] = &tagColorOut;
    inputs[numInputs++] = &tagDepth;
    inputs[numInputs++] = &tagMvec;
    inputs[numInputs++] = &tagAlbedo;
    inputs[numInputs++] = &tagSpecAlbedo;
    inputs[numInputs++] = &tagNormRough;
    if (params.hitDistanceGuide) inputs[numInputs++] = &tagHitDist;
    if (params.reactiveMaskInput) inputs[numInputs++] = &tagReactive;
    if (params.exposureInput) inputs[numInputs++] = &tagExposure;
    const std::uint32_t baseNumInputs = numInputs;
    if (transHintTex) inputs[numInputs++] = &tagTransHint;
    const std::uint32_t withTransNumInputs = numInputs;
    if (sssGuideTex) inputs[numInputs++] = &tagSssGuide;

    sl::Result evalRes = runtime.evaluateFeature(
        sl::kFeatureDLSS_RR, *token, inputs, numInputs, params.cmdList);
    auto isRrEvalAcceptable = [](sl::Result r) noexcept -> bool {
        return r == sl::Result::eOk || r == sl::Result::eWarnOutOfVRAM;
    };
    if (sssGuideTex && !isRrEvalAcceptable(evalRes))
    {
        runtime.dlssRrSssGuideSupported = false;
        LL_WARNS("Firedodo") << "[StreamlineDLSSRR] kBufferTypeScreenSpaceSubsurfaceScatteringGuide rejected (result="
                             << static_cast<int>(evalRes) << "), disabling for session and retrying." << LL_ENDL;
        evalRes = runtime.evaluateFeature(
            sl::kFeatureDLSS_RR, *token, inputs, withTransNumInputs, params.cmdList);
    }
    else if (sssGuideTex && isRrEvalAcceptable(evalRes) && !runtime.dlssRrLoggedSssGuideActive)
    {
        runtime.dlssRrLoggedSssGuideActive = true;
        LL_INFOS("Firedodo") << "[StreamlineDLSSRR] kBufferTypeScreenSpaceSubsurfaceScatteringGuide active." << LL_ENDL;
    }
    if (transHintTex && !isRrEvalAcceptable(evalRes))
    {
        runtime.dlssRrTransparencyHintSupported = false;
        LL_WARNS("Firedodo") << "[StreamlineDLSSRR] kBufferTypeTransparencyHint rejected (result="
                             << static_cast<int>(evalRes) << "), disabling for session and retrying." << LL_ENDL;
        evalRes = runtime.evaluateFeature(
            sl::kFeatureDLSS_RR, *token, inputs, baseNumInputs, params.cmdList);
    }
    else if (transHintTex && isRrEvalAcceptable(evalRes) && !runtime.dlssRrLoggedTransHintActive)
    {
        runtime.dlssRrLoggedTransHintActive = true;
        LL_INFOS("Firedodo") << "[StreamlineDLSSRR] kBufferTypeTransparencyHint active." << LL_ENDL;
    }
    const bool evalOk = isRrEvalAcceptable(evalRes);
    if (evalRes == sl::Result::eWarnOutOfVRAM)
    {
        const std::uint64_t nowTick = GetTickCount64();
        if (runtime.dlssRrLastVramWarnTick == 0u || (nowTick - runtime.dlssRrLastVramWarnTick) >= 10000ULL)
        {
            runtime.dlssRrLastVramWarnTick = nowTick;
            LL_WARNS("Firedodo") << "[StreamlineDLSSRR] slEvaluateFeature(kFeatureDLSS_RR) returned eWarnOutOfVRAM (39); keeping DLSS-RR active." << LL_ENDL;
        }
    }

    D3D12_RESOURCE_BARRIER postBarriers[10]{};
    UINT postCount = 0u;
    for (UINT i = 0u; i < inputPreCount && postCount < 9u; ++i)
    {
        const D3D12_RESOURCE_BARRIER& pb = preBarriers[i];
        if (pb.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !pb.Transition.pResource) continue;
        D3D12_RESOURCE_BARRIER& rev = postBarriers[postCount++];
        rev = pb;
        rev.Transition.StateBefore = pb.Transition.StateAfter;
        rev.Transition.StateAfter = pb.Transition.StateBefore;
    }
    const D3D12_RESOURCE_STATES targetOutState =
        evalOk ? params.worldHdrOutputStateAfter : params.worldHdrOutputStateBefore;
    if (targetOutState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        D3D12_RESOURCE_BARRIER& outPost = postBarriers[postCount++];
        outPost = {};
        outPost.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        outPost.Transition.pResource = params.worldHdrOutput;
        outPost.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        outPost.Transition.StateAfter = targetOutState;
        outPost.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }
    else
    {
        D3D12_RESOURCE_BARRIER& outUav = postBarriers[postCount++];
        outUav = {};
        outUav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        outUav.UAV.pResource = params.worldHdrOutput;
    }
    if (postCount > 0u)
    {
        params.cmdList->ResourceBarrier(postCount, postBarriers);
    }

    if (!evalOk)
    {
        constexpr std::uint32_t kMaxDlssRrTransientRetries = 3u;
        runtime.dlssRrHealthyFrames = 0u;
        ++runtime.dlssRrTransientFailures;
        if (runtime.dlssRrTransientFailures > kMaxDlssRrTransientRetries)
        {
            runtime.dlssRrFailed = true;
            runtime.dlssRrRetryNotBeforeTick = 0u;
        }
        else
        {
            runtime.dlssRrRetryNotBeforeTick =
                GetTickCount64() + 5000ULL * static_cast<std::uint64_t>(runtime.dlssRrTransientFailures);
        }
        LL_WARNS("Firedodo") << "[StreamlineDLSSRR] slEvaluateFeature(kFeatureDLSS_RR) failed result="
                             << static_cast<int>(evalRes)
                             << " attempt=" << runtime.dlssRrTransientFailures
                             << (runtime.dlssRrFailed ? " (disabled)" : " (will retry)") << LL_ENDL;
        disableDlssRr(false);
        return false;
    }
    runtime.dlssRrRetryNotBeforeTick = 0u;
    if (runtime.dlssRrTransientFailures > 0u && ++runtime.dlssRrHealthyFrames >= 30u)
    {
        runtime.dlssRrTransientFailures = 0u;
        runtime.dlssRrHealthyFrames = 0u;
    }
    return true;
#else
    (void)params;
    return false;
#endif
}

bool bindReflexSwapChain(IDXGISwapChain3& chain) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.initialized && runtime.setReflexOptions && runtime.reflexSleep &&
        runtime.getReflexState && runtime.pclMarker && runtime.getNewFrameToken)
    {
        if (runtime.reflexSwapChain == &chain)
        {
            return true;
        }
        unbindReflexSwapChain();
        const auto native = nativeInterface(&chain);
        if (native.reference && native.get() != &chain)
        {
            runtime.reflexSwapChain = &chain;
            runtime.firstSwapChainFrameIndex = runtime.nextFrameIndex;
            LL_INFOS("Firedodo") << "[StreamlinePilot] Reflex swapchain proxy bound" << LL_ENDL;
            return true;
        }
        LL_WARNS("Firedodo") << "[StreamlinePilot] no Streamline proxy for Reflex swapchain" << LL_ENDL;
    }
#else
    (void)chain;
#endif
    return false;
}

void discardReflexFrameLocked(std::unique_lock<std::mutex>& lock) noexcept
{
    if (tHasBoundWorkerReflexScope)
    {
        // Keep the worker token borrowed until a completed pilot queue fence or live FG Present completion.
        if (runtime.pilotInputsInFlight || runtime.liveFgInFlight || runtime.pilotBlocked)
        {
            return;
        }
        if (runtime.deliveryToken == nullptr || runtime.deliveryToken == tBoundWorkerReflexToken)
        {
            clearFrameGenDeliveryTagsLocked(lock);
        }
        if (runtime.liveFgToken == nullptr || runtime.liveFgToken == tBoundWorkerReflexToken)
        {
            clearLiveFrameGenTagsLocked(lock);
        }
        tBoundWorkerReflexToken = nullptr;
        return;
    }

    if (runtime.pilotInputsInFlight || runtime.pilotBlocked)
    {
        return;
    }
    if (runtime.deliveryToken == nullptr || runtime.deliveryToken == runtime.reflexFrameToken)
    {
        clearFrameGenDeliveryTagsLocked(lock);
    }
    runtime.reflexFrameToken = nullptr;
}

void unbindReflexSwapChain() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    disableLiveFrameGen(true);
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        runtime.liveFgFailed = false;
        runtime.liveFgTransientFailures = 0u;
        runtime.liveFgHealthyFrames = 0u;
        runtime.liveFgRetryNotBeforeTick = 0u;
    }
    if (runtime.reflexModeApplied)
    {
        (void)applyReflexMode(0);
    }
    std::unique_lock<std::mutex> lock(sReflexStateMutex);
    runtime.reflexModeApplied = false;
    runtime.reflexSwapChain = nullptr;
    runtime.lastConstantsFrameTokenValid = false;
    discardReflexFrameLocked(lock);
#endif
}

bool applyReflexModeWithFrameLimit(int mode, std::uint32_t frameLimitUs) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    PFun_slReflexSetOptions* setOptsFn = nullptr;
    {
        std::unique_lock<std::mutex> lock(sReflexStateMutex);
        if (!runtime.reflexSwapChain || mode < 0 || mode > 2)
        {
            return false;
        }
        discardReflexFrameLocked(lock);
        setOptsFn = runtime.setReflexOptions;
    }
    if (setOptsFn)
    {
        constexpr sl::ReflexMode modes[] = {
            sl::ReflexMode::eOff, sl::ReflexMode::eLowLatency, sl::ReflexMode::eLowLatencyWithBoost,
        };
        sl::ReflexOptions options{};
        options.mode = modes[mode];
        // R84 (Sec 4 #13): Forward user FPS cap directly to Streamline Reflex frameLimitUs for lowest-latency pacing.
        options.frameLimitUs = frameLimitUs;
        const auto result = setOptsFn(options);
        LL_INFOS("Firedodo") << "[StreamlinePilot] Reflex options mode=" << mode
                            << " frameLimitUs=" << frameLimitUs
                            << " result=" << static_cast<int>(result) << LL_ENDL;
        if (result != sl::Result::eOk)
        {
            return false;
        }
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        runtime.reflexModeApplied = true;
        return true;
    }
#else
    (void)mode;
    (void)frameLimitUs;
#endif
    return false;
}

bool applyReflexMode(int mode) noexcept
{
    return applyReflexModeWithFrameLimit(mode, 0u);
}

void beginReflexFrame() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    std::uint32_t frameIndex = 0u;
    IDXGISwapChain3* swapChainSnapshot = nullptr;
    PFun_slGetNewFrameToken* getTokenFn = nullptr;
    PFun_slReflexSleep* sleepFn = nullptr;
    {
        std::unique_lock<std::mutex> lock(sReflexStateMutex);
        if (runtime.pilotInputsInFlight || runtime.pilotBlocked)
        {
            return;
        }
        discardReflexFrameLocked(lock);
        if (!runtime.reflexModeApplied)
        {
            return;
        }
        frameIndex = runtime.nextFrameIndex++;
        swapChainSnapshot = runtime.reflexSwapChain;
        getTokenFn = runtime.getNewFrameToken;
        sleepFn = runtime.reflexSleep;
    }
    if (!getTokenFn || !sleepFn)
    {
        return;
    }
    sl::FrameToken* token = nullptr;
    const auto tokenResult = getTokenFn(token, &frameIndex);
    const std::uint32_t issued = tokenResult == sl::Result::eOk && token
        ? static_cast<std::uint32_t>(*token) : 0;
    if (tReflexCallReceipt)
    {
        tReflexCallReceipt->boundSwapChain = swapChainSnapshot;
        tReflexCallReceipt->requestedToken = frameIndex;
        tReflexCallReceipt->issuedToken = issued;
        tReflexCallReceipt->tokenResult = static_cast<std::int32_t>(tokenResult);
    }
    if (tokenResult == sl::Result::eOk && token && issued == frameIndex)
    {
        const auto tReflex0 = std::chrono::steady_clock::now();
        const auto sleep = sleepFn(*token);
        const auto tReflex1 = std::chrono::steady_clock::now();
        firedodo_frame_pacing::sLastReflexSleepMs.store(
            std::chrono::duration<double, std::milli>(tReflex1 - tReflex0).count(),
            std::memory_order_relaxed);
        if (tReflexCallReceipt)
        {
            tReflexCallReceipt->sleepResult = static_cast<std::int32_t>(sleep);
        }
        if (sleep == sl::Result::eOk)
        {
            std::lock_guard<std::mutex> lock(sReflexStateMutex);
            if (!runtime.pilotInputsInFlight && !runtime.pilotBlocked && runtime.reflexModeApplied)
            {
                runtime.reflexFrameToken = token;
            }
        }
    }
#endif
}

void markReflex(int marker) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    sl::PCLMarker pclMarkerValue = sl::PCLMarker::eMaximum;
    bool isCorePipelineMarker = false;
    switch (marker)
    {
        case 0: pclMarkerValue = sl::PCLMarker::eSimulationStart; isCorePipelineMarker = true; break;
        case 1: pclMarkerValue = sl::PCLMarker::eSimulationEnd; isCorePipelineMarker = true; break;
        case 2: pclMarkerValue = sl::PCLMarker::eRenderSubmitStart; isCorePipelineMarker = true; break;
        case 3: pclMarkerValue = sl::PCLMarker::eRenderSubmitEnd; isCorePipelineMarker = true; break;
        case 4: pclMarkerValue = sl::PCLMarker::ePresentStart; isCorePipelineMarker = true; break;
        case 5: pclMarkerValue = sl::PCLMarker::ePresentEnd; isCorePipelineMarker = true; break;
        // R88 (B14): Streamline 2.14.16 deprecated eInputSample(6) in favor of eControllerInputSample(13)
        // and supports ePCLatencyPing(8) + eCameraConstructed(17).
        case 6:
        case 13: pclMarkerValue = sl::PCLMarker::eControllerInputSample; break;
        case 8: pclMarkerValue = sl::PCLMarker::ePCLatencyPing; break;
        case 17: pclMarkerValue = sl::PCLMarker::eCameraConstructed; break;
        default: return;
    }
    sl::FrameToken* tok = nullptr;
    PFun_slPCLSetMarker* pclFn = nullptr;
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        tok = activeReflexTokenLocked();
        pclFn = runtime.pclMarker;
    }
    if (tok && pclFn)
    {
        const auto result = pclFn(pclMarkerValue, *tok);
        if (tReflexCallReceipt && isCorePipelineMarker && marker >= 0 && marker < 6)
        {
            ++tReflexCallReceipt->markerCalls[marker];
            tReflexCallReceipt->markerResults[marker] = static_cast<std::int32_t>(result);
            const auto ordinal = tReflexCallReceipt->markerCount++;
            if (ordinal < tReflexCallReceipt->markerOrder.size())
            {
                tReflexCallReceipt->markerOrder[ordinal] = marker;
            }
        }
        if ((isCorePipelineMarker && result != sl::Result::eOk) ||
            pclMarkerValue == sl::PCLMarker::ePresentEnd)
        {
            discardReflexFrame();
        }
    }
#else
    (void)marker;
#endif
}

void discardReflexFrame() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    std::unique_lock<std::mutex> lock(sReflexStateMutex);
    discardReflexFrameLocked(lock);
#endif
}

void* detachReflexFrameTokenForPresent() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    std::lock_guard<std::mutex> lock(sReflexStateMutex);
    sl::FrameToken* const tok = runtime.reflexFrameToken;
    runtime.reflexFrameToken = nullptr;
    return tok;
#else
    return nullptr;
#endif
}

void bindWorkerReflexFrameToken(void* token) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    tBoundWorkerReflexToken = static_cast<sl::FrameToken*>(token);
    tHasBoundWorkerReflexScope = true;
#else
    (void)token;
#endif
}

void releaseWorkerReflexFrameToken() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    {
        std::unique_lock<std::mutex> lock(sReflexStateMutex);
        if (tHasBoundWorkerReflexScope)
        {
            discardReflexFrameLocked(lock);
        }
    }
    tBoundWorkerReflexToken = nullptr;
    tHasBoundWorkerReflexScope = false;
#endif
}

FrameGenDeliveryReceipt* exchangeFrameGenDeliveryReceiptForTest(FrameGenDeliveryReceipt* receipt) noexcept
{
    auto* previous = tFrameGenDeliveryReceipt;
    tFrameGenDeliveryReceipt = receipt;
    return previous;
}

bool frameGenDeliveryRequestedForTest() noexcept
{
    return tFrameGenDeliveryReceipt != nullptr;
}

void observeFrameGenDeliveryForTest(IDXGISwapChain3& chain, ID3D12Resource& backBuffer,
                                    const FiredodoFrameGenInputsV2& inputs) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    auto* receipt = tFrameGenPilotFrame ? &tFrameGenPilotFrame->delivery : tFrameGenDeliveryReceipt;
    sl::FrameToken* const activeToken = activeReflexTokenLocked();
    if (!receipt || receipt->swapChain || runtime.reflexSwapChain != &chain || !activeToken ||
        !runtime.setFrameConstants || !runtime.setFrameTags || !runtime.setFrameGenOptions ||
        runtime.deliveryTagsPending || runtime.deliveryCleanupFailed)
    {
        return;
    }
    receipt->swapChain = &chain;
    const sl::FrameToken& token = *activeToken;
    receipt->token = static_cast<std::uint32_t>(token);

    DXGI_SWAP_CHAIN_DESC1 swap{};
    const auto color = backBuffer.GetDesc();
    if (FAILED(chain.GetDesc1(&swap)) || swap.Format != DXGI_FORMAT_R8G8B8A8_UNORM || inputs.hdr10Active ||
        color.Format != swap.Format || color.Width != swap.Width || color.Height != swap.Height ||
        inputs.hudlessFormat != static_cast<std::uint32_t>(swap.Format) ||
        inputs.width != swap.Width || inputs.height != swap.Height || !inputs.width || !inputs.height ||
        inputs.renderWidth != inputs.width || inputs.renderHeight != inputs.height)
    {
        return;
    }
    constexpr std::uint32_t shaderRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    const std::array<std::uint32_t, 4> states{
        inputs.hudlessColorState, inputs.uiColorAndAlphaState, inputs.depthState, inputs.motionVectorsState};
    constexpr std::array<std::uint32_t, 4> expectedStates{
        D3D12_RESOURCE_STATE_COMMON, shaderRead, D3D12_RESOURCE_STATE_DEPTH_WRITE, shaderRead};
    constexpr std::array<DXGI_FORMAT, 4> formats{
        DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R16G16_FLOAT};
    ID3D12Resource* const planes[]{
        inputs.hudlessColorResource, inputs.uiColorAndAlphaResource, inputs.depthResource, inputs.motionVectorsResource};
    if (states != expectedStates)
    {
        return;
    }
    for (std::size_t i = 0u; i < std::size(planes); ++i)
    {
        if (!planes[i] || planes[i] == &backBuffer ||
            (tFrameGenPilotFrame && !samePilotDevice(*planes[i], *runtime.pilotQueue)) ||
            std::find(planes, planes + i, planes[i]) != planes + i)
        {
            return;
        }
        const auto desc = planes[i]->GetDesc();
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width != inputs.width ||
            desc.Height != inputs.height || desc.Format != formats[i] || desc.SampleDesc.Count != 1u ||
            desc.MipLevels != 1u || desc.DepthOrArraySize != 1u)
        {
            return;
        }
    }

    sl::Constants constants{};
    if (!buildFrameGenDeliveryConstants(inputs, constants))
    {
        return;
    }
    receipt->validatedInputs = true;
    receipt->colorWidth = inputs.width;
    receipt->colorHeight = inputs.height;
    receipt->resourceStates = states;
    for (std::size_t i = 0u; i < formats.size(); ++i)
    {
        receipt->resourceFormats[i] = static_cast<std::uint32_t>(formats[i]);
    }
    const sl::ViewportHandle viewport{0u};
    if (!tFrameGenPilotFrame && !pilotOff(receipt->offResult))
        return;
    const auto constantResult = runtime.setFrameConstants(constants, token, viewport);
    receipt->constantsResult = static_cast<std::int32_t>(constantResult);
    if (constantResult != sl::Result::eOk)
    {
        return;
    }

    const sl::Extent extent{0u, 0u, inputs.width, inputs.height};
    std::array<sl::Resource, 4> resources{};
    std::array<sl::ResourceTag, 4> tags{};
    for (std::size_t i = 0u; i < std::size(planes); ++i)
    {
        runtime.deliveryResources[i] = planes[i];
        resources[i] = sl::Resource{sl::ResourceType::eTex2d, planes[i], states[i]};
        tags[i] = sl::ResourceTag{&resources[i], kFrameGenDeliveryTypes[i],
                                 sl::ResourceLifecycle::eValidUntilPresent, &extent};
    }
    runtime.deliveryTagsPending = true;
    runtime.deliveryToken = activeToken;
    const auto tagged = runtime.setFrameTags(token, viewport, tags.data(), static_cast<std::uint32_t>(tags.size()), nullptr);
    receipt->tagsResult = static_cast<std::int32_t>(tagged);
    if (tagged != sl::Result::eOk)
    {
        clearFrameGenDeliveryTags();
    }
#else
    (void)chain;
    (void)backBuffer;
    (void)inputs;
#endif
}

void rememberFrameGenPilotProxyQueueForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    // Called only at real CreateSwapChainForHwnd success, before binding Reflex.
    runtime.pilotProxy = &chain;
    runtime.pilotQueue = &queue;
#else
    (void)chain;
    (void)queue;
#endif
}

bool queryFrameGenPilotOffForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue, LUID expected,
                                 FrameGenPilotQualification& result) noexcept
{
    result = {};
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (!runtime.initialized || !runtime.getFrameGenState || !runtime.freeFeatureResources ||
        !runtime.getFeatureVersion || runtime.deliveryCleanupFailed || runtime.pilotEnabled ||
        runtime.pilotInputsInFlight || runtime.pilotBlocked || tFrameGenDeliveryReceipt || tFrameGenPilotFrame)
        return false;
    runtime.pilotQualified = false;
    const auto native = nativeInterface(&chain);
    result.proxyMatchesQueue = &chain == runtime.reflexSwapChain && &chain == runtime.pilotProxy &&
        &queue == runtime.pilotQueue && queue.GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT &&
        native.reference && native.get() != &chain;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (!result.proxyMatchesQueue || FAILED(queue.GetDevice(IID_PPV_ARGS(&device)))) return false;
    const auto luid = device->GetAdapterLuid();
    result.adapterMatches = luid.HighPart == expected.HighPart && luid.LowPart == expected.LowPart &&
        supportsAdapter(luid);
    sl::FeatureVersion v{};
    const auto ver = runtime.getFeatureVersion(sl::kFeatureDLSS_G, v);
    result.runtimeVersionMatch = ver == sl::Result::eOk && v.versionSL == sl::Version(2u, 14u, 16u);
    if (!result.adapterMatches || !result.runtimeVersionMatch || !pilotOff(result.offResult)) return false;
    sl::DLSSGState state{};
    const auto status = runtime.getFrameGenState(sl::ViewportHandle{0u}, state, nullptr);
    result.stateResult = static_cast<std::int32_t>(status);
    result.status = static_cast<std::uint32_t>(state.status);
    result.minDimension = state.minWidthOrHeight;
    result.maxGenerated = state.numFramesToGenerateMax;
    result.rawPresented = state.numFramesActuallyPresented;
    if (status != sl::Result::eOk || state.status != sl::DLSSGStatus::eOk ||
        state.minWidthOrHeight == 0u || state.minWidthOrHeight > 1536u ||
        state.numFramesToGenerateMax < 1u)
        return false;
    if (!runtime.pilotFence)
    {
        if (FAILED(device->CreateFence(0u, D3D12_FENCE_FLAG_NONE,
                                       IID_PPV_ARGS(&runtime.pilotFence))) || !runtime.pilotFence)
            return false;
        (void)runtime.pilotFence->SetName(L"Firedodo_StreamlinePilotFence");
    }
    runtime.pilotMinDimension = state.minWidthOrHeight;
    runtime.pilotQualified = true;
    pilotLastApiError.store(S_OK, std::memory_order_relaxed);
    pilotApiErrors.store(0u, std::memory_order_release);
    return true;
#else
    (void)chain;
    (void)queue;
    (void)expected;
    return false;
#endif
}

FrameGenPilotFrame* exchangeFrameGenPilotFrameForTest(FrameGenPilotFrame* frame) noexcept
{
    auto* previous = tFrameGenPilotFrame;
    tFrameGenPilotFrame = frame;
    return previous;
}

bool frameGenPilotRequestedForTest() noexcept
{
    return tFrameGenPilotFrame != nullptr;
}

bool frameGenPilotCanRenderForTest() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return !runtime.pilotBlocked && !runtime.pilotInputsInFlight &&
        (!runtime.pilotEnabled || tFrameGenPilotFrame != nullptr);
#else
    return tFrameGenPilotFrame == nullptr;
#endif
}

bool frameGenPilotCanChangeSwapChainForTest() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return !runtime.pilotBlocked && !runtime.pilotInputsInFlight &&
        !runtime.pilotEnabled && !(runtime.pilotQualified && runtime.deliveryCleanupFailed);
#else
    return true;
#endif
}

bool prepareFrameGenPilotPresentForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue,
                                      ID3D12Resource& backBuffer, const FiredodoFrameGenInputsV2& inputs,
                                      std::uint64_t serial, std::uint64_t fence) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    auto* receipt = tFrameGenPilotFrame;
    if (!receipt) return !runtime.pilotEnabled;
    receipt->worldSerial = serial;
    receipt->worldFence = fence;
    auto offIfEnabled = [&]() {
        if (!runtime.pilotEnabled) return true;
        if (pilotOff(receipt->delivery.offResult)) return true;
        runtime.pilotBlocked = true;
        return false;
    };
    const auto* reflex = tReflexCallReceipt;
    sl::FrameToken* const activeTok = activeReflexTokenLocked();
    if (!runtime.pilotQualified || runtime.pilotBlocked || runtime.pilotInputsInFlight || !receipt->allowActivation ||
        !serial || !fence || serial <= runtime.pilotPreviousSerial || inputs.cameraCutReset ||
        inputs.width < runtime.pilotMinDimension || inputs.height < runtime.pilotMinDimension ||
        inputs.width > 1536u || inputs.height > 1536u ||
        (runtime.pilotEnabled && (inputs.width != runtime.pilotWidth || inputs.height != runtime.pilotHeight)) ||
        &chain != runtime.pilotProxy || &queue != runtime.pilotQueue || !samePilotDevice(backBuffer, queue) ||
        !reflex || reflex->boundSwapChain != &chain || reflex->tokenResult != 0 || reflex->sleepResult != 0 ||
        !activeTok || reflex->requestedToken == 0u || reflex->requestedToken != reflex->issuedToken ||
        reflex->issuedToken != static_cast<std::uint32_t>(*activeTok) || reflex->markerCount != 4u ||
        pilotApiErrors.load(std::memory_order_acquire) != 0u)
        return offIfEnabled();
    for (std::size_t i = 0u; i < 4u; ++i)
    {
        if (reflex->markerCalls[i] != 1u || reflex->markerResults[i] != 0 ||
            reflex->markerOrder[i] != static_cast<std::int32_t>(i)) return offIfEnabled();
    }
    observeFrameGenDeliveryForTest(chain, backBuffer, inputs);
    if (receipt->delivery.tagsResult != 0 || !runtime.deliveryTagsPending)
        return offIfEnabled();
    if (!runtime.pilotEnabled)
    {
        DXGI_SWAP_CHAIN_DESC1 swap{};
        if (FAILED(chain.GetDesc1(&swap)) || swap.BufferCount < 2u) return false;
        sl::DLSSGOptions options{};
        options.mode = sl::DLSSGMode::eOn;
        options.numFramesToGenerate = 1u;
        options.queueParallelismMode = sl::DLSSGQueueParallelismMode::eBlockPresentingClientQueue;
        options.enableUserInterfaceRecomposition = sl::Boolean::eFalse;
        options.numBackBuffers = swap.BufferCount;
        options.mvecDepthWidth = inputs.renderWidth;
        options.mvecDepthHeight = inputs.renderHeight;
        options.colorWidth = swap.Width;
        options.colorHeight = swap.Height;
        options.colorBufferFormat = static_cast<std::uint32_t>(swap.Format);
        options.hudLessBufferFormat = receipt->delivery.resourceFormats[0];
        options.uiBufferFormat = receipt->delivery.resourceFormats[1];
        options.depthBufferFormat = receipt->delivery.resourceFormats[2];
        options.mvecBufferFormat = receipt->delivery.resourceFormats[3];
        options.onErrorCallback = &pilotApiError;
        // Treat even an unsuccessful attempt as potentially armed until eOff succeeds.
        runtime.pilotEnabled = true;
        const auto enabled = runtime.setFrameGenOptions(sl::ViewportHandle{0u}, options);
        receipt->onResult = static_cast<std::int32_t>(enabled);
        if (enabled != sl::Result::eOk) return offIfEnabled();
        runtime.pilotWidth = inputs.width;
        runtime.pilotHeight = inputs.height;
    }
    runtime.pilotPreviousSerial = serial;
    receipt->activated = true;
    runtime.pilotInputsInFlight = true;
    return true;
#else
    (void)chain;
    (void)queue;
    (void)backBuffer;
    (void)inputs;
    (void)serial;
    (void)fence;
    return false;
#endif
}

bool frameGenPilotPresentStartAcceptedForTest() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    auto* receipt = tFrameGenPilotFrame;
    if (!receipt || !receipt->activated) return true;
    const auto* reflex = tReflexCallReceipt;
    if (reflex && reflex->markerCount == 5u && reflex->markerCalls[4] == 1u &&
        reflex->markerResults[4] == 0 && reflex->markerOrder[4] == 4) return true;
    // No proxy Present has been called for this token. Disable before any
    // exposure to the SDK and keep the tags on an unsuccessful rollback.
    if (!pilotOff(receipt->delivery.offResult))
    {
        runtime.pilotBlocked = true;
        return false;
    }
    runtime.pilotInputsInFlight = false;
    discardReflexFrame();
    receipt->activated = false;
    return false;
#else
    return !tFrameGenPilotFrame;
#endif
}

bool finishFrameGenPilotPresentForTest(IDXGISwapChain3& chain, ID3D12CommandQueue& queue, HRESULT present) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    auto* receipt = tFrameGenPilotFrame;
    if (!receipt) return !runtime.pilotInputsInFlight;
    receipt->presentResult = static_cast<std::int32_t>(present);
    if (!receipt->activated) return true;
    if (!runtime.pilotInputsInFlight || &chain != runtime.pilotProxy || &queue != runtime.pilotQueue)
        return false;
    sl::DLSSGState state{};
    const auto result = runtime.getFrameGenState(sl::ViewportHandle{0u}, state, nullptr);
    receipt->stateResult = static_cast<std::int32_t>(result);
    receipt->sdkStatus = static_cast<std::uint32_t>(state.status);
    receipt->sdkPresented = state.numFramesActuallyPresented;
    receipt->sdkFenceExposed = state.inputsProcessingCompletionFence != nullptr;
    receipt->sdkFenceValue = state.lastPresentInputsProcessingCompletionFenceValue;
    // 2.14.16 blocks the exact D3D presenting queue until plugin work completes.
    // The producer, proxy, and all subsequent accesses share that same queue.
    // The private fence below is queued after this exact proxy Present call.
    if (!waitPilotQueueFence(queue, *receipt))
    {
        runtime.pilotBlocked = true;
        (void)pilotOff(receipt->delivery.offResult);
        return false;
    }
    runtime.pilotInputsInFlight = false;
    discardReflexFrame();
    receipt->sdkApiErrors = pilotApiErrors.load(std::memory_order_acquire);
    receipt->sdkLastApiError = pilotLastApiError.load(std::memory_order_relaxed);
    const auto* reflex = tReflexCallReceipt;
    const bool markers = reflex && reflex->markerCount == 6u && reflex->markerResults[4] == 0 &&
        reflex->markerResults[5] == 0 && reflex->markerOrder[4] == 4 && reflex->markerOrder[5] == 5;
    receipt->canContinue = present == S_OK && result == sl::Result::eOk &&
        state.status == sl::DLSSGStatus::eOk && receipt->sdkApiErrors == 0u &&
        !runtime.deliveryCleanupFailed && markers;
    if (!receipt->canContinue)
    {
        if (!pilotOff(receipt->delivery.offResult)) runtime.pilotBlocked = true;
        return false;
    }
    return true;
#else
    (void)chain;
    (void)queue;
    (void)present;
    return false;
#endif
}

bool stopFrameGenPilotForTest(std::int32_t& offResult, std::int32_t& freeResult) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.pilotInputsInFlight || runtime.pilotBlocked || runtime.deliveryCleanupFailed ||
        runtime.deliveryTagsPending || tFrameGenPilotFrame || !runtime.pilotQualified ||
        !pilotOff(offResult)) return false;
    const auto free = runtime.freeFeatureResources(sl::kFeatureDLSS_G, sl::ViewportHandle{0u});
    freeResult = static_cast<std::int32_t>(free);
    if (free != sl::Result::eOk)
    {
        runtime.pilotBlocked = true;
        return false;
    }
    runtime.pilotQualified = false;
    runtime.pilotPreviousSerial = 0u;
    runtime.pilotFence.Reset();
    runtime.pilotFenceValue = 0u;
    return pilotApiErrors.load(std::memory_order_acquire) == 0u;
#else
    (void)offResult;
    (void)freeResult;
    return false;
#endif
}

bool readReflexLatency(ReflexLatency& latency) noexcept
{
    latency = {};
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.reflexModeApplied)
    {
        sl::ReflexState state{};
        if (runtime.getReflexState(state) != sl::Result::eOk || !state.latencyReportAvailable)
        {
            return false;
        }
        const sl::ReflexReport* latest = nullptr;
        for (const auto& report : state.frameReport)
        {
            if (report.frameID >= runtime.firstSwapChainFrameIndex &&
                (!latest || report.frameID >= latest->frameID) && report.simStartTime &&
                report.gpuRenderEndTime > report.simStartTime)
            {
                latest = &report;
            }
        }
        if (latest)
        {
            latency.gpuActiveRenderTimeUs = latest->gpuActiveRenderTimeUs;
            latency.pcLatencyUs = latest->gpuRenderEndTime - latest->simStartTime;
            return true;
        }
    }
#endif
    return false;
}

ReflexCallReceipt* exchangeReflexCallReceiptForTest(ReflexCallReceipt* receipt) noexcept
{
    auto* previous = tReflexCallReceipt;
    tReflexCallReceipt = receipt;
    return previous;
}

ReflexStateReceipt readReflexStateForTest() noexcept
{
    ReflexStateReceipt receipt{};
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.reflexModeApplied)
    {
        sl::ReflexState state{};
        const auto result = runtime.getReflexState(state);
        receipt.result = static_cast<std::int32_t>(result);
        if (result == sl::Result::eOk)
        {
            receipt.lowLatencyAvailable = state.lowLatencyAvailable;
            receipt.latencyReportAvailable = state.latencyReportAvailable;
            if (state.latencyReportAvailable)
            {
                static_assert(sl::kReflexFrameReportCount == 64);
                for (std::size_t i = 0; i < receipt.reports.size(); ++i)
                {
                    const auto& report = state.frameReport[i];
                    receipt.reports[i] = {
                        report.frameID,
                        {report.simStartTime, report.simEndTime, report.renderSubmitStartTime,
                         report.renderSubmitEndTime, report.presentStartTime, report.presentEndTime},
                        report.gpuRenderEndTime,
                    };
                }
            }
        }
    }
#endif
    return receipt;
}

bool isLiveFrameGenSupported() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return runtime.initialized &&
           runtime.dlssGAdapterSupported &&
           runtime.setFrameGenOptions != nullptr &&
           runtime.getFrameGenState != nullptr &&
           runtime.freeFeatureResources != nullptr &&
           runtime.setFrameConstants != nullptr &&
           runtime.setFrameTags != nullptr &&
           !runtime.liveFgFailed;
#else
    return false;
#endif
}

bool isLiveFrameGenActive() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    return runtime.liveFgEnabled;
#else
    return false;
#endif
}

void queryLiveFrameGenTelemetry(LiveFrameGenTelemetry& out) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    out.runtimeReady = isLiveFrameGenSupported();
    out.active = runtime.liveFgEnabled;
    out.presentedFrames = runtime.liveFgPresentedTotal;
    out.generatedFrames = runtime.liveFgGeneratedTotal;
    out.reason = sLiveFgUnavailableReason ? sLiveFgUnavailableReason : "";
#else
    out = {};
    out.reason = "Built without Streamline SDK";
#endif
}

void disableLiveFrameGen(bool freeResources) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    {
        std::unique_lock<std::mutex> lock(sReflexStateMutex);
        runtime.liveFgInFlight = false;
        clearLiveFrameGenTagsLocked(lock);
    }
    if (runtime.initialized && runtime.setFrameGenOptions && runtime.liveFgEnabled)
    {
        sl::DLSSGOptions options{};
        options.mode = sl::DLSSGMode::eOff;
        (void)runtime.setFrameGenOptions(sl::ViewportHandle{0u}, options);
    }
    if (freeResources && runtime.initialized && runtime.freeFeatureResources &&
        (runtime.liveFgEnabled || runtime.liveFgWidth != 0u))
    {
        (void)runtime.freeFeatureResources(sl::kFeatureDLSS_G, sl::ViewportHandle{0u});
    }
    runtime.liveFgEnabled = false;
    runtime.liveFgWidth = 0u;
    runtime.liveFgHeight = 0u;
    runtime.liveFgRenderWidth = 0u;
    runtime.liveFgRenderHeight = 0u;
    runtime.liveFgFormat = 0u;
    runtime.liveFgUiRecomp = false;
#else
    (void)freeResources;
#endif
}

bool isLiveFgFatalResult(sl::Result res) noexcept
{
    switch (res)
    {
    case sl::Result::eErrorOSDisabledHWS:
    case sl::Result::eErrorDriverOutOfDate:
    case sl::Result::eErrorOSOutOfDate:
    case sl::Result::eErrorAdapterNotSupported:
    case sl::Result::eErrorNoSupportedAdapterFound:
    case sl::Result::eErrorNoPlugins:
    case sl::Result::eErrorFeatureMissing:
    case sl::Result::eErrorFeatureNotSupported:
    case sl::Result::eErrorFeatureFailedToLoad:
    case sl::Result::eErrorFeatureMissingHooks:
    case sl::Result::eErrorFeatureMissingDependency:
    case sl::Result::eErrorMissingOrInvalidAPI:
    case sl::Result::eErrorInvalidIntegration:
    case sl::Result::eErrorUnsupportedInterface:
    case sl::Result::eErrorDeviceNotCreated:
        return true;
    default:
        return false;
    }
}

bool isLiveFgFatalHresult(HRESULT hr) noexcept
{
    return hr == DXGI_ERROR_DEVICE_REMOVED ||
           hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DEVICE_HUNG ||
           hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR ||
           hr == DXGI_ERROR_UNSUPPORTED;
}

void recordLiveFgFailure(bool fatalError) noexcept
{
    constexpr std::uint32_t kMaxLiveFgTransientRetries = 3u;
    runtime.liveFgHealthyFrames = 0u;
    if (fatalError)
    {
        runtime.liveFgFailed = true;
        runtime.liveFgRetryNotBeforeTick = 0u;
        return;
    }
    ++runtime.liveFgTransientFailures;
    if (runtime.liveFgTransientFailures > kMaxLiveFgTransientRetries)
    {
        runtime.liveFgFailed = true;
        runtime.liveFgRetryNotBeforeTick = 0u;
    }
    else
    {
        const std::uint64_t backoffMs = 5000ULL * static_cast<std::uint64_t>(runtime.liveFgTransientFailures);
        runtime.liveFgRetryNotBeforeTick = GetTickCount64() + backoffMs;
    }
}

bool prepareLiveFrameGenPresent(
    IDXGISwapChain3& chain,
    ID3D12CommandQueue& queue,
    ID3D12Resource& backBuffer,
    const FiredodoFrameGenInputsV2& inputs,
    bool enabled) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (tFrameGenPilotFrame != nullptr || tFrameGenDeliveryReceipt != nullptr)
    {
        return false;
    }
    if (!enabled || runtime.liveFgFailed)
    {
        if (runtime.liveFgEnabled)
        {
            disableLiveFrameGen(false);
        }
        return false;
    }
    if (runtime.liveFgRetryNotBeforeTick != 0u && GetTickCount64() < runtime.liveFgRetryNotBeforeTick)
    {
        return false;
    }
    sl::FrameToken* activeToken = nullptr;
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        activeToken = activeReflexTokenLocked();
        if (!isLiveFrameGenSupported() ||
            runtime.liveFgInFlight ||
            runtime.pilotBlocked ||
            runtime.reflexSwapChain != &chain ||
            !activeToken ||
            !runtime.reflexModeApplied ||
            !samePilotDevice(backBuffer, queue))
        {
            activeToken = nullptr;
        }
    }
    if (!activeToken)
    {
        if (runtime.liveFgEnabled)
        {
            disableLiveFrameGen(false);
        }
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 swap{};
    const auto bbDesc = backBuffer.GetDesc();
    if (FAILED(chain.GetDesc1(&swap)))
    {
        return false;
    }
    if ((swap.Format != DXGI_FORMAT_R8G8B8A8_UNORM && swap.Format != DXGI_FORMAT_R10G10B10A2_UNORM) ||
        bbDesc.Width != swap.Width || bbDesc.Height != swap.Height ||
        inputs.width != swap.Width || inputs.height != swap.Height ||
        inputs.width == 0u || inputs.height == 0u ||
        inputs.renderWidth == 0u || inputs.renderHeight == 0u)
    {
        if (runtime.liveFgEnabled)
        {
            disableLiveFrameGen(false);
        }
        return false;
    }

    const sl::ViewportHandle viewport{0u};
    if (runtime.dlssGMinDimension == 0u)
    {
        sl::DLSSGState state{};
        if (runtime.getFrameGenState(viewport, state, nullptr) == sl::Result::eOk &&
            state.minWidthOrHeight > 0u)
        {
            runtime.dlssGMinDimension = state.minWidthOrHeight;
        }
    }
    if (runtime.dlssGMinDimension > 0u &&
        (inputs.width < runtime.dlssGMinDimension || inputs.height < runtime.dlssGMinDimension))
    {
        if (runtime.liveFgEnabled)
        {
            disableLiveFrameGen(false);
        }
        return false;
    }

    constexpr std::uint32_t shaderRead =
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (!inputs.hudlessColorResource || !inputs.uiColorAndAlphaResource ||
        !inputs.depthResource || !inputs.motionVectorsResource ||
        inputs.hudlessColorResource == &backBuffer ||
        inputs.hudlessColorState != D3D12_RESOURCE_STATE_COMMON ||
        inputs.uiColorAndAlphaState != shaderRead ||
        inputs.depthState != D3D12_RESOURCE_STATE_DEPTH_WRITE ||
        inputs.motionVectorsState != shaderRead)
    {
        return false;
    }

    const auto hudlessDesc = inputs.hudlessColorResource->GetDesc();
    const auto uiDesc = inputs.uiColorAndAlphaResource->GetDesc();
    const auto depthDesc = inputs.depthResource->GetDesc();
    const auto mvecDesc = inputs.motionVectorsResource->GetDesc();
    const bool hudlessFmtOk =
        (hudlessDesc.Format == swap.Format) ||
        (swap.Format == DXGI_FORMAT_R8G8B8A8_UNORM && hudlessDesc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS) ||
        (swap.Format == DXGI_FORMAT_R10G10B10A2_UNORM && hudlessDesc.Format == DXGI_FORMAT_R10G10B10A2_TYPELESS);
    if (!hudlessFmtOk ||
        hudlessDesc.Width != inputs.width || hudlessDesc.Height != inputs.height ||
        uiDesc.Format != DXGI_FORMAT_R8G8B8A8_UNORM ||
        uiDesc.Width != inputs.width || uiDesc.Height != inputs.height ||
        depthDesc.Format != DXGI_FORMAT_R32_TYPELESS ||
        depthDesc.Width != inputs.renderWidth || depthDesc.Height != inputs.renderHeight ||
        mvecDesc.Format != DXGI_FORMAT_R16G16_FLOAT ||
        mvecDesc.Width != inputs.renderWidth || mvecDesc.Height != inputs.renderHeight)
    {
        return false;
    }

    sl::Constants constants{};
    if (!buildFrameGenDeliveryConstants(inputs, constants))
    {
        return false;
    }
    const sl::FrameToken& token = *activeToken;
    const auto constRes = setFrameConstantsOnce(constants, token, viewport);
    if (constRes != sl::Result::eOk)
    {
        LL_WARNS_ONCE("Firedodo") << "[StreamlineFG] slSetConstants failed result="
                                  << static_cast<int>(constRes) << LL_ENDL;
        return false;
    }

    const sl::Extent fullExtent{0u, 0u, inputs.width, inputs.height};
    const sl::Extent renderExtent{0u, 0u, inputs.renderWidth, inputs.renderHeight};
    std::array<sl::Resource, 4> resources{};
    resources[0] = sl::Resource{sl::ResourceType::eTex2d, inputs.hudlessColorResource, inputs.hudlessColorState};
    resources[1] = sl::Resource{sl::ResourceType::eTex2d, inputs.uiColorAndAlphaResource, inputs.uiColorAndAlphaState};
    resources[2] = sl::Resource{sl::ResourceType::eTex2d, inputs.depthResource, inputs.depthState};
    resources[3] = sl::Resource{sl::ResourceType::eTex2d, inputs.motionVectorsResource, inputs.motionVectorsState};

    const std::array<sl::ResourceTag, 4> tags{
        sl::ResourceTag{&resources[0], sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent, &fullExtent},
        sl::ResourceTag{&resources[1], sl::kBufferTypeUIColorAndAlpha, sl::ResourceLifecycle::eValidUntilPresent, &fullExtent},
        sl::ResourceTag{&resources[2], sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, &renderExtent},
        sl::ResourceTag{&resources[3], sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, &renderExtent},
    };
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        runtime.liveFgResources[0] = inputs.hudlessColorResource;
        runtime.liveFgResources[1] = inputs.uiColorAndAlphaResource;
        runtime.liveFgResources[2] = inputs.depthResource;
        runtime.liveFgResources[3] = inputs.motionVectorsResource;
        runtime.liveFgToken = activeToken;
        runtime.liveFgTagsPending = true;
    }

    const auto tagRes = runtime.setFrameTags(
        token, viewport, tags.data(), static_cast<std::uint32_t>(tags.size()), nullptr);
    if (tagRes != sl::Result::eOk)
    {
        clearLiveFrameGenTags();
        LL_WARNS_ONCE("Firedodo") << "[StreamlineFG] slSetTagForFrame failed result="
                                  << static_cast<int>(tagRes) << LL_ENDL;
        return false;
    }

    // Enable Streamline UI recomposition on SDR backbuffers (where HUDLess + premultiplied sRGB UI
    // match backbuffer space exactly) so optical flow never warps chat/UI glyphs while typing.
    const bool wantUiRecomp = (swap.Format == DXGI_FORMAT_R8G8B8A8_UNORM);
    if (runtime.liveFgEnabled && runtime.liveFgUiRecomp != wantUiRecomp)
    {
        // Streamline requires recreating the DLSS-G feature when enableUserInterfaceRecomposition changes.
        disableLiveFrameGen(true);
    }

    const bool configChanged =
        !runtime.liveFgEnabled ||
        runtime.liveFgWidth != inputs.width ||
        runtime.liveFgHeight != inputs.height ||
        runtime.liveFgRenderWidth != inputs.renderWidth ||
        runtime.liveFgRenderHeight != inputs.renderHeight ||
        runtime.liveFgFormat != static_cast<std::uint32_t>(swap.Format) ||
        runtime.liveFgUiRecomp != wantUiRecomp;
    if (configChanged)
    {
        sl::DLSSGOptions options{};
        options.mode = sl::DLSSGMode::eOn;
        options.numFramesToGenerate = 1u;
        // Disable fullscreen menu detection: SL's floating chat boxes and toolbars can false-trigger it.
        options.flags = sl::DLSSGFlags{};
        // Streamline 2.14.16 sl_dlss_g.h: eBlockNoClientQueues is Vulkan-only; D3D12 always uses eBlockPresentingClientQueue.
        options.queueParallelismMode = sl::DLSSGQueueParallelismMode::eBlockPresentingClientQueue;
        options.enableUserInterfaceRecomposition = wantUiRecomp ? sl::Boolean::eTrue : sl::Boolean::eFalse;
        options.numBackBuffers = swap.BufferCount;
        options.mvecDepthWidth = inputs.renderWidth;
        options.mvecDepthHeight = inputs.renderHeight;
        options.colorWidth = swap.Width;
        options.colorHeight = swap.Height;
        options.colorBufferFormat = static_cast<std::uint32_t>(swap.Format);
        options.hudLessBufferFormat = inputs.hudlessFormat;
        options.uiBufferFormat = static_cast<std::uint32_t>(uiDesc.Format);
        options.depthBufferFormat = static_cast<std::uint32_t>(depthDesc.Format);
        options.mvecBufferFormat = static_cast<std::uint32_t>(mvecDesc.Format);
        options.onErrorCallback = &pilotApiError;

        pilotApiErrors.store(0u, std::memory_order_release);
        pilotLastApiError.store(S_OK, std::memory_order_relaxed);
        const auto optRes = runtime.setFrameGenOptions(viewport, options);
        if (optRes != sl::Result::eOk && optRes != sl::Result::eWarnOutOfVRAM)
        {
            sLiveFgUnavailableReason = "slDLSSGSetOptions rejected configuration";
            LL_WARNS("Firedodo") << "[StreamlineFG] slDLSSGSetOptions(eOn) failed result="
                                 << static_cast<int>(optRes) << LL_ENDL;
            recordLiveFgFailure(isLiveFgFatalResult(optRes));
            disableLiveFrameGen(true);
            return false;
        }
        runtime.liveFgEnabled = true;
        runtime.liveFgRetryNotBeforeTick = 0u;
        runtime.liveFgWidth = inputs.width;
        runtime.liveFgHeight = inputs.height;
        runtime.liveFgRenderWidth = inputs.renderWidth;
        runtime.liveFgRenderHeight = inputs.renderHeight;
        runtime.liveFgFormat = static_cast<std::uint32_t>(swap.Format);
        runtime.liveFgUiRecomp = wantUiRecomp;
        LL_INFOS("Firedodo") << "[StreamlineFG] DLSS 3 Frame Generation activated ("
                             << inputs.renderWidth << "x" << inputs.renderHeight
                             << " -> " << inputs.width << "x" << inputs.height
                             << ", fmt=" << runtime.liveFgFormat
                             << ", uiRecomp=" << (wantUiRecomp ? 1 : 0)
                             << ", buffers=" << swap.BufferCount << ")" << LL_ENDL;
    }

    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        runtime.liveFgInFlight = true;
    }
    return true;
#else
    (void)chain;
    (void)queue;
    (void)backBuffer;
    (void)inputs;
    (void)enabled;
    return false;
#endif
}

void finishLiveFrameGenPresent(IDXGISwapChain3& chain, HRESULT presentHr) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    bool fgActiveAndBound = false;
    {
        std::lock_guard<std::mutex> lock(sReflexStateMutex);
        runtime.liveFgInFlight = false;
        fgActiveAndBound = runtime.liveFgEnabled && (&chain == runtime.reflexSwapChain);
    }
    if (!fgActiveAndBound)
    {
        discardReflexFrame();
        return;
    }

    sl::DLSSGState state{};
    const auto stateRes = runtime.getFrameGenState
        ? runtime.getFrameGenState(sl::ViewportHandle{0u}, state, nullptr)
        : sl::Result::eErrorNotInitialized;
    discardReflexFrame();

    // Preserve stateRes=39 (sl::Result::eWarnOutOfVRAM) as a non-fatal warning when status is OK.
    const bool stateResAcceptable = (stateRes == sl::Result::eOk || stateRes == sl::Result::eWarnOutOfVRAM);
    if (stateResAcceptable)
    {
        runtime.liveFgPresentedTotal += state.numFramesActuallyPresented;
        if (state.numFramesActuallyPresented > 1u)
        {
            runtime.liveFgGeneratedTotal += (state.numFramesActuallyPresented - 1u);
        }
        if (stateRes == sl::Result::eWarnOutOfVRAM)
        {
            LL_WARNS_ONCE("Firedodo") << "[StreamlineFG] slDLSSGGetState returned eWarnOutOfVRAM (39); keeping FG active" << LL_ENDL;
        }
    }

    const auto apiErrs = pilotApiErrors.load(std::memory_order_acquire);
    const HRESULT lastApiHr = pilotLastApiError.load(std::memory_order_acquire);
    if (FAILED(presentHr) || !stateResAcceptable || state.status != sl::DLSSGStatus::eOk || apiErrs != 0u)
    {
        const bool hdrUnsupported =
            (static_cast<std::uint32_t>(state.status) & static_cast<std::uint32_t>(sl::DLSSGStatus::eFailHDRFormatNotSupported)) != 0u;
        const bool reflexMissing =
            (static_cast<std::uint32_t>(state.status) & static_cast<std::uint32_t>(sl::DLSSGStatus::eFailReflexNotDetectedAtRuntime)) != 0u;
        if (hdrUnsupported)
        {
            sLiveFgUnavailableReason = "HDR10 format unsupported by DLSS-G (disable HDR10 or switch to SDR)";
        }
        else if (reflexMissing)
        {
            sLiveFgUnavailableReason = "Reflex not detected by DLSS-G";
        }
        else
        {
            sLiveFgUnavailableReason = "Streamline DLSS-G runtime error";
        }
        const bool fatalError =
            isLiveFgFatalHresult(presentHr) ||
            (apiErrs != 0u && isLiveFgFatalHresult(lastApiHr)) ||
            hdrUnsupported ||
            isLiveFgFatalResult(stateRes);
        recordLiveFgFailure(fatalError);
        LL_WARNS("Firedodo") << "[StreamlineFG] disabling after runtime error presentHr=0x"
                             << std::hex << static_cast<std::uint32_t>(presentHr) << std::dec
                             << " stateRes=" << static_cast<int>(stateRes)
                             << " dlssgStatus=" << static_cast<std::uint32_t>(state.status)
                             << " apiErrors=" << apiErrs
                             << " fatal=" << (fatalError ? 1 : 0)
                             << " transientRetries=" << runtime.liveFgTransientFailures
                             << " reason=\"" << sLiveFgUnavailableReason << "\"" << LL_ENDL;
        disableLiveFrameGen(true);
    }
    else
    {
        if (++runtime.liveFgHealthyFrames >= 120u)
        {
            runtime.liveFgTransientFailures = 0u;
        }
    }
#else
    (void)chain;
    (void)presentHr;
#endif
}

void stop() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.initialized)
    {
        disableDlssSr(true);
        disableDlssRr(true);
        disableLiveFrameGen(true);
        unbindReflexSwapChain();
        const auto result = runtime.shutdown();
        runtime.initialized = false;
        runtime.deviceRegistered = false;
        LL_INFOS("Firedodo") << "[StreamlineBYO] shutdown result=" << static_cast<int>(result) << LL_ENDL;
    }
#endif
}

void unload() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    stop();
    runtime.deliveryResources = {};
    runtime.liveFgResources = {};
    if (runtime.module)
    {
        FreeLibrary(runtime.module);
    }
    runtime = {};
    sStreamlineDlssVramBytes.store(0u, std::memory_order_relaxed);
#endif
}

IUnknown* acquireNativeReference(IUnknown* source) noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (source && runtime.initialized)
    {
        void* native = nullptr;
        if (runtime.getNativeInterface(source, &native) == sl::Result::eOk)
        {
            return static_cast<IUnknown*>(native);
        }
    }
#else
    (void)source;
#endif
    return nullptr;
}
}
