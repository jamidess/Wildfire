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
#include <sl.h>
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

struct RuntimeFile
{
    const wchar_t* name;
    DWORD size;
    const char* sha256;
};

// Production x64 binaries from NVIDIA's verified 2.14.16 archive.
constexpr RuntimeFile runtimeFiles[] = {
    { L"sl.interposer.dll", 652928, "b1d7395aebd7b9722841d64dcf7433680020b6a8e421f851c16d5ba0c2182edf" },
    { L"sl.common.dll", 843904, "38eea3b4209afc455636ea372b5933d65fcc13becec6c84d101dcfc4d8648f75" },
    { L"sl.dlss_g.dll", 637056, "3ed9538df724993bea8a050195a6a78b9c8c8a566d5b05ade477aab3c390e90f" },
    { L"sl.reflex.dll", 388736, "443577e869352436ff7ec8f4d9c90418d3e95368436ce219261e0f4f07a38122" },
    { L"sl.pcl.dll", 360064, "5698c38e722318681f215c9fe68e45b9bedd51378acc699d8eee26e961e57770" },
    { L"nvngx_dlssg.dll", 7506544, "8d59d49b36410dd6b62fef2503a5871d347415bd85d943fa0848563a95dd50c7" },
};

struct CloseFile
{
    void operator()(void* file) const noexcept { CloseHandle(file); }
};
using File = std::unique_ptr<void, CloseFile>;

struct Runtime
{
    std::array<File, std::size(runtimeFiles)> files;
    HMODULE module = nullptr;
    PFun_slShutdown* shutdown = nullptr;
    PFun_slGetFeatureRequirements* requirements = nullptr;
    PFun_slIsFeatureSupported* supports = nullptr;
    PFun_slSetD3DDevice* setDevice = nullptr;
    PFun_slGetFeatureFunction* getFeatureFunction = nullptr;
    PFun_slGetNativeInterface* getNativeInterface = nullptr;
    PFun_slGetNewFrameToken* getNewFrameToken = nullptr;
    PFun_slReflexSetOptions* setReflexOptions = nullptr;
    PFun_slReflexSleep* reflexSleep = nullptr;
    PFun_slReflexGetState* getReflexState = nullptr;
    PFun_slPCLSetMarker* pclMarker = nullptr;
    PFun_slSetConstants* setFrameConstants = nullptr;
    PFun_slSetTagForFrame* setFrameTags = nullptr;
    PFun_slDLSSGSetOptions* setFrameGenOptions = nullptr;
    PFun_slDLSSGGetState* getFrameGenState = nullptr;
    PFun_slFreeResources* freeFeatureResources = nullptr;
    PFun_slGetFeatureVersion* getFeatureVersion = nullptr;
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
    bool dlssGAdapterSupported = false;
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
    std::uint64_t liveFgPresentedTotal = 0u;
    std::uint64_t liveFgGeneratedTotal = 0u;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 4> liveFgResources;
    bool liveFgTagsPending = false;
    sl::FrameToken* liveFgToken = nullptr;
    sl::FrameToken* deliveryToken = nullptr;
};
Runtime runtime;
std::mutex sReflexStateMutex;
thread_local sl::FrameToken* tBoundWorkerReflexToken = nullptr;
thread_local bool tHasBoundWorkerReflexScope = false;
const char* sLiveFgUnavailableReason = "Streamline not initialized";

