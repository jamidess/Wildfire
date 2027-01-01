// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <d3d12.h>
#include <string>
#include <wrl/client.h>

struct FiredodoFrameGenInputsV2;
struct ID3D12CommandQueue;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;
struct IDXGISwapChain3;

namespace firedodo_streamline
{
using CreateFactory = HRESULT (WINAPI*)(REFIID, void**);

struct Hooks
{
    PFN_D3D12_CREATE_DEVICE createDevice = nullptr;
    CreateFactory createFactory = nullptr;
};

struct ByoRuntimeStatus
{
    std::string defaultPluginDirectoryUtf8;
    std::string activeDirectoryUtf8;
    bool interposerFound = false;
    bool initialized = false;
    bool deviceRegistered = false;
    bool dlssSrFilesPresent = false;
    bool dlssSrSupported = false;
    bool dlssRrFilesPresent = false;
    bool dlssRrSupported = false;
    bool dlssFgFilesPresent = false;
    bool dlssFgSupported = false;
    bool reflexFilesPresent = false;
    bool reflexSupported = false;
    std::string statusMessage;
};

struct DlssCameraConstants
{
    float currProj[16] = {};
    float clipToPrevClip[16] = {};
    float cameraPosWorld[3] = {};
    float cameraFwd[3] = {};
    float cameraUp[3] = {};
    float cameraRight[3] = {};
    float jitterOffsetPxX = 0.0f;
    float jitterOffsetPxY = 0.0f;
    float motionVecScaleToUvX = 0.0f;
    float motionVecScaleToUvY = 0.0f;
    float nearZ = 0.1f;
    float farZ = 1024.0f;
    float fovYRadians = 1.04719755f;
    float aspectRatio = 16.0f / 9.0f;
    bool reverseZ = true;
    bool resetHistory = false;
    bool hasValidCamera = false;
};

struct DlssSrEvalParams
{
    ID3D12GraphicsCommandList* cmdList = nullptr;
    ID3D12Resource* worldHdrInput = nullptr;
    D3D12_RESOURCE_STATES worldHdrInputState = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12Resource* worldHdrOutput = nullptr;
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12Resource* depthInput = nullptr;
    D3D12_RESOURCE_STATES depthInputState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    ID3D12Resource* velocityInput = nullptr;
    D3D12_RESOURCE_STATES velocityInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    ID3D12Resource* reactiveMaskInput = nullptr;
    D3D12_RESOURCE_STATES reactiveMaskInputState = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* exposureInput = nullptr;
    D3D12_RESOURCE_STATES exposureInputState = D3D12_RESOURCE_STATE_COMMON;
    float exposureScale = 1.0f;
    std::uint32_t renderWidth = 0u;
    std::uint32_t renderHeight = 0u;
    std::uint32_t outputWidth = 0u;
    std::uint32_t outputHeight = 0u;
    int dlssMode = 0; // Matches EFiredodoDLSSMode: 0=Off,1=Quality,2=Balanced,3=Perf,4=UltraPerf,5=DLAA
    std::uint32_t renderPreset = 0u; // 0=Auto, 10=J, 11=K, 12=L, 13=M
    DlssCameraConstants camera{};
};

struct DlssRrEvalParams
{
    ID3D12GraphicsCommandList* cmdList = nullptr;
    ID3D12Resource* worldHdrInput = nullptr;
    D3D12_RESOURCE_STATES worldHdrInputState = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12Resource* worldHdrOutput = nullptr;
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12Resource* depthInput = nullptr;
    D3D12_RESOURCE_STATES depthInputState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    ID3D12Resource* velocityInput = nullptr;
    D3D12_RESOURCE_STATES velocityInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    ID3D12Resource* diffuseAlbedoGuide = nullptr;
    ID3D12Resource* specularAlbedoGuide = nullptr;
    ID3D12Resource* normalRoughnessGuide = nullptr;
    ID3D12Resource* hitDistanceGuide = nullptr;
    ID3D12Resource* reactiveMaskInput = nullptr;
    D3D12_RESOURCE_STATES reactiveMaskInputState = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* transparencyHintInput = nullptr;
    D3D12_RESOURCE_STATES transparencyHintInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    ID3D12Resource* sssGuideInput = nullptr;
    D3D12_RESOURCE_STATES sssGuideInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    ID3D12Resource* exposureInput = nullptr;
    D3D12_RESOURCE_STATES exposureInputState = D3D12_RESOURCE_STATE_COMMON;
    float exposureScale = 1.0f;
    std::uint32_t renderWidth = 0u;
    std::uint32_t renderHeight = 0u;
    std::uint32_t outputWidth = 0u;
    std::uint32_t outputHeight = 0u;
    int dlssMode = 0;
    std::uint32_t renderPreset = 0u;
    bool hasWorldToViewRowVec = false;
    float worldToViewRowVec[16] = {};
    DlssCameraConstants camera{};
};

std::string defaultPluginDirectoryUtf8() noexcept;
bool ensurePluginDirectoryExists(std::string* outDirectoryUtf8 = nullptr) noexcept;
void queryByoRuntimeStatus(ByoRuntimeStatus& out) noexcept;

bool initialize() noexcept;
bool supportsAdapter(LUID luid) noexcept;
Hooks interposerHooks() noexcept;
bool registerDevice(ID3D12Device& device) noexcept;

bool isDlssSrSupported() noexcept;
bool isDlssRrSupported() noexcept;
bool isReflexSupported() noexcept;
bool queryDlssOptimalSettings(
    int dlssMode,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    std::uint32_t& outRenderWidth,
    std::uint32_t& outRenderHeight,
    float& outSharpness,
    std::uint32_t* outLeastWidth = nullptr, // the smallest size this level takes, 0 when it takes only one
    std::uint32_t* outLeastHeight = nullptr) noexcept;
std::uint64_t queryDlssVramUsageBytes() noexcept;
bool hasAllocatedDlssSrResources() noexcept;
bool hasAllocatedDlssRrResources() noexcept;
void disableDlssSr(bool freeResources) noexcept;
void disableDlssRr(bool freeResources) noexcept;
bool evaluateDlssSr(const DlssSrEvalParams& params) noexcept;
bool evaluateDlssRr(const DlssRrEvalParams& params) noexcept;

struct ReflexLatency
{
    std::uint32_t gpuActiveRenderTimeUs = 0;
    std::uint64_t pcLatencyUs = 0;
};

bool bindReflexSwapChain(IDXGISwapChain3& chain) noexcept;
void unbindReflexSwapChain() noexcept;
bool applyReflexMode(int mode) noexcept;
void beginReflexFrame() noexcept;
void markReflex(int marker) noexcept;
void discardReflexFrame() noexcept;
bool readReflexLatency(ReflexLatency& latency) noexcept;

struct LiveFrameGenTelemetry
{
    bool runtimeReady = false;
    bool active = false;
    std::uint64_t presentedFrames = 0u;
    std::uint64_t generatedFrames = 0u;
    const char* reason = "";
};

bool isLiveFrameGenSupported() noexcept;
bool isLiveFrameGenActive() noexcept;
void queryLiveFrameGenTelemetry(LiveFrameGenTelemetry& out) noexcept;
void disableLiveFrameGen(bool freeResources) noexcept;
bool prepareLiveFrameGenPresent(
    IDXGISwapChain3& chain,
    ID3D12CommandQueue& queue,
    ID3D12Resource& backBuffer,
    const FiredodoFrameGenInputsV2& inputs,
    bool enabled) noexcept;
void finishLiveFrameGenPresent(IDXGISwapChain3& chain, HRESULT presentHr) noexcept;

struct ReflexCallReceipt
{
    IDXGISwapChain3* boundSwapChain = nullptr;
    std::uint32_t requestedToken = 0;
    std::uint32_t issuedToken = 0;
    std::int32_t tokenResult = -1;
    std::int32_t sleepResult = -1;
    std::array<std::int32_t, 6> markerResults{-1, -1, -1, -1, -1, -1};
    std::array<std::uint32_t, 6> markerCalls{};
    std::array<std::int32_t, 6> markerOrder{-1, -1, -1, -1, -1, -1};
    std::size_t markerCount = 0;
};

struct ReflexFrameReport
{
    std::uint64_t frame = 0;
    std::array<std::uint64_t, 6> markerTimes{};
    std::uint64_t gpuRenderEnd = 0;
};

struct ReflexStateReceipt
{
    std::int32_t result = -1;
    bool lowLatencyAvailable = false;
    bool latencyReportAvailable = false;
    std::array<ReflexFrameReport, 64> reports{};
};

// Diagnostics keep these results on the invoking render thread.
ReflexCallReceipt* exchangeReflexCallReceiptForTest(ReflexCallReceipt* receipt) noexcept;
ReflexStateReceipt readReflexStateForTest() noexcept;

// Keep the module alive across Release calls on any of its COM proxies.
void stop() noexcept;
void unload() noexcept;

[[nodiscard]] IUnknown* acquireNativeReference(IUnknown* source) noexcept;

// The normal backend borrows its input. Streamline's native result is owned
// and queried for the exact interface before it is exposed to another SDK.
template<class Interface>
struct NativeInterface
{
    Interface* source = nullptr;
    Microsoft::WRL::ComPtr<Interface> reference;

    Interface* get() const noexcept
    {
        return reference ? reference.Get() : source;
    }
};

template<class Interface>
[[nodiscard]] NativeInterface<Interface> nativeInterface(Interface* source) noexcept
{
    NativeInterface<Interface> result;
    result.source = source;
    Microsoft::WRL::ComPtr<IUnknown> native;
    native.Attach(acquireNativeReference(source));
    if (native)
    {
        (void)native.As(&result.reference);
    }
    return result;
}
}
