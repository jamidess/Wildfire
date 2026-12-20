// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;
struct IDXGIFactory4;
struct IDXGISwapChain4;
struct DXGI_SWAP_CHAIN_DESC1;
enum D3D12_RESOURCE_STATES : int;
enum DXGI_FORMAT : int;

namespace firedodo_fsr3
{
enum class UpscaleQualityMode : std::uint32_t
{
    NativeAA         = 0u, // 1.0x
    Quality          = 1u, // 1.5x (67%)
    Balanced         = 2u, // 1.7x (58%)
    Performance      = 3u, // 2.0x (50%)
    UltraPerformance = 4u  // 3.0x (33%)
};

struct UpscaleParams
{
    ID3D12Device*              device                    = nullptr;
    ID3D12GraphicsCommandList* cmdList                   = nullptr;
    ID3D12Resource*            colorInput                = nullptr;
    D3D12_RESOURCE_STATES      colorInputState           = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            colorOpaqueOnlyInput      = nullptr;
    D3D12_RESOURCE_STATES      colorOpaqueOnlyInputState = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            colorOutput               = nullptr;
    D3D12_RESOURCE_STATES      colorOutputStateBefore    = static_cast<D3D12_RESOURCE_STATES>(0);
    D3D12_RESOURCE_STATES      colorOutputStateAfter     = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            depthInput                = nullptr;
    D3D12_RESOURCE_STATES      depthInputState           = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            motionVectorsInput        = nullptr;
    D3D12_RESOURCE_STATES      motionVectorsInputState   = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            reactiveMaskInput         = nullptr;
    D3D12_RESOURCE_STATES      reactiveMaskInputState    = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            exposureInput             = nullptr;
    D3D12_RESOURCE_STATES      exposureInputState        = static_cast<D3D12_RESOURCE_STATES>(0);
    std::uint32_t              renderWidth               = 0u;
    std::uint32_t              renderHeight              = 0u;
    std::uint32_t              outputWidth               = 0u;
    std::uint32_t              outputHeight              = 0u;
    float                      jitterOffsetPxX           = 0.0f;
    float                      jitterOffsetPxY           = 0.0f;
    float                      mvScaleX                  = 1.0f;
    float                      mvScaleY                  = 1.0f;
    float                      sharpness                 = 0.25f;
    float                      frameTimeDeltaMs          = 16.6667f;
    float                      preExposure               = 1.0f;
    float                      cameraNear                = 0.1f;
    float                      cameraFar                 = 512.0f;
    float                      cameraFovYRadians         = 1.04719755f;
    bool                       reverseZ                  = true;
    bool                       resetHistory              = false;
};

struct FrameGenFrameParams
{
    ID3D12Device*              device                    = nullptr;
    ID3D12GraphicsCommandList* cmdList                   = nullptr;
    IDXGISwapChain4*           swapChain                 = nullptr;
    ID3D12Resource*            hudLessColor              = nullptr;
    D3D12_RESOURCE_STATES      hudLessColorState         = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            uiResource                = nullptr;
    D3D12_RESOURCE_STATES      uiResourceState           = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            depthInput                = nullptr;
    D3D12_RESOURCE_STATES      depthInputState           = static_cast<D3D12_RESOURCE_STATES>(0);
    ID3D12Resource*            motionVectorsInput        = nullptr;
    D3D12_RESOURCE_STATES      motionVectorsInputState   = static_cast<D3D12_RESOURCE_STATES>(0);
    DXGI_FORMAT                backBufferFormat          = static_cast<DXGI_FORMAT>(0);
    std::uint32_t              renderWidth               = 0u;
    std::uint32_t              renderHeight              = 0u;
    std::uint32_t              displayWidth              = 0u;
    std::uint32_t              displayHeight             = 0u;
    float                      jitterOffsetPxX           = 0.0f;
    float                      jitterOffsetPxY           = 0.0f;
    float                      mvScaleX                  = 1.0f;
    float                      mvScaleY                  = 1.0f;
    float                      frameTimeDeltaMs          = 16.6667f;
    float                      cameraNear                = 0.1f;
    float                      cameraFar                 = 512.0f;
    float                      cameraFovYRadians         = 1.04719755f;
    float                      cameraPosition[3]         = {0.0f, 0.0f, 0.0f};
    float                      cameraUp[3]               = {0.0f, 0.0f, 1.0f};
    float                      cameraRight[3]            = {1.0f, 0.0f, 0.0f};
    float                      cameraForward[3]          = {0.0f, 1.0f, 0.0f};
    float                      minLuminanceNits          = 0.0f;
    float                      maxLuminanceNits          = 1000.0f;
    bool                       hdr10PQ                   = false;
    bool                       reverseZ                  = true;
    bool                       resetHistory              = false;
    bool                       useDirectUiResource       = false;
};

struct RayRegenEvalParams
{
    ID3D12Device*              device                    = nullptr;
    ID3D12GraphicsCommandList* cmdList                   = nullptr;
    ID3D12Resource*            colorInput                = nullptr;
    ID3D12Resource*            albedoInput               = nullptr;
    ID3D12Resource*            normalRoughnessInput      = nullptr;
    ID3D12Resource*            depthInput                = nullptr;
    ID3D12Resource*            motionVectorsInput        = nullptr;
    ID3D12Resource*            colorOutput               = nullptr;
    std::uint32_t              renderWidth               = 0u;
    std::uint32_t              renderHeight              = 0u;
    float                      jitterOffsetPxX           = 0.0f;
    float                      jitterOffsetPxY           = 0.0f;
    float                      mvScaleX                  = 1.0f;
    float                      mvScaleY                  = 1.0f;
    float                      frameTimeDeltaMs          = 16.6667f;
    float                      cameraNear                = 0.1f;
    float                      cameraFar                 = 512.0f;
    float                      cameraFovYRadians         = 1.04719755f;
    bool                       reverseZ                  = true;
    bool                       resetHistory              = false;
};

struct LiveTelemetry
{
    bool          loaderReady            = false;
    bool          upscalerAvailable      = false;
    bool          frameGenAvailable      = false;
    bool          upscalerActive         = false;
    bool          frameGenSwapWrapped    = false;
    bool          frameGenActive         = false;
    bool          rayRegenHeaderPresent  = false;
    bool          rayRegenRuntimePresent = false;
    bool          rayRegenAvailable      = false;
    std::uint64_t generatedFrames        = 0u;
    std::uint64_t gpuMemoryBytes         = 0u;
    const char*   upscalerVersion        = "";
    const char*   frameGenVersion        = "";
    const char*   rayRegenVersion        = "";
    const char*   rayRegenStatus         = "";
};

bool initialize(ID3D12Device* device) noexcept;
void shutdown() noexcept;

bool isUpscalerAvailable() noexcept;
bool isFrameGenAvailable() noexcept;
bool isRayRegenerationAvailable() noexcept;
bool isFrameGenSwapChainWrapped() noexcept;
bool isFrameGenActive() noexcept;

const char* upscalerProviderName() noexcept;
const char* frameGenProviderName() noexcept;
const char* rayRegenerationProviderName() noexcept;
const char* rayRegenerationStatusReason() noexcept;
void queryTelemetry(LiveTelemetry& out) noexcept;

bool queryOptimalRenderSize(
    std::uint32_t displayWidth,
    std::uint32_t displayHeight,
    UpscaleQualityMode mode,
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight) noexcept;

bool hasUpscaleContext() noexcept;
void destroyUpscaleContext() noexcept;
bool evaluateUpscale(const UpscaleParams& params) noexcept;
bool evaluateRayRegeneration(const RayRegenEvalParams& params) noexcept;

bool createSwapChainForHwndFrameGen(
    ID3D12Device* device,
    IDXGIFactory4* dxgiFactory,
    ID3D12CommandQueue* queue,
    void* hwnd,
    DXGI_SWAP_CHAIN_DESC1* desc,
    IDXGISwapChain4** outSwapChain) noexcept;

bool wrapSwapChainForFrameGen(
    ID3D12Device* device,
    ID3D12CommandQueue* queue,
    IDXGISwapChain4** ioSwapChain,
    std::uint32_t displayWidth,
    std::uint32_t displayHeight,
    DXGI_FORMAT backBufferFormat) noexcept;

void waitForFrameGenPresents() noexcept;
void destroyFrameGenContext() noexcept;
void releaseFrameGenSwapChain() noexcept;
void setLastFrameDirectUiResource(ID3D12Resource* uiRes) noexcept;
ID3D12Resource* lastFrameDirectUiResource() noexcept;
void disableFrameGenForFrame(IDXGISwapChain4* swapChain, ID3D12Resource* keepDirectUiResource = nullptr) noexcept;
bool prepareFrameGenPresent(const FrameGenFrameParams& params) noexcept;

} // namespace firedodo_fsr3