sl::FrameToken* activeReflexTokenLocked() noexcept
{
    return tHasBoundWorkerReflexScope ? tBoundWorkerReflexToken : runtime.reflexFrameToken;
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

bool isVerifiedFile(HANDLE file, const RuntimeFile& pin, BCRYPT_ALG_HANDLE algorithm)
{
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    LARGE_INTEGER size{};
    if (!GetFileInformationByHandleEx(file, FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
        (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileSizeEx(file, &size) || size.QuadPart != pin.size)
    {
        return false;
    }
    std::vector<UCHAR> bytes(pin.size);
    DWORD read = 0;
    if (!ReadFile(file, bytes.data(), pin.size, &read, nullptr) || read != pin.size)
    {
        return false;
    }
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) < 0)
    {
        return false;
    }
    UCHAR digest[32]{};
    const bool hashed = BCryptHashData(hash, bytes.data(), pin.size, 0) >= 0 &&
        BCryptFinishHash(hash, digest, static_cast<ULONG>(sizeof(digest)), 0) >= 0;
    BCryptDestroyHash(hash);
    constexpr char hex[] = "0123456789abcdef";
    for (size_t i = 0; hashed && i < std::size(digest); ++i)
    {
        if (pin.sha256[i * 2] != hex[digest[i] >> 4] || pin.sha256[i * 2 + 1] != hex[digest[i] & 15])
        {
            return false;
        }
    }
    return hashed;
}

bool hasOnlyPinnedPlugins(const std::wstring& directory)
{
    const auto pattern = directory + L"sl.*";
    WIN32_FIND_DATAW found{};
    HANDLE scan = FindFirstFileW(pattern.c_str(), &found);
    if (scan == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    bool verified = true;
    do
    {
        const wchar_t* extension = wcsrchr(found.cFileName, L'.');
        if (!extension || (_wcsicmp(extension, L".dll") != 0 && _wcsicmp(extension, L".json") != 0))
        {
            continue;
        }
        bool pinned = false;
        for (const auto& file : runtimeFiles)
        {
            pinned |= _wcsicmp(found.cFileName, file.name) == 0;
        }
        if (!pinned)
        {
            verified = false;
            break;
        }
    } while (FindNextFileW(scan, &found));
    const bool complete = verified && GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(scan);
    return complete;
}

bool pinRuntimeFiles(const std::wstring& directory)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
    {
        return false;
    }
    struct AlgorithmDeleter
    {
        void operator()(void* value) const noexcept { BCryptCloseAlgorithmProvider(value, 0); }
    };
    const std::unique_ptr<void, AlgorithmDeleter> owner(algorithm);
    for (size_t i = 0; i < std::size(runtimeFiles); ++i)
    {
        const RuntimeFile& pin = runtimeFiles[i];
        const auto path = directory + pin.name;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file != INVALID_HANDLE_VALUE)
        {
            runtime.files[i].reset(file);
        }
        if (!runtime.files[i] || GetModuleHandleW(pin.name) || !isVerifiedFile(file, pin, algorithm))
        {
            LL_WARNS("Firedodo") << "[StreamlinePilot] missing, already loaded or mismatched runtime file index="
                                << i << LL_ENDL;
            return false;
        }
    }
    if (!hasOnlyPinnedPlugins(directory))
    {
        LL_WARNS("Firedodo") << "[StreamlinePilot] unexpected Streamline plugin or configuration beside executable" << LL_ENDL;
        return false;
    }
    return true;
}

void logMessage(sl::LogType type, const char* message)
{
    LL_INFOS("Firedodo") << "[StreamlinePilot] SDK type=" << static_cast<int>(type)
                        << ' ' << (message ? message : "") << LL_ENDL;
}

PFun_slInit* loadInterposer(const std::wstring& directory)
{
    if (directory.empty() || !pinRuntimeFiles(directory))
    {
        return nullptr;
    }
    const std::wstring path = directory + runtimeFiles[0].name;
    runtime.module = LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!runtime.module)
    {
        LL_WARNS("Firedodo") << "[StreamlinePilot] LoadLibraryEx failed error=" << GetLastError() << LL_ENDL;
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
    runtime.freeFeatureResources = function<PFun_slFreeResources>(module, "slFreeResources");
    runtime.getFeatureVersion = function<PFun_slGetFeatureVersion>(module, "slGetFeatureVersion");
    runtime.hooks.createDevice = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(GetProcAddress(module, "D3D12CreateDevice"));
    runtime.hooks.createFactory = reinterpret_cast<firedodo_streamline::CreateFactory>(GetProcAddress(module, "CreateDXGIFactory1"));
    if (!runtime.shutdown || !runtime.requirements || !runtime.supports || !runtime.setDevice ||
        !runtime.getFeatureFunction || !runtime.getNativeInterface ||
        !runtime.hooks.createDevice || !runtime.hooks.createFactory ||
        !runtime.getNewFrameToken || !runtime.setFrameConstants || !runtime.setFrameTags)
    {
        LL_WARNS("Firedodo") << "[StreamlinePilot] missing required exports" << LL_ENDL;
        return nullptr;
    }
    return function<PFun_slInit>(module, "slInit");
}
}
#endif

namespace firedodo_streamline
{
bool initialize() noexcept
{
#if defined(FIREDODO_STREAMLINE_SDK_2_14_16)
    if (runtime.initialized || !requested())
    {
        return runtime.initialized;
    }
    try
    {
        const auto directory = executableDirectory();
        if (const auto init = loadInterposer(directory))
        {
            const wchar_t* paths[] = { directory.c_str() };
            const sl::Feature features[] = { sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };
            sl::Preferences preferences{};
            preferences.numPathsToPlugins = static_cast<uint32_t>(std::size(paths));
            preferences.pathsToPlugins = paths;
            preferences.numFeaturesToLoad = static_cast<uint32_t>(std::size(features));
            preferences.featuresToLoad = features;
            preferences.renderAPI = sl::RenderAPI::eD3D12;
            preferences.engine = sl::EngineType::eCustom;
            preferences.engineVersion = "7.2.5";
            // Use the same project identity as the viewer's native NGX session.
            preferences.projectId = "24480451-f00d-421a-ab97-8e6f1f42d2a0";
            // Keep SDK warnings and errors without flooding the viewer's lifecycle log.
            preferences.logLevel = sl::LogLevel::eOff;
            preferences.logMessageCallback = logMessage;
            preferences.flags = sl::PreferenceFlags::eDisableCLStateTracking |
                sl::PreferenceFlags::eUseDXGIFactoryProxy | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
            const sl::Result result = init(preferences, sl::kSDKVersion);
            runtime.initialized = result == sl::Result::eOk;
            LL_INFOS("Firedodo") << "[StreamlinePilot] init SDK=2.14.16 result="
                                << static_cast<int>(result) << LL_ENDL;
            if (runtime.initialized)
            {
                sLiveFgUnavailableReason = "Waiting for adapter support check";
                return true;
            }
            sLiveFgUnavailableReason = mapStreamlineSupportReason(result);
        }
        else
        {
            sLiveFgUnavailableReason = "Streamline runtime DLLs missing or mismatched";
        }
    }
    catch (const std::exception& error)
    {
        sLiveFgUnavailableReason = "Streamline initialization exception";
        LL_WARNS("Firedodo") << "[StreamlinePilot] runtime initialization error: " << error.what() << LL_ENDL;
    }
    unload();
    LL_WARNS("Firedodo") << "[StreamlinePilot] falling back to system D3D12 and NVAPI" << LL_ENDL;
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
        sl::FeatureRequirements requirements{};
        const auto requirementResult = runtime.requirements(sl::kFeatureDLSS_G, requirements);
        const auto frameGen = runtime.supports(sl::kFeatureDLSS_G, adapter);
        const auto reflex = runtime.supports(sl::kFeatureReflex, adapter);
        const auto pcl = runtime.supports(sl::kFeaturePCL, adapter);
        const bool ready = requirementResult == sl::Result::eOk && frameGen == sl::Result::eOk &&
            reflex == sl::Result::eOk && pcl == sl::Result::eOk &&
            (requirements.flags & sl::FeatureRequirementFlags::eD3D12Supported);
        runtime.dlssGAdapterSupported = ready;
        if (ready)
        {
            sLiveFgUnavailableReason = "";
        }
        else if (frameGen != sl::Result::eOk)
        {
            sLiveFgUnavailableReason = mapStreamlineSupportReason(frameGen);
        }
        else
        {
            sLiveFgUnavailableReason = "Reflex or PCL unsupported on adapter";
        }
        LL_INFOS("Firedodo") << "[StreamlinePilot] adapter high=" << static_cast<uint32_t>(luid.HighPart)
                            << " low=" << luid.LowPart << " requirements=" << static_cast<int>(requirementResult)
                            << " dlssG=" << static_cast<int>(frameGen) << " reflex=" << static_cast<int>(reflex)
                            << " pcl=" << static_cast<int>(pcl) << " accepted=" << ready
                            << " reason=\"" << sLiveFgUnavailableReason << "\"" << LL_ENDL;
        return ready;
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
            runtime.setReflexOptions = featureFunction<PFun_slReflexSetOptions>(sl::kFeatureReflex, "slReflexSetOptions");
            runtime.reflexSleep = featureFunction<PFun_slReflexSleep>(sl::kFeatureReflex, "slReflexSleep");
            runtime.getReflexState = featureFunction<PFun_slReflexGetState>(sl::kFeatureReflex, "slReflexGetState");
            runtime.pclMarker = featureFunction<PFun_slPCLSetMarker>(sl::kFeaturePCL, "slPCLSetMarker");
            runtime.setFrameGenOptions = featureFunction<PFun_slDLSSGSetOptions>(sl::kFeatureDLSS_G, "slDLSSGSetOptions");
            runtime.getFrameGenState = featureFunction<PFun_slDLSSGGetState>(sl::kFeatureDLSS_G, "slDLSSGGetState");
        }
        const bool resolved = registered == sl::Result::eOk &&
            runtime.setReflexOptions && runtime.reflexSleep && runtime.getReflexState && runtime.pclMarker &&
            runtime.setFrameGenOptions && runtime.getFrameGenState;
        const auto native = nativeInterface(&device);
        LL_INFOS("Firedodo") << "[StreamlinePilot] register device result=" << static_cast<int>(registered)
                            << " featureFunctions=" << resolved << " deviceProxy=" << (native.get() != &device)
                            << " nativeDeviceAcquired=" << static_cast<bool>(native.reference) << LL_ENDL;
        return resolved && native.reference;
    }
#else
    (void)device;
#endif
    return false;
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
    const auto constRes = runtime.setFrameConstants(constants, token, viewport);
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

    const bool configChanged =
        !runtime.liveFgEnabled ||
        runtime.liveFgWidth != inputs.width ||
        runtime.liveFgHeight != inputs.height ||
        runtime.liveFgRenderWidth != inputs.renderWidth ||
        runtime.liveFgRenderHeight != inputs.renderHeight ||
        runtime.liveFgFormat != static_cast<std::uint32_t>(swap.Format);
    if (configChanged)
    {
        sl::DLSSGOptions options{};
        options.mode = sl::DLSSGMode::eOn;
        options.numFramesToGenerate = 1u;
        options.flags = sl::DLSSGFlags::eEnableFullscreenMenuDetection;
        // Streamline 2.14.16 sl_dlss_g.h: eBlockNoClientQueues is Vulkan-only; D3D12 always uses eBlockPresentingClientQueue.
        options.queueParallelismMode = sl::DLSSGQueueParallelismMode::eBlockPresentingClientQueue;
        options.enableUserInterfaceRecomposition = sl::Boolean::eFalse;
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
        LL_INFOS("Firedodo") << "[StreamlineFG] DLSS 3 Frame Generation activated ("
                             << inputs.renderWidth << "x" << inputs.renderHeight
                             << " -> " << inputs.width << "x" << inputs.height
                             << ", fmt=" << runtime.liveFgFormat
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
        disableLiveFrameGen(true);
        unbindReflexSwapChain();
        const auto result = runtime.shutdown();
        runtime.initialized = false;
        LL_INFOS("Firedodo") << "[StreamlinePilot] shutdown result=" << static_cast<int>(result) << LL_ENDL;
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
