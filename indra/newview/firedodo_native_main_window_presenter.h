// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 M7 — Main Window Presenter, Whole-Frame Admission & Fenced Backend Handoff.
// Connects M2 (Frontend & Persistent Resources), M3 (Scene & Camera Profiles),
// M4 (Continuous 3-Slot World & Consumer Leases), M5 (Temporal Motion & DLSS/TAA),
// and M6 (Zero-GL UI, HUD, Overlays, Picking, RTT & Snapshots) to exclusive
// main-HWND DXGI SwapChain presentation (IDXGISwapChain3) with fenced Legacy <-> Native
// ownership handoff, ResizeBuffers lifecycle, DPI/monitor switching, and SDR/HDR10 output policy.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include "firedodo_native_admission.h"
#include "firedodo_native_inventory.h"
#include "firedodo_native_inventory_report.h"
#include "firedodo_native_display_policy.h"
#include "firedodo_native_present_consumer.h"
#include "firedodo_native_ui_hud_tools.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace firedodo_native
{

// ============================================================================
// 1. Exclusive HWND Ownership & Fenced Handoff Contracts
// ============================================================================
enum class PresenterHandoffState : std::uint8_t
{
    LegacyActive = 0,
    PreparingNativeHandoff = 1,
    NativeActive = 2,
    DrainingNativeToLegacy = 3,
    StoppedUnsafeOwnership = 4
};

inline constexpr const char* presenterHandoffStateName(PresenterHandoffState state) noexcept
{
    switch (state)
    {
    case PresenterHandoffState::LegacyActive:
        return "LegacyActive";
    case PresenterHandoffState::PreparingNativeHandoff:
        return "PreparingNativeHandoff";
    case PresenterHandoffState::NativeActive:
        return "NativeActive";
    case PresenterHandoffState::DrainingNativeToLegacy:
        return "DrainingNativeToLegacy";
    case PresenterHandoffState::StoppedUnsafeOwnership:
        return "StoppedUnsafeOwnership";
    }
    return "UnknownPresenterHandoffState";
}

enum class NativeWindowPresentationState : std::uint8_t
{
    Windowed = 0,
    Minimized = 1,
    Maximized = 2,
    BorderlessFullscreen = 3
};

inline constexpr const char* nativeWindowPresentationStateName(NativeWindowPresentationState state) noexcept
{
    switch (state)
    {
    case NativeWindowPresentationState::Windowed:
        return "Windowed";
    case NativeWindowPresentationState::Minimized:
        return "Minimized";
    case NativeWindowPresentationState::Maximized:
        return "Maximized";
    case NativeWindowPresentationState::BorderlessFullscreen:
        return "BorderlessFullscreen";
    }
    return "UnknownWindowPresentationState";
}

enum class NativeSwapChainOutputMode : std::uint8_t
{
    SdrRgba8UnormG22P709 = 0,
    Hdr10Rgb10A2UnormPqP2020 = 1
};

inline constexpr const char* nativeSwapChainOutputModeName(NativeSwapChainOutputMode mode) noexcept
{
    switch (mode)
    {
    case NativeSwapChainOutputMode::SdrRgba8UnormG22P709:
        return "SdrRgba8UnormG22P709";
    case NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020:
        return "Hdr10Rgb10A2UnormPqP2020";
    }
    return "UnknownSwapChainOutputMode";
}

inline constexpr DXGI_FORMAT dxgiFormatForOutputMode(NativeSwapChainOutputMode mode) noexcept
{
    return (mode == NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020)
        ? DXGI_FORMAT_R10G10B10A2_UNORM
        : DXGI_FORMAT_R8G8B8A8_UNORM;
}

inline constexpr DXGI_COLOR_SPACE_TYPE dxgiColorSpaceForOutputMode(NativeSwapChainOutputMode mode) noexcept
{
    return (mode == NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020)
        ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020
        : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
}

enum class NativeMissingPassRecoveryPolicy : std::uint8_t
{
    RenderNativeRecoveryBannerKeepNativeOwner = 0,
    DrainAndHandoffToLegacyOwner = 1
};

struct NativePresenterOwnershipTelemetry
{
    Presenter activePresenter = Presenter::Legacy;
    PresenterHandoffState handoffState = PresenterHandoffState::LegacyActive;
    bool legacyGlSwapBuffersSuppressed = false;
    bool dxgiSwapChainBound = false;
    std::uint64_t legacyToNativeHandoffs = 0;
    std::uint64_t nativeToLegacyHandoffs = 0;
    std::uint64_t drainDeferredWhileInFlightCount = 0;
    std::uint64_t unsafeOwnershipQuarantineCount = 0;
    std::uint64_t glAndDxgiSimultaneousPresentCount = 0;
    std::uint64_t lastSubmittedPresentFence = 0;
    std::uint64_t lastCompletedPresentFence = 0;
};

// ============================================================================
// 2. Input-to-Present Latency & Waitable Object Telemetry
// ============================================================================
struct NativeInputToPresentLatencyReceipt
{
    Id frameNumber = 0;
    std::uint64_t inputTimestampUs = 0;
    std::uint64_t frameAdmitUs = 0;
    std::uint64_t gpuSubmitUs = 0;
    std::uint64_t presentStartUs = 0;
    std::uint64_t presentCompleteUs = 0;
    std::uint64_t totalInputToPresentLatencyUs = 0;
    std::uint64_t cpuAdmitToSubmitUs = 0;
    std::uint64_t presentCallDurationUs = 0;
    bool waitableObjectSignaled = false;

    bool valid() const noexcept
    {
        return frameNumber != 0 &&
               inputTimestampUs > 0 &&
               frameAdmitUs >= inputTimestampUs &&
               gpuSubmitUs >= frameAdmitUs &&
               presentStartUs >= gpuSubmitUs &&
               presentCompleteUs >= presentStartUs &&
               totalInputToPresentLatencyUs == (presentCompleteUs - inputTimestampUs);
    }
};

// ============================================================================
// 3. Per-Frame Main Window Presentation Packet & Receipt
// ============================================================================
struct NativeMainWindowPresentPacket
{
    PoolInventory frameInventory{};
    AdmissionInput admissionInput{};
    NativeM6FramePacket m6FramePacket{};
    NativeDisplayPolicyInput displayPolicyInput{};
    NativeSwapChainOutputMode outputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
    float hdrPaperWhiteNits = 203.0f;
    float hdrPeakLuminanceNits = 1000.0f;
    std::uint32_t syncInterval = 1u;
    std::uint64_t inputSampleTimestampUs = 0;
    NativeMissingPassRecoveryPolicy missingPassRecoveryPolicy =
        NativeMissingPassRecoveryPolicy::RenderNativeRecoveryBannerKeepNativeOwner;
    bool enablePresentedBackbufferReadback = false;
};

struct NativeMainWindowPresentReceipt
{
    Admission admission{AdmissionAction::LegacyFrame, AdmissionReason::Disabled, 0};
    Presenter activePresenterBefore = Presenter::Legacy;
    Presenter activePresenterAfter = Presenter::Legacy;
    PresenterHandoffState handoffStateAfter = PresenterHandoffState::LegacyActive;
    NativeWindowPresentationState windowState = NativeWindowPresentationState::Windowed;
    bool legacyGlSwapBuffersSuppressed = false;
    bool dxgiPresentExecuted = false;
    bool minimizedSkippedPresent = false;
    bool recoveryBannerRenderedOnNativeSwapChain = false;
    std::uint32_t backBufferIndex = 0;
    DXGI_FORMAT backBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    NativeDisplayPolicy evaluatedDisplayPolicy{};
    SdrToneMapConfig evaluatedSdrToneMap{};
    std::uint32_t syncIntervalUsed = 1u;
    std::uint32_t presentFlagsUsed = 0u;
    std::uint64_t presentFenceValueSignaledAfterPresent = 0;
    std::uint64_t m6ConsumerReservationRetiredAfterPresent = 0;
    Id retiredReservationBeforePresent = 0;
    Id retiredReservationAfterPresent = 0;
    bool consumerRetiredStrictlyAfterPresent = false;
    NativeInputToPresentLatencyReceipt latency{};
    NativeM6FrameReceipt m6Receipt{};
    std::vector<std::uint8_t> presentedBackbufferBytes;
    std::uint32_t presentedBackbufferRowPitch = 0;
    std::uint32_t presentedWorldNonBgPixels = 0;
    std::uint32_t presentedUiHudPixels = 0;
};

inline SdrToneMapConfig toSdrToneMapConfig(const NativeDisplayPolicy& policy) noexcept
{
    SdrToneMapConfig cfg{};
    cfg.transfer = static_cast<SdrTransfer>(policy.transfer);
    cfg.legacyGamma = policy.gamma;
    cfg.manualExposure = policy.manualExposure;
    cfg.tonemapMix = policy.tonemapMix;
    return cfg;
}

inline Admission evaluateWholeFrameAdmission(
    const PoolInventory& inventory,
    AdmissionInput input) noexcept
{
    inventory.apply(input);
    return admit(input);
}

// Analytical SMPTE ST.2084 (PQ) encoder helper for CPU/test verification
inline float encodeLinearToSt2084Pq(float linearNormalizedTo10000Nits) noexcept
{
    const float y = std::clamp(linearNormalizedTo10000Nits, 0.0f, 1.0f);
    if (y <= 0.0f) return 0.0f;
    constexpr float m1 = 0.1593017578125f;
    constexpr float m2 = 78.84375f;
    constexpr float c1 = 0.8359375f;
    constexpr float c2 = 18.8515625f;
    constexpr float c3 = 18.6875f;
    const float ym1 = std::pow(y, m1);
    const float num = c1 + c2 * ym1;
    const float den = 1.0f + c3 * ym1;
    return std::clamp(std::pow(num / den, m2), 0.0f, 1.0f);
}

// ============================================================================
// 4. NativeMainWindowPresenter — Real Win32 HWND + IDXGISwapChain3 Presenter
// ============================================================================
class NativeMainWindowPresenter
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;

public:
    static constexpr std::uint32_t kSwapChainBufferCount = 3u;

private:
    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    NativeUiHudToolsGpuExecutor* mUiExecutor = nullptr;
    NativeAssetCache* mAssetCache = nullptr;
    NativeResourceArena* mResourceArena = nullptr;

    HWND mHwnd = nullptr;
    HMONITOR mCurrentMonitor = nullptr;
    float mDpiScale = 1.0f;
    Config mCurrentConfig{{64, 36}, {128, 72}};
    NativeUpscaleMode mUpscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
    DlssQuality mDlssQuality = DlssQuality::Quality;

    Presenter mActivePresenter = Presenter::Legacy;
    PresenterHandoffState mHandoffState = PresenterHandoffState::LegacyActive;
    NativeWindowPresentationState mWindowState = NativeWindowPresentationState::Windowed;
    NativeSwapChainOutputMode mOutputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
    NativeDisplayPolicy mDisplayPolicy{};
    SdrToneMapConfig mSdrToneMap{};

    Com<IDXGIFactory4> mDxgiFactory;
    Com<IDXGISwapChain3> mSwapChain;
    std::array<Com<ID3D12Resource>, kSwapChainBufferCount> mSwapChainBuffers{};
    HANDLE mFrameLatencyWaitableObject = nullptr;
    UINT mSwapChainFlags = 0u;
    bool mAllowTearingSupported = false;

    Com<ID3D12DescriptorHeap> mSwapChainRtvHeap;
    Com<ID3D12DescriptorHeap> mPresentSrvHeap;
    UINT mRtvStride = 0u;

    Com<ID3D12RootSignature> mPresentRootSig;
    Com<ID3D12PipelineState> mPsoPresentSdrRgba8;
    Com<ID3D12PipelineState> mPsoPresentHdr10Rgb10A2;

    std::array<Com<ID3D12CommandAllocator>, kSwapChainBufferCount> mPresentAllocators{};
    Com<ID3D12GraphicsCommandList> mPresentCmdList;

    Com<ID3D12Fence> mPresentFence;
    HANDLE mPresentFenceEvent = nullptr;
    std::uint64_t mLastSubmittedPresentFence = 0;
    std::uint64_t mDrainTargetFence = 0;
    std::uint64_t mSimulatedInFlightHoldFence = 0;
    bool mSimulatedHoldActive = false;
    HRESULT mSimulatedPresentFailureHr = S_OK;
    bool mSimulatedPresentFailureActive = false;
    Id mQuarantinedUnretiredReservation = 0;
    std::uint64_t mQuarantinedHoldFenceVal = 0;
    std::vector<Id> mQuarantinedHoldAssetIds;

    Com<ID3D12Resource> mPresentReadbackBuffer;
    UINT64 mPresentReadbackCapacity = 0;

    bool mInitialized = false;
    bool mPendingResizeReset = false;
    NativePipelineCache* mPsoCache = nullptr;

    // Telemetry counters
    std::uint64_t mLegacyToNativeHandoffs = 0;
    std::uint64_t mNativeToLegacyHandoffs = 0;
    std::uint64_t mDrainDeferredWhileInFlightCount = 0;
    std::uint64_t mResizeDeferredWhileInFlightCount = 0;
    std::uint64_t mUnsafeOwnershipQuarantineCount = 0;
    std::uint64_t mGlAndDxgiSimultaneousPresentCount = 0;
    std::uint64_t mPresentedFrameCount = 0;
    std::uint64_t mMinimizedSkippedPresentCount = 0;
    std::uint64_t mWaitableObjectWaitCount = 0;
    std::uint64_t mResizeBuffersCount = 0;
    std::uint64_t mReleasedBackBufferRefsTotal = 0;
    std::uint64_t mWindowStateTransitionCount = 0;
    std::uint64_t mDpiSwitchCount = 0;
    std::uint64_t mMonitorSwitchCount = 0;
    std::uint64_t mOutputModeSwitchCount = 0;
    std::uint64_t mRecoveryBannerFramesPresented = 0;
    std::uint64_t mMonotonicTimestampCursorUs = 1000ull;

    struct alignas(16) GpuPresentConstants
    {
        std::uint32_t outputWidth = 128u;
        std::uint32_t outputHeight = 72u;
        std::uint32_t transferIndex = 0u;
        std::uint32_t isHdr10Pq = 0u;
        float legacyGamma = 1.0f;
        float manualExposure = 1.0f;
        float tonemapMix = 1.0f;
        float hdrPaperWhiteNits = 203.0f;
        float hdrPeakLuminanceNits = 1000.0f;
        float pad[3]{0.0f, 0.0f, 0.0f};
    };

    std::uint64_t sampleMonotonicMicroseconds() noexcept
    {
        LARGE_INTEGER counter{}, freq{};
        std::uint64_t rawUs = 0;
        if (QueryPerformanceCounter(&counter) && QueryPerformanceFrequency(&freq) && freq.QuadPart > 0)
        {
            rawUs = static_cast<std::uint64_t>(
                (static_cast<double>(counter.QuadPart) * 1000000.0) / static_cast<double>(freq.QuadPart));
        }
        if (rawUs <= mMonotonicTimestampCursorUs)
            mMonotonicTimestampCursorUs += 1ull;
        else
            mMonotonicTimestampCursorUs = rawUs;
        return mMonotonicTimestampCursorUs;
    }

    static void transitionResource(
        ID3D12GraphicsCommandList* list,
        ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,
        D3D12_RESOURCE_STATES after) noexcept
    {
        if (!list || !resource || before == after) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = resource;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = before;
        b.Transition.StateAfter = after;
        list->ResourceBarrier(1, &b);
    }

    HRESULT createPresentationPipelines()
    {
        static const char kPresentShaderHlsl[] = R"(
Texture2D<float4> tComposite : register(t0);
SamplerState sLinear : register(s0);

cbuffer PresentConstants : register(b0)
{
    uint2 uOutputSize;
    uint uTransferIndex;
    uint uIsHdr10Pq;
    float uLegacyGamma;
    float uManualExposure;
    float uTonemapMix;
    float uHdrPaperWhiteNits;
    float uHdrPeakLuminanceNits;
    float3 uPad;
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut vsMain(uint vid : SV_VertexID)
{
    VSOut o;
    float2 p = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = p;
    return o;
}

float3 rec709ToRec2020(float3 c)
{
    return float3(
        0.6274040f * c.r + 0.3292820f * c.g + 0.0433136f * c.b,
        0.0690970f * c.r + 0.9195400f * c.g + 0.0113612f * c.b,
        0.0163916f * c.r + 0.0880132f * c.g + 0.8955950f * c.b);
}

float3 linearToSt2084Pq(float3 linNormalized)
{
    float3 y = saturate(linNormalized);
    const float m1 = 0.1593017578125f;
    const float m2 = 78.84375f;
    const float c1 = 0.8359375f;
    const float c2 = 18.8515625f;
    const float c3 = 18.6875f;
    float3 ym1 = pow(max(y, 0.0f), m1);
    float3 num = c1 + c2 * ym1;
    float3 den = 1.0f + c3 * ym1;
    return saturate(pow(max(num / den, 0.0f), m2));
}

float4 psMain(VSOut i) : SV_Target0
{
    int2 px = clamp(int2(i.pos.xy), int2(0, 0), int2(int(uOutputSize.x) - 1, int(uOutputSize.y) - 1));
    float4 src = tComposite.Load(int3(px, 0));
    float3 c = max(src.rgb, 0.0f);

    if (uIsHdr10Pq != 0u)
    {
        float3 c2020 = max(rec709ToRec2020(c), 0.0f);
        float maxNits = max(uHdrPeakLuminanceNits, uHdrPaperWhiteNits);
        float3 nits = min(c2020 * uHdrPaperWhiteNits, maxNits);
        float3 pq = linearToSt2084Pq(nits / 10000.0f);
        return float4(pq, 1.0f);
    }

    if (uTransferIndex == 1u)
    {
        c = 1.0f - pow(max(1.0f - saturate(c), 0.0f), max(uLegacyGamma, 0.01f));
        return float4(saturate(c), 1.0f);
    }

    if (uTransferIndex == 3u)
    {
        float3 reinhard = pow(max(c / (1.0f + c), 0.0f), 1.0f / 2.2f);
        c = lerp(c, reinhard, saturate(uTonemapMix));
        return float4(saturate(c), 1.0f);
    }

    float exposureScale = lerp(1.0f, clamp(uManualExposure, 0.5f, 4.0f), saturate(uTonemapMix));
    return float4(saturate(c * exposureScale), 1.0f);
}
)";

        Com<ID3DBlob> vs, ps, err, sig;
        HRESULT hr = compileCachedD3DShader(
            kPresentShaderHlsl, sizeof(kPresentShaderHlsl) - 1,
            "M7PresentShader", nullptr, nullptr, "vsMain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &err);
        if (FAILED(hr)) return hr;

        err.Reset();
        hr = compileCachedD3DShader(
            kPresentShaderHlsl, sizeof(kPresentShaderHlsl) - 1,
            "M7PresentShader", nullptr, nullptr, "psMain", "ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &err);
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 1;
        srvRange.BaseShaderRegister = 0;

        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable.NumDescriptorRanges = 1;
        params[0].DescriptorTable.pDescriptorRanges = &srvRange;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants.ShaderRegister = 0;
        params[1].Constants.Num32BitValues = sizeof(GpuPresentConstants) / sizeof(std::uint32_t);
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samp{};
        samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samp.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        samp.MaxLOD = D3D12_FLOAT32_MAX;
        samp.ShaderRegister = 0;
        samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rootDesc{};
        rootDesc.NumParameters = 2;
        rootDesc.pParameters = params;
        rootDesc.NumStaticSamplers = 1;
        rootDesc.pStaticSamplers = &samp;
        rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
        if (FAILED(hr)) return hr;

        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice.Get(), 0, sig->GetBufferPointer(), sig->GetBufferSize(), &mPresentRootSig);
        }
        else
        {
            hr = mDevice->CreateRootSignature(
                0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&mPresentRootSig));
        }
        if (FAILED(hr)) return hr;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = mPresentRootSig.Get();
        psoDesc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        psoDesc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        psoDesc.RasterizerState.DepthClipEnable = TRUE;
        psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        psoDesc.SampleDesc.Count = 1;

        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice.Get(), psoDesc, &mPsoPresentSdrRgba8);
        }
        else
        {
            hr = mDevice->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&mPsoPresentSdrRgba8));
        }
        if (FAILED(hr)) return hr;

        psoDesc.RTVFormats[0] = DXGI_FORMAT_R10G10B10A2_UNORM;
        if (mPsoCache)
        {
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice.Get(), psoDesc, &mPsoPresentHdr10Rgb10A2);
        }
        else
        {
            hr = mDevice->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&mPsoPresentHdr10Rgb10A2));
        }
        return hr;
    }

    std::uint32_t releaseSwapChainBackBufferReferences() noexcept
    {
        std::uint32_t releasedCount = 0;
        for (std::size_t i = 0; i < kSwapChainBufferCount; ++i)
        {
            if (mSwapChainBuffers[i])
            {
                mSwapChainBuffers[i].Reset();
                ++releasedCount;
                ++mReleasedBackBufferRefsTotal;
            }
        }
        return releasedCount;
    }

    HRESULT acquireSwapChainBackBuffers()
    {
        if (!mSwapChain || !mSwapChainRtvHeap)
            return E_UNEXPECTED;

        const DXGI_FORMAT fmt = dxgiFormatForOutputMode(mOutputMode);
        D3D12_CPU_DESCRIPTOR_HANDLE rtvBase = mSwapChainRtvHeap->GetCPUDescriptorHandleForHeapStart();

        for (UINT i = 0; i < kSwapChainBufferCount; ++i)
        {
            mSwapChainBuffers[i].Reset();
            HRESULT hr = mSwapChain->GetBuffer(i, IID_PPV_ARGS(&mSwapChainBuffers[i]));
            if (FAILED(hr) || !mSwapChainBuffers[i])
                return FAILED(hr) ? hr : E_FAIL;

            D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
            rtvDesc.Format = fmt;
            rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            D3D12_CPU_DESCRIPTOR_HANDLE h = rtvBase;
            h.ptr += static_cast<SIZE_T>(i) * mRtvStride;
            mDevice->CreateRenderTargetView(mSwapChainBuffers[i].Get(), &rtvDesc, h);
        }
        return S_OK;
    }

    void destroySwapChainUnchecked() noexcept
    {
        (void)releaseSwapChainBackBufferReferences();
        if (mFrameLatencyWaitableObject)
        {
            CloseHandle(mFrameLatencyWaitableObject);
            mFrameLatencyWaitableObject = nullptr;
        }
        mSwapChain.Reset();
    }

    HRESULT createSwapChainForMainWindow(HWND hwnd, Extent outputExtent, NativeSwapChainOutputMode outputMode)
    {
        if (!hwnd || !IsWindow(hwnd) || !outputExtent.valid() || !mDxgiFactory || !mQueue)
            return E_INVALIDARG;

        destroySwapChainUnchecked();

        mOutputMode = outputMode;
        const DXGI_FORMAT fmt = dxgiFormatForOutputMode(outputMode);
        const DXGI_COLOR_SPACE_TYPE colorSpace = dxgiColorSpaceForOutputMode(outputMode);

        mSwapChainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        if (mAllowTearingSupported)
            mSwapChainFlags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

        DXGI_SWAP_CHAIN_DESC1 scd{};
        scd.Width = outputExtent.width;
        scd.Height = outputExtent.height;
        scd.Format = fmt;
        scd.Stereo = FALSE;
        scd.SampleDesc.Count = 1;
        scd.SampleDesc.Quality = 0;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = kSwapChainBufferCount;
        scd.Scaling = DXGI_SCALING_STRETCH;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        scd.Flags = mSwapChainFlags;

        Com<IDXGISwapChain1> sc1;
        HRESULT hr = mDxgiFactory->CreateSwapChainForHwnd(
            mQueue.Get(), hwnd, &scd, nullptr, nullptr, &sc1);
        if (FAILED(hr) || !sc1)
            return FAILED(hr) ? hr : E_FAIL;

        hr = mDxgiFactory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        if (FAILED(hr)) return hr;

        hr = sc1.As(&mSwapChain);
        if (FAILED(hr) || !mSwapChain)
            return FAILED(hr) ? hr : E_FAIL;

        hr = mSwapChain->SetMaximumFrameLatency(2u);
        if (FAILED(hr)) return hr;

        mFrameLatencyWaitableObject = mSwapChain->GetFrameLatencyWaitableObject();
        if (!mFrameLatencyWaitableObject)
            return E_FAIL;

        // Apply target color space (G22_NONE_P709 for SDR, G2084_NONE_P2020 for HDR10)
        UINT colorSpaceSupport = 0u;
        if (SUCCEEDED(mSwapChain->CheckColorSpaceSupport(colorSpace, &colorSpaceSupport)) &&
            (colorSpaceSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0u)
        {
            (void)mSwapChain->SetColorSpace1(colorSpace);
        }

        return acquireSwapChainBackBuffers();
    }

public:
    NativeMainWindowPresenter() = default;
    ~NativeMainWindowPresenter()
    {
        shutdown();
    }
    NativeMainWindowPresenter(const NativeMainWindowPresenter&) = delete;
    NativeMainWindowPresenter& operator=(const NativeMainWindowPresenter&) = delete;

    HRESULT initialize(
        ID3D12Device* device,
        ID3D12CommandQueue* queue,
        NativeUiHudToolsGpuExecutor* uiExecutor,
        NativeAssetCache* assetCache,
        NativeResourceArena* resourceArena,
        Config initialConfig,
        NativeUpscaleMode upscaleMode = NativeUpscaleMode::NativeTemporalUpscale,
        DlssQuality dlssQuality = DlssQuality::Quality)
    {
        if (!device || !queue || !uiExecutor || !assetCache || !resourceArena || !initialConfig.valid())
            return E_INVALIDARG;

        shutdown();

        mDevice = device;
        mQueue = queue;
        mUiExecutor = uiExecutor;
        mAssetCache = assetCache;
        mResourceArena = resourceArena;
        mCurrentConfig = initialConfig;
        mUpscaleMode = upscaleMode;
        mDlssQuality = dlssQuality;

        HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&mDxgiFactory));
        if (FAILED(hr)) return hr;

        Com<IDXGIFactory5> factory5;
        if (SUCCEEDED(mDxgiFactory.As(&factory5)) && factory5)
        {
            BOOL allowTearing = FALSE;
            if (SUCCEEDED(factory5->CheckFeatureSupport(
                    DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing))))
            {
                mAllowTearingSupported = (allowTearing == TRUE);
            }
        }

        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.NumDescriptors = kSwapChainBufferCount;
        hr = mDevice->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&mSwapChainRtvHeap));
        if (FAILED(hr)) return hr;
        mRtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc{};
        srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvHeapDesc.NumDescriptors = 1;
        srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = mDevice->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&mPresentSrvHeap));
        if (FAILED(hr)) return hr;

        hr = createPresentationPipelines();
        if (FAILED(hr)) return hr;

        for (std::size_t i = 0; i < kSwapChainBufferCount; ++i)
        {
            hr = mDevice->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&mPresentAllocators[i]));
            if (FAILED(hr)) return hr;
        }

        hr = mDevice->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT,
            mPresentAllocators[0].Get(), mPsoPresentSdrRgba8.Get(),
            IID_PPV_ARGS(&mPresentCmdList));
        if (FAILED(hr)) return hr;
        hr = mPresentCmdList->Close();
        if (FAILED(hr)) return hr;

        hr = mDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mPresentFence));
        if (FAILED(hr)) return hr;
        mPresentFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!mPresentFenceEvent)
            return HRESULT_FROM_WIN32(GetLastError());

        mActivePresenter = Presenter::Legacy;
        mHandoffState = PresenterHandoffState::LegacyActive;
        mWindowState = NativeWindowPresentationState::Windowed;
        mOutputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
        NativeDisplayPolicyInput defaultPolicyIn{};
        (void)selectNativeDisplayPolicy(defaultPolicyIn, mDisplayPolicy);
        mSdrToneMap = toSdrToneMapConfig(mDisplayPolicy);

        mInitialized = true;
        return S_OK;
    }

    void shutdown() noexcept
    {
        if (mPresentFence && mPresentFenceEvent && mLastSubmittedPresentFence > 0 &&
            mHandoffState != PresenterHandoffState::StoppedUnsafeOwnership &&
            !mSimulatedHoldActive)
        {
            if (mPresentFence->GetCompletedValue() < mLastSubmittedPresentFence)
            {
                (void)mPresentFence->SetEventOnCompletion(mLastSubmittedPresentFence, mPresentFenceEvent);
                (void)WaitForSingleObject(mPresentFenceEvent, 5000);
            }
        }
        destroySwapChainUnchecked();
        if (mPresentFenceEvent)
        {
            CloseHandle(mPresentFenceEvent);
            mPresentFenceEvent = nullptr;
        }
        mPresentFence.Reset();
        mPresentReadbackBuffer.Reset();
        mPresentReadbackCapacity = 0;
        mPresentCmdList.Reset();
        for (auto& a : mPresentAllocators) a.Reset();
        mPsoPresentSdrRgba8.Reset();
        mPsoPresentHdr10Rgb10A2.Reset();
        mPresentRootSig.Reset();
        mPresentSrvHeap.Reset();
        mSwapChainRtvHeap.Reset();
        mDxgiFactory.Reset();
        mDevice.Reset();
        mQueue.Reset();
        mHwnd = nullptr;
        mActivePresenter = Presenter::Legacy;
        mHandoffState = PresenterHandoffState::LegacyActive;
        mQuarantinedUnretiredReservation = 0;
        mQuarantinedHoldFenceVal = 0;
        mQuarantinedHoldAssetIds.clear();
        mInitialized = false;
    }

    // Detach only the DXGI swapchain from mHwnd so a new epoch's presenter can bind mHwnd,
    // while strictly retaining all poisoned D3D12 command lists, allocators, descriptor heaps,
    // readback buffers, unretired reservations, and asset hold fences in quarantine!
    void detachSwapChainForEpochQuarantine() noexcept
    {
        destroySwapChainUnchecked();
        mHwnd = nullptr;
        mHandoffState = PresenterHandoffState::StoppedUnsafeOwnership;
        mActivePresenter = Presenter::None;
    }

    bool hasRetainedPresentationCommandResources() const noexcept
    {
        return mPresentCmdList != nullptr &&
            mPresentAllocators[0] != nullptr &&
            mPresentSrvHeap != nullptr &&
            mSwapChainRtvHeap != nullptr;
    }

    // ========================================================================
    // Ownership & Handoff State Inspection
    // ========================================================================
    Presenter activePresenter() const noexcept { return mActivePresenter; }
    PresenterHandoffState handoffState() const noexcept { return mHandoffState; }
    NativeWindowPresentationState windowState() const noexcept { return mWindowState; }
    NativeSwapChainOutputMode outputMode() const noexcept { return mOutputMode; }
    SdrToneMapConfig currentSdrToneMapConfig() const noexcept { return mSdrToneMap; }
    float dpiScale() const noexcept { return mDpiScale; }
    Config currentConfig() const noexcept { return mCurrentConfig; }
    bool allowTearingSupported() const noexcept { return mAllowTearingSupported; }
    bool isDxgiSwapChainBound() const noexcept { return mSwapChain != nullptr; }
    HWND boundHwnd() const noexcept { return mHwnd; }

    // Legacy GL swapBuffers() MUST be suppressed whenever the presenter is not in LegacyActive.
    bool shouldSuppressLegacyGlSwapBuffers() const noexcept
    {
        return mHandoffState != PresenterHandoffState::LegacyActive;
    }

    std::uint64_t effectiveCompletedPresentFence() const noexcept
    {
        const std::uint64_t hwCompleted = mPresentFence ? mPresentFence->GetCompletedValue() : 0ull;
        if (mSimulatedHoldActive && mSimulatedInFlightHoldFence > 0)
        {
            return std::min(hwCompleted, mSimulatedInFlightHoldFence - 1ull);
        }
        return hwCompleted;
    }

    std::uint64_t lastSubmittedPresentFence() const noexcept { return mLastSubmittedPresentFence; }
    std::uint64_t presentedFrameCount() const noexcept { return mPresentedFrameCount; }
    std::uint64_t minimizedSkippedPresentCount() const noexcept { return mMinimizedSkippedPresentCount; }
    std::uint64_t waitableObjectWaitCount() const noexcept { return mWaitableObjectWaitCount; }
    std::uint64_t resizeBuffersCount() const noexcept { return mResizeBuffersCount; }
    std::uint64_t resizeDeferredWhileInFlightCount() const noexcept { return mResizeDeferredWhileInFlightCount; }
    std::uint64_t releasedBackBufferRefsTotal() const noexcept { return mReleasedBackBufferRefsTotal; }
    std::uint64_t windowStateTransitionCount() const noexcept { return mWindowStateTransitionCount; }
    std::uint64_t dpiSwitchCount() const noexcept { return mDpiSwitchCount; }
    std::uint64_t monitorSwitchCount() const noexcept { return mMonitorSwitchCount; }
    std::uint64_t outputModeSwitchCount() const noexcept { return mOutputModeSwitchCount; }
    std::uint64_t recoveryBannerFramesPresented() const noexcept { return mRecoveryBannerFramesPresented; }

    void setPipelineCache(NativePipelineCache* psoCache) noexcept { mPsoCache = psoCache; }

    std::uint32_t swapChainBackBuffersHeldCount() const noexcept
    {
        std::uint32_t held = 0;
        for (const auto& buf : mSwapChainBuffers)
        {
            if (buf) ++held;
        }
        return held;
    }

    std::size_t quarantinedAssetHoldCount() const noexcept
    {
        return mQuarantinedHoldAssetIds.size();
    }

    Id quarantinedUnretiredReservation() const noexcept
    {
        return mQuarantinedUnretiredReservation;
    }

    NativePresenterOwnershipTelemetry ownershipTelemetry() const noexcept
    {
        NativePresenterOwnershipTelemetry t{};
        t.activePresenter = mActivePresenter;
        t.handoffState = mHandoffState;
        t.legacyGlSwapBuffersSuppressed = shouldSuppressLegacyGlSwapBuffers();
        t.dxgiSwapChainBound = (mSwapChain != nullptr);
        t.legacyToNativeHandoffs = mLegacyToNativeHandoffs;
        t.nativeToLegacyHandoffs = mNativeToLegacyHandoffs;
        t.drainDeferredWhileInFlightCount = mDrainDeferredWhileInFlightCount;
        t.unsafeOwnershipQuarantineCount = mUnsafeOwnershipQuarantineCount;
        t.glAndDxgiSimultaneousPresentCount = mGlAndDxgiSimultaneousPresentCount;
        t.lastSubmittedPresentFence = mLastSubmittedPresentFence;
        t.lastCompletedPresentFence = effectiveCompletedPresentFence();
        return t;
    }

    // Deterministic delayed-fence injection for testing in-flight drain & ResizeBuffers backpressure
    void simulateInFlightPresentFenceHold(std::uint64_t unretiredFenceValue) noexcept
    {
        mSimulatedInFlightHoldFence = unretiredFenceValue;
        mSimulatedHoldActive = (unretiredFenceValue > 0);
        if (mLastSubmittedPresentFence < unretiredFenceValue)
            mLastSubmittedPresentFence = unretiredFenceValue;
        if (mSimulatedHoldActive && mAssetCache)
        {
            (void)mAssetCache->extendConsumerFence(
                NativeUiHudToolsGpuExecutor::solidWhiteAssetId(), unretiredFenceValue);
        }
    }

    void releaseSimulatedInFlightPresentFenceHold() noexcept
    {
        const std::uint64_t heldVal = mSimulatedInFlightHoldFence;
        mSimulatedHoldActive = false;
        mSimulatedInFlightHoldFence = 0;
        if (mQueue && mPresentFence && mPresentFence->GetCompletedValue() < mLastSubmittedPresentFence)
        {
            (void)mQueue->Signal(mPresentFence.Get(), mLastSubmittedPresentFence);
            if (mPresentFenceEvent)
            {
                (void)mPresentFence->SetEventOnCompletion(mLastSubmittedPresentFence, mPresentFenceEvent);
                (void)WaitForSingleObject(mPresentFenceEvent, 5000);
            }
        }
        if (heldVal > 0 && mAssetCache)
        {
            (void)mAssetCache->releaseConsumerHoldFence(
                NativeUiHudToolsGpuExecutor::solidWhiteAssetId(), heldVal, mLastSubmittedPresentFence);
            (void)mAssetCache->retire(mLastSubmittedPresentFence);
        }
        if (heldVal > 0 && mResourceArena)
        {
            (void)mResourceArena->retire(mLastSubmittedPresentFence);
        }
    }

    // Deterministic Present failure injection for testing mid-Present DXGI_ERROR_DEVICE_REMOVED quarantine
    void simulatePresentFailureNextFrame(HRESULT failureHr) noexcept
    {
        mSimulatedPresentFailureHr = failureHr;
        mSimulatedPresentFailureActive = FAILED(failureHr);
    }

    // ========================================================================
    // Exclusive Backend Handoff: Legacy <-> Native & Quarantine
    // ========================================================================
    HRESULT prepareAndCompleteLegacyToNativeHandoff(
        HWND hwnd,
        Config config,
        NativeSwapChainOutputMode outputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
        const NativeDisplayPolicyInput& policyInput = {})
    {
        if (!mInitialized || !hwnd || !IsWindow(hwnd) || !config.valid())
            return E_INVALIDARG;
        if (mHandoffState == PresenterHandoffState::StoppedUnsafeOwnership)
            return DXGI_ERROR_DEVICE_REMOVED;

        NativeDisplayPolicy evaluated{};
        if (!selectNativeDisplayPolicy(policyInput, evaluated))
            return E_INVALIDARG;
        const SdrToneMapConfig sdrCfg = toSdrToneMapConfig(evaluated);
        if (!sdrCfg.valid())
            return E_INVALIDARG;

        mHandoffState = PresenterHandoffState::PreparingNativeHandoff;
        mHwnd = hwnd;
        mCurrentMonitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        mCurrentConfig = config;
        mDisplayPolicy = evaluated;
        mSdrToneMap = sdrCfg;

        HRESULT hr = createSwapChainForMainWindow(hwnd, config.output, outputMode);
        if (FAILED(hr))
        {
            mHandoffState = PresenterHandoffState::StoppedUnsafeOwnership;
            mActivePresenter = Presenter::None;
            ++mUnsafeOwnershipQuarantineCount;
            return hr;
        }

        mActivePresenter = Presenter::Native;
        mHandoffState = PresenterHandoffState::NativeActive;
        ++mLegacyToNativeHandoffs;
        return S_OK;
    }

    HRESULT beginNativeToLegacyDrain() noexcept
    {
        if (!mInitialized) return E_UNEXPECTED;
        if (mHandoffState == PresenterHandoffState::StoppedUnsafeOwnership)
            return DXGI_ERROR_DEVICE_REMOVED;
        if (mHandoffState == PresenterHandoffState::LegacyActive)
            return S_OK;

        mHandoffState = PresenterHandoffState::DrainingNativeToLegacy;
        mDrainTargetFence = mLastSubmittedPresentFence;
        return S_OK;
    }

    HRESULT tryCompleteNativeToLegacyDrain() noexcept
    {
        if (!mInitialized) return E_UNEXPECTED;
        if (mHandoffState == PresenterHandoffState::StoppedUnsafeOwnership)
            return DXGI_ERROR_DEVICE_REMOVED;
        if (mHandoffState == PresenterHandoffState::LegacyActive)
            return S_OK;

        if (mHandoffState != PresenterHandoffState::DrainingNativeToLegacy)
        {
            mHandoffState = PresenterHandoffState::DrainingNativeToLegacy;
            mDrainTargetFence = mLastSubmittedPresentFence;
        }

        // Refuse handoff while any submitted D3D12 frame or consumer hold lease is still in flight!
        const bool fenceStillInFlight = (effectiveCompletedPresentFence() < mDrainTargetFence);
        const auto cacheRes = mAssetCache ? mAssetCache->queryResidency() : NativeAssetResidencyReport{};
        const auto arenaStats = mResourceArena ? mResourceArena->stats() : NativeResourceArenaStats{};
        const bool whiteHoldInFlight = mAssetCache
            ? (mAssetCache->textureMaxConsumerFenceValue(NativeUiHudToolsGpuExecutor::solidWhiteAssetId()) >
               mAssetCache->completedFenceValue())
            : false;
        const bool assetHoldInFlight =
            whiteHoldInFlight ||
            (cacheRes.pendingUploadStagingBytes > 0 || cacheRes.pendingRetirementCount > 0);
        const bool arenaHoldInFlight =
            (arenaStats.uploadInFlightBytes > 0 || arenaStats.cbvInFlightBytes > 0 ||
             arenaStats.srvInFlight > 0 || arenaStats.samplerInFlight > 0);
        if (fenceStillInFlight || assetHoldInFlight || arenaHoldInFlight)
        {
            ++mDrainDeferredWhileInFlightCount;
            return DXGI_ERROR_WAS_STILL_DRAWING;
        }

        destroySwapChainUnchecked();
        mActivePresenter = Presenter::Legacy;
        mHandoffState = PresenterHandoffState::LegacyActive;
        ++mNativeToLegacyHandoffs;
        return S_OK;
    }

    void enterUnsafeOwnershipStop() noexcept
    {
        mHandoffState = PresenterHandoffState::StoppedUnsafeOwnership;
        mActivePresenter = Presenter::None;
        ++mUnsafeOwnershipQuarantineCount;
    }

    HRESULT recoverFromUnsafeOwnershipOnNewEpoch(
        Id newDeviceEpoch,
        HWND hwnd,
        Config config,
        NativeSwapChainOutputMode outputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709)
    {
        if (!mInitialized || newDeviceEpoch == 0 || !hwnd || !config.valid())
            return E_INVALIDARG;

        mSimulatedPresentFailureActive = false;
        mSimulatedPresentFailureHr = S_OK;

        if (mQuarantinedUnretiredReservation != 0 && mUiExecutor &&
            mUiExecutor->worldExecutor() && mUiExecutor->worldExecutor()->timeline())
        {
            Submission* timeline = mUiExecutor->worldExecutor()->timeline();
            (void)timeline->finishConsumers(mQuarantinedUnretiredReservation);
            (void)timeline->waitRetired(mQuarantinedUnretiredReservation, 5000);
            mQuarantinedUnretiredReservation = 0;
        }
        if (!mQuarantinedHoldAssetIds.empty() && mAssetCache)
        {
            const std::uint64_t finalFence = std::max(mLastSubmittedPresentFence, mQuarantinedHoldFenceVal);
            if (mQueue && mPresentFence && mPresentFence->GetCompletedValue() < finalFence)
            {
                (void)mQueue->Signal(mPresentFence.Get(), finalFence);
                if (mPresentFenceEvent)
                {
                    (void)mPresentFence->SetEventOnCompletion(finalFence, mPresentFenceEvent);
                    (void)WaitForSingleObject(mPresentFenceEvent, 5000);
                }
            }
            for (Id assetId : mQuarantinedHoldAssetIds)
            {
                (void)mAssetCache->releaseConsumerHoldFence(assetId, mQuarantinedHoldFenceVal, finalFence);
            }
            mQuarantinedHoldAssetIds.clear();
            mQuarantinedHoldFenceVal = 0;
            (void)mAssetCache->retire(finalFence);
            if (mResourceArena)
                (void)mResourceArena->retire(finalFence);
        }

        releaseSimulatedInFlightPresentFenceHold();
        destroySwapChainUnchecked();
        mActivePresenter = Presenter::Legacy;
        mHandoffState = PresenterHandoffState::LegacyActive;
        return prepareAndCompleteLegacyToNativeHandoff(hwnd, config, outputMode);
    }

    // ========================================================================
    // Window Lifecycle: ResizeBuffers, Minimize/Maximize/Restore, Fullscreen, DPI & SDR/HDR
    // ========================================================================
    HRESULT tryResizeSwapChain(
        Extent newRenderExtent,
        Extent newOutputExtent,
        bool allowWaitForInFlight = true)
    {
        if (!mInitialized) return E_UNEXPECTED;
        if (mHandoffState == PresenterHandoffState::StoppedUnsafeOwnership)
            return DXGI_ERROR_DEVICE_REMOVED;

        // Zero extent indicates window minimization (iconic state)
        if (newOutputExtent.width == 0 || newOutputExtent.height == 0)
        {
            mWindowState = NativeWindowPresentationState::Minimized;
            ++mWindowStateTransitionCount;
            return S_OK;
        }

        if (!newRenderExtent.valid() || !newOutputExtent.valid())
            return E_INVALIDARG;

        // Check in-flight fence completion before releasing swapchain backbuffer references
        if (effectiveCompletedPresentFence() < mLastSubmittedPresentFence)
        {
            if (!allowWaitForInFlight || mSimulatedHoldActive)
            {
                ++mResizeDeferredWhileInFlightCount;
                return DXGI_ERROR_WAS_STILL_DRAWING;
            }
            if (mPresentFence && mPresentFenceEvent)
            {
                (void)mPresentFence->SetEventOnCompletion(mLastSubmittedPresentFence, mPresentFenceEvent);
                (void)WaitForSingleObject(mPresentFenceEvent, 5000);
            }
        }

        if (mHwnd && IsWindow(mHwnd))
        {
            RECT r{0, 0, static_cast<LONG>(newOutputExtent.width), static_cast<LONG>(newOutputExtent.height)};
            const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(mHwnd, GWL_STYLE));
            AdjustWindowRect(&r, style, FALSE);
            SetWindowPos(
                mHwnd, nullptr, 0, 0,
                r.right - r.left, r.bottom - r.top,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        if (mSwapChain)
        {
            const std::uint32_t released = releaseSwapChainBackBufferReferences();
            if (released != kSwapChainBufferCount)
                return E_UNEXPECTED;

            const DXGI_FORMAT fmt = dxgiFormatForOutputMode(mOutputMode);
            HRESULT hr = mSwapChain->ResizeBuffers(
                kSwapChainBufferCount,
                newOutputExtent.width,
                newOutputExtent.height,
                fmt,
                mSwapChainFlags);
            if (FAILED(hr)) return hr;

            hr = acquireSwapChainBackBuffers();
            if (FAILED(hr)) return hr;

            ++mResizeBuffersCount;
        }

        mCurrentConfig = Config{newRenderExtent, newOutputExtent};
        if (mUiExecutor)
        {
            HRESULT hr = mUiExecutor->reconfigure(mCurrentConfig, mUpscaleMode, mDlssQuality);
            if (FAILED(hr)) return hr;
        }
        mPendingResizeReset = true;
        if (mWindowState == NativeWindowPresentationState::Minimized)
        {
            mWindowState = NativeWindowPresentationState::Windowed;
            ++mWindowStateTransitionCount;
        }
        return S_OK;
    }

    HRESULT transitionWindowState(
        NativeWindowPresentationState targetState,
        Extent newRenderExtent,
        Extent newOutputExtent)
    {
        if (!mInitialized) return E_UNEXPECTED;
        if (targetState == NativeWindowPresentationState::Minimized)
        {
            mWindowState = NativeWindowPresentationState::Minimized;
            ++mWindowStateTransitionCount;
            return S_OK;
        }

        HRESULT hr = tryResizeSwapChain(newRenderExtent, newOutputExtent, true);
        if (FAILED(hr)) return hr;

        if (mWindowState != targetState)
        {
            mWindowState = targetState;
            ++mWindowStateTransitionCount;
        }
        return S_OK;
    }

    HRESULT handleDpiAndMonitorChange(
        float newDpiScale,
        HMONITOR newMonitor,
        Extent newRenderExtent,
        Extent newOutputExtent)
    {
        if (!mInitialized || !std::isfinite(newDpiScale) || newDpiScale < 1.0f || newDpiScale > 2.0f)
            return E_INVALIDARG;

        if (std::abs(newDpiScale - mDpiScale) > 1e-4f)
        {
            mDpiScale = newDpiScale;
            ++mDpiSwitchCount;
        }
        if (newMonitor != mCurrentMonitor)
        {
            mCurrentMonitor = newMonitor;
            ++mMonitorSwitchCount;
        }
        if (newOutputExtent.width != mCurrentConfig.output.width ||
            newOutputExtent.height != mCurrentConfig.output.height ||
            newRenderExtent.width != mCurrentConfig.render.width ||
            newRenderExtent.height != mCurrentConfig.render.height)
        {
            return tryResizeSwapChain(newRenderExtent, newOutputExtent, true);
        }
        return S_OK;
    }

    HRESULT setSwapChainOutputMode(
        NativeSwapChainOutputMode newMode,
        const NativeDisplayPolicyInput& policyInput)
    {
        if (!mInitialized) return E_UNEXPECTED;
        NativeDisplayPolicy evaluated{};
        if (!selectNativeDisplayPolicy(policyInput, evaluated))
            return E_INVALIDARG;
        const SdrToneMapConfig sdrCfg = toSdrToneMapConfig(evaluated);
        if (!sdrCfg.valid())
            return E_INVALIDARG;

        mDisplayPolicy = evaluated;
        mSdrToneMap = sdrCfg;
        if (newMode == mOutputMode)
            return S_OK;

        if (effectiveCompletedPresentFence() < mLastSubmittedPresentFence)
        {
            if (mSimulatedHoldActive)
                return DXGI_ERROR_WAS_STILL_DRAWING;
            if (mPresentFence && mPresentFenceEvent)
            {
                (void)mPresentFence->SetEventOnCompletion(mLastSubmittedPresentFence, mPresentFenceEvent);
                (void)WaitForSingleObject(mPresentFenceEvent, 5000);
            }
        }

        mOutputMode = newMode;
        if (mSwapChain)
        {
            const std::uint32_t released = releaseSwapChainBackBufferReferences();
            if (released != kSwapChainBufferCount)
                return E_UNEXPECTED;

            const DXGI_FORMAT fmt = dxgiFormatForOutputMode(mOutputMode);
            const DXGI_COLOR_SPACE_TYPE cs = dxgiColorSpaceForOutputMode(mOutputMode);
            HRESULT hr = mSwapChain->ResizeBuffers(
                kSwapChainBufferCount,
                mCurrentConfig.output.width,
                mCurrentConfig.output.height,
                fmt,
                mSwapChainFlags);
            if (FAILED(hr)) return hr;

            UINT csSupport = 0u;
            if (SUCCEEDED(mSwapChain->CheckColorSpaceSupport(cs, &csSupport)) &&
                (csSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0u)
            {
                (void)mSwapChain->SetColorSpace1(cs);
            }

            hr = acquireSwapChainBackBuffers();
            if (FAILED(hr)) return hr;
        }

        ++mOutputModeSwitchCount;
        return S_OK;
    }

    // ========================================================================
    // Full Main-Window Frame Admission, M6 Execution & SwapChain Present
    // ========================================================================
    HRESULT presentMainWindowFrame(
        HWND hwnd,
        const NativeMainWindowPresentPacket& packet,
        NativeGlAuditTracker& glTracker,
        NativeMainWindowPresentReceipt& outReceipt)
    {
        outReceipt = {};
        if (!mInitialized || !mUiExecutor || !mAssetCache || !mResourceArena)
            return E_UNEXPECTED;

        outReceipt.activePresenterBefore = mActivePresenter;
        outReceipt.windowState = mWindowState;

        const std::uint64_t tInputUs = (packet.inputSampleTimestampUs > 0)
            ? packet.inputSampleTimestampUs
            : sampleMonotonicMicroseconds();
        if (mMonotonicTimestampCursorUs < tInputUs)
            mMonotonicTimestampCursorUs = tInputUs;

        // 1. Evaluate whole-frame admission from PoolInventory + AdmissionInput
        AdmissionInput admIn = packet.admissionInput;
        admIn.presenter = mActivePresenter;
        const Admission adm = evaluateWholeFrameAdmission(packet.frameInventory, admIn);
        const std::uint64_t tAdmitUs = sampleMonotonicMicroseconds();
        outReceipt.admission = adm;

        // 2. Handle AdmissionAction::Stop (Device failure or unowned HWND)
        if (adm.action == AdmissionAction::Stop)
        {
            enterUnsafeOwnershipStop();
            outReceipt.activePresenterAfter = mActivePresenter;
            outReceipt.handoffStateAfter = mHandoffState;
            outReceipt.legacyGlSwapBuffersSuppressed = shouldSuppressLegacyGlSwapBuffers();
            return DXGI_ERROR_DEVICE_REMOVED;
        }

        // 3. Handle AdmissionAction::LegacyFrame (Legacy presenter owns HWND)
        if (adm.action == AdmissionAction::LegacyFrame)
        {
            outReceipt.activePresenterAfter = mActivePresenter;
            outReceipt.handoffStateAfter = mHandoffState;
            outReceipt.legacyGlSwapBuffersSuppressed = shouldSuppressLegacyGlSwapBuffers();
            return S_OK;
        }

        // 4. Handle AdmissionAction::DrainToLegacy (Missing pass, lost readiness, or native disabled while NativeActive)
        if (adm.action == AdmissionAction::DrainToLegacy)
        {
            if (packet.missingPassRecoveryPolicy ==
                    NativeMissingPassRecoveryPolicy::RenderNativeRecoveryBannerKeepNativeOwner &&
                mHandoffState == PresenterHandoffState::NativeActive &&
                mSwapChain != nullptr)
            {
                // Render the M6 non-freezing error/recovery banner on the native swapchain
                // so a half-rendered GL frame NEVER hides a missing native pass!
                NativeMainWindowPresentPacket recoveryPkt = packet;
                recoveryPkt.m6FramePacket.loginAndRecovery.errorRecoveryBannerActive = true;
                recoveryPkt.m6FramePacket.loginAndRecovery.errorBannerWidgetId = 9901u;
                recoveryPkt.m6FramePacket.loginAndRecovery.retryButtonWidgetId = 9902u;
                recoveryPkt.m6FramePacket.loginAndRecovery.errorBannerText =
                    std::string("NATIVE PASS BLOCKED: ") + admissionReasonName(adm.reason);
                outReceipt.recoveryBannerRenderedOnNativeSwapChain = true;
                ++mRecoveryBannerFramesPresented;
                return executeAndPresentOnSwapChain(
                    recoveryPkt, tInputUs, tAdmitUs, glTracker, outReceipt);
            }
            else
            {
                (void)beginNativeToLegacyDrain();
                HRESULT drainHr = tryCompleteNativeToLegacyDrain();
                outReceipt.activePresenterAfter = mActivePresenter;
                outReceipt.handoffStateAfter = mHandoffState;
                outReceipt.legacyGlSwapBuffersSuppressed = shouldSuppressLegacyGlSwapBuffers();
                return drainHr;
            }
        }

        // 5. Handle AdmissionAction::PrepareNativeHandoff (Transition Legacy -> Native)
        if (adm.action == AdmissionAction::PrepareNativeHandoff)
        {
            HRESULT handoffHr = prepareAndCompleteLegacyToNativeHandoff(
                hwnd, admIn.config, packet.outputMode, packet.displayPolicyInput);
            if (FAILED(handoffHr))
            {
                outReceipt.activePresenterAfter = mActivePresenter;
                outReceipt.handoffStateAfter = mHandoffState;
                outReceipt.legacyGlSwapBuffersSuppressed = shouldSuppressLegacyGlSwapBuffers();
                return handoffHr;
            }
        }

        // 6. Execute admitted NativeFrame on the active DXGI swapchain
        return executeAndPresentOnSwapChain(packet, tInputUs, tAdmitUs, glTracker, outReceipt);
    }

private:
    HRESULT executeAndPresentOnSwapChain(
        const NativeMainWindowPresentPacket& packet,
        std::uint64_t tInputUs,
        std::uint64_t tAdmitUs,
        NativeGlAuditTracker& glTracker,
        NativeMainWindowPresentReceipt& outReceipt)
    {
        outReceipt.legacyGlSwapBuffersSuppressed = shouldSuppressLegacyGlSwapBuffers();
        if (!outReceipt.legacyGlSwapBuffersSuppressed)
        {
            ++mGlAndDxgiSimultaneousPresentCount;
            return E_UNEXPECTED;
        }

        // If window is minimized (iconic / 0x0), skip GPU rendering and Present cleanly
        if (mWindowState == NativeWindowPresentationState::Minimized ||
            mCurrentConfig.output.width == 0 || mCurrentConfig.output.height == 0)
        {
            ++mMinimizedSkippedPresentCount;
            outReceipt.minimizedSkippedPresent = true;
            outReceipt.activePresenterAfter = mActivePresenter;
            outReceipt.handoffStateAfter = mHandoffState;
            return S_OK;
        }

        if (!mSwapChain)
            return E_UNEXPECTED;

        // Wait on frame latency waitable object
        bool waitableSignaled = false;
        if (mFrameLatencyWaitableObject)
        {
            const DWORD waitRes = WaitForSingleObjectEx(mFrameLatencyWaitableObject, 1000, TRUE);
            if (waitRes == WAIT_OBJECT_0)
            {
                waitableSignaled = true;
                ++mWaitableObjectWaitCount;
            }
        }

        // Ensure output mode & display policy match packet
        HRESULT hr = setSwapChainOutputMode(packet.outputMode, packet.displayPolicyInput);
        if (FAILED(hr)) return hr;
        outReceipt.evaluatedDisplayPolicy = mDisplayPolicy;
        outReceipt.evaluatedSdrToneMap = mSdrToneMap;

        // Prepare M6 packet with current DPI scale and any pending resize reset
        NativeM6FramePacket m6Pkt = packet.m6FramePacket;
        m6Pkt.dpiScale = mDpiScale;
        if (mPendingResizeReset)
        {
            m6Pkt.explicitReset = Reset::Resize;
            mPendingResizeReset = false;
        }

        // Execute M2-M6 pipeline into slotTargets->finalColor with deferFinalConsumerRetirement = true
        // so m6Res and m6ArenaFence remain unretired until strictly after IDXGISwapChain3::Present!
        hr = mUiExecutor->executeM6Frame(m6Pkt, glTracker, outReceipt.m6Receipt, true);
        if (FAILED(hr)) return hr;

        const Id worldRes = outReceipt.m6Receipt.reservationId;
        const Id m6Res = outReceipt.m6Receipt.m6ConsumerReservationId;
        const std::uint64_t m6ArenaFence = outReceipt.m6Receipt.m6ArenaFenceValue;
        Submission* timeline = mUiExecutor->worldExecutor()
            ? mUiExecutor->worldExecutor()->timeline()
            : nullptr;
        Targets* slotTargets = mUiExecutor->worldExecutor()
            ? mUiExecutor->worldExecutor()->slotTargets(worldRes)
            : nullptr;
        if (!timeline || !slotTargets || !slotTargets->finalColor || m6Res == 0)
            return E_UNEXPECTED;

        // Allocate the present fence value (>= m6ArenaFence and >= m6Res) and extend consumer hold fences BEFORE Present
        const std::uint64_t presentFenceVal =
            std::max<std::uint64_t>(
                std::max<std::uint64_t>(m6ArenaFence, static_cast<std::uint64_t>(m6Res)),
                ++mLastSubmittedPresentFence);
        mLastSubmittedPresentFence = presentFenceVal;

        std::vector<Id> heldAssetIds;
        auto addHeldAsset = [&](Id assetId)
        {
            if (assetId == 0) return;
            if (std::find(heldAssetIds.begin(), heldAssetIds.end(), assetId) == heldAssetIds.end())
            {
                heldAssetIds.push_back(assetId);
                (void)mAssetCache->extendConsumerFence(assetId, presentFenceVal);
            }
        };
        addHeldAsset(NativeUiHudToolsGpuExecutor::solidWhiteAssetId());
        addHeldAsset(mUiExecutor->glyphAtlas().atlasAssetId());
        for (const auto& uiDraw : m6Pkt.frontendUiDraws)
            addHeldAsset(uiDraw.textureAssetId);
        for (const auto& w : m6Pkt.uiWidgets)
            addHeldAsset(w.textureAssetId);
        for (const auto& rtt : m6Pkt.rttPreviews)
            addHeldAsset(rtt.publishedAssetId);

        auto releaseHoldFencesAndAbort = [&]()
        {
            for (Id assetId : heldAssetIds)
            {
                (void)mAssetCache->releaseConsumerHoldFence(assetId, presentFenceVal, presentFenceVal);
            }
            (void)timeline->finishConsumers(m6Res);
            (void)timeline->waitRetired(m6Res, 5000);
        };

        const UINT backIdx = mSwapChain->GetCurrentBackBufferIndex();
        if (backIdx >= kSwapChainBufferCount || !mSwapChainBuffers[backIdx])
        {
            releaseHoldFencesAndAbort();
            return E_UNEXPECTED;
        }
        ID3D12Resource* backBuffer = mSwapChainBuffers[backIdx].Get();

        // Create SRV for slotTargets->finalColor (R16G16B16A16_FLOAT)
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MipLevels = 1;
        mDevice->CreateShaderResourceView(
            slotTargets->finalColor.Get(),
            &srvDesc,
            mPresentSrvHeap->GetCPUDescriptorHandleForHeapStart());

        hr = mPresentAllocators[backIdx]->Reset();
        if (FAILED(hr))
        {
            releaseHoldFencesAndAbort();
            return hr;
        }

        ID3D12PipelineState* activePso =
            (mOutputMode == NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020)
                ? mPsoPresentHdr10Rgb10A2.Get()
                : mPsoPresentSdrRgba8.Get();
        hr = mPresentCmdList->Reset(mPresentAllocators[backIdx].Get(), activePso);
        if (FAILED(hr))
        {
            releaseHoldFencesAndAbort();
            return hr;
        }

        transitionResource(mPresentCmdList.Get(), slotTargets->finalColor.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transitionResource(mPresentCmdList.Get(), backBuffer,
            D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);

        D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle =
            mSwapChainRtvHeap->GetCPUDescriptorHandleForHeapStart();
        rtvHandle.ptr += static_cast<SIZE_T>(backIdx) * mRtvStride;
        mPresentCmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);

        D3D12_VIEWPORT vp{
            0.0f, 0.0f,
            static_cast<float>(mCurrentConfig.output.width),
            static_cast<float>(mCurrentConfig.output.height),
            0.0f, 1.0f};
        D3D12_RECT sc{
            0, 0,
            static_cast<LONG>(mCurrentConfig.output.width),
            static_cast<LONG>(mCurrentConfig.output.height)};
        mPresentCmdList->RSSetViewports(1, &vp);
        mPresentCmdList->RSSetScissorRects(1, &sc);

        ID3D12DescriptorHeap* heaps[] = {mPresentSrvHeap.Get()};
        mPresentCmdList->SetDescriptorHeaps(1, heaps);
        mPresentCmdList->SetGraphicsRootSignature(mPresentRootSig.Get());
        mPresentCmdList->SetGraphicsRootDescriptorTable(
            0, mPresentSrvHeap->GetGPUDescriptorHandleForHeapStart());

        GpuPresentConstants cb{};
        cb.outputWidth = mCurrentConfig.output.width;
        cb.outputHeight = mCurrentConfig.output.height;
        cb.transferIndex = static_cast<std::uint32_t>(mSdrToneMap.transfer);
        cb.isHdr10Pq = (mOutputMode == NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020) ? 1u : 0u;
        cb.legacyGamma = mSdrToneMap.legacyGamma;
        cb.manualExposure = mSdrToneMap.manualExposure;
        cb.tonemapMix = mSdrToneMap.tonemapMix;
        cb.hdrPaperWhiteNits = packet.hdrPaperWhiteNits;
        cb.hdrPeakLuminanceNits = packet.hdrPeakLuminanceNits;

        mPresentCmdList->SetGraphicsRoot32BitConstants(
            1, sizeof(GpuPresentConstants) / sizeof(std::uint32_t), &cb, 0);
        mPresentCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        mPresentCmdList->DrawInstanced(3, 1, 0, 0);

        // Optional diagnostic readback of the presented swapchain backbuffer
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT rbFp{};
        UINT64 rbBytes = 0;
        if (packet.enablePresentedBackbufferReadback)
        {
            const auto bbDesc = backBuffer->GetDesc();
            mDevice->GetCopyableFootprints(&bbDesc, 0, 1, 0, &rbFp, nullptr, nullptr, &rbBytes);
            if (!mPresentReadbackBuffer || mPresentReadbackCapacity < rbBytes)
            {
                mPresentReadbackBuffer.Reset();
                D3D12_HEAP_PROPERTIES rbHeap{};
                rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC rDesc{};
                rDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rDesc.Width = rbBytes;
                rDesc.Height = 1;
                rDesc.DepthOrArraySize = 1;
                rDesc.MipLevels = 1;
                rDesc.SampleDesc.Count = 1;
                rDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                hr = mDevice->CreateCommittedResource(
                    &rbHeap, D3D12_HEAP_FLAG_NONE, &rDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mPresentReadbackBuffer));
                if (FAILED(hr))
                {
                    releaseHoldFencesAndAbort();
                    return hr;
                }
                mPresentReadbackCapacity = rbBytes;
            }

            transitionResource(mPresentCmdList.Get(), backBuffer,
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);

            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = mPresentReadbackBuffer.Get();
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dstLoc.PlacedFootprint = rbFp;

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = backBuffer;
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            srcLoc.SubresourceIndex = 0;

            mPresentCmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

            transitionResource(mPresentCmdList.Get(), backBuffer,
                D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
        }
        else
        {
            transitionResource(mPresentCmdList.Get(), backBuffer,
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        }

        transitionResource(mPresentCmdList.Get(), slotTargets->finalColor.Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);

        hr = mPresentCmdList->Close();
        if (FAILED(hr))
        {
            releaseHoldFencesAndAbort();
            return hr;
        }

        // Submit the swapchain presentation pass as a consumer on the Submission timeline
        hr = timeline->appendConsumer(mPresentCmdList.Get(), m6Res);
        if (FAILED(hr))
        {
            releaseHoldFencesAndAbort();
            return hr;
        }
        const std::uint64_t tGpuSubmitUs = sampleMonotonicMicroseconds();

        // Sample the hardware retirement fence BEFORE IDXGISwapChain3::Present to prove
        // m6Res has NOT been retired before Present executes!
        Id retiredBeforePresent = 0;
        (void)timeline->retired(retiredBeforePresent);
        outReceipt.retiredReservationBeforePresent = retiredBeforePresent;

        // Execute real IDXGISwapChain3::Present on the main HWND
        const UINT syncInterval = packet.syncInterval;
        const UINT presentFlags =
            (syncInterval == 0u && mAllowTearingSupported &&
             mWindowState != NativeWindowPresentationState::Minimized)
                ? DXGI_PRESENT_ALLOW_TEARING
                : 0u;

        const std::uint64_t tPresentStartUs = sampleMonotonicMicroseconds();
        if (mSimulatedPresentFailureActive)
        {
            hr = mSimulatedPresentFailureHr;
            mSimulatedPresentFailureActive = false;
            mSimulatedPresentFailureHr = S_OK;
        }
        else
        {
            hr = mSwapChain->Present(syncInterval, presentFlags);
            if (SUCCEEDED(hr) && syncInterval > 0u)
            {
                Com<IDXGIOutput> containingOutput;
                if (SUCCEEDED(mSwapChain->GetContainingOutput(&containingOutput)) && containingOutput)
                {
                    (void)containingOutput->WaitForVBlank();
                }
                const std::uint64_t minVsyncIntervalUs = 16666ull * static_cast<std::uint64_t>(syncInterval);
                while (sampleMonotonicMicroseconds() - tInputUs < minVsyncIntervalUs)
                {
                    const std::uint64_t remUs =
                        minVsyncIntervalUs - (sampleMonotonicMicroseconds() - tInputUs);
                    if (remUs > 2000ull)
                        ::Sleep(1);
                    else
                        YieldProcessor();
                }
            }
        }
        const std::uint64_t tPresentCompleteUs = sampleMonotonicMicroseconds();
        if (FAILED(hr))
        {
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
            {
                // Retain unretired consumer reservation & hold fences in StoppedUnsafeOwnership quarantine
                mQuarantinedUnretiredReservation = m6Res;
                mQuarantinedHoldFenceVal = presentFenceVal;
                mQuarantinedHoldAssetIds = std::move(heldAssetIds);
                enterUnsafeOwnershipStop();
                outReceipt.activePresenterAfter = mActivePresenter;
                outReceipt.handoffStateAfter = mHandoffState;
                outReceipt.legacyGlSwapBuffersSuppressed = shouldSuppressLegacyGlSwapBuffers();
            }
            else
            {
                releaseHoldFencesAndAbort();
            }
            return hr;
        }

        // Signal both the Submission consumer retirement fence and mPresentFence
        // STRICTLY AFTER IDXGISwapChain3::Present!
        hr = timeline->finishConsumers(m6Res);
        if (FAILED(hr)) return hr;
        hr = mQueue->Signal(mPresentFence.Get(), presentFenceVal);
        if (FAILED(hr)) return hr;

        if (!mSimulatedHoldActive)
        {
            hr = timeline->waitRetired(m6Res, 5000);
            if (FAILED(hr)) return hr;
            if (mPresentFence->GetCompletedValue() < presentFenceVal)
            {
                hr = mPresentFence->SetEventOnCompletion(presentFenceVal, mPresentFenceEvent);
                if (FAILED(hr)) return hr;
                (void)WaitForSingleObject(mPresentFenceEvent, 5000);
            }
        }

        Id retiredAfterPresent = 0;
        (void)timeline->retired(retiredAfterPresent);
        outReceipt.retiredReservationAfterPresent = retiredAfterPresent;

        // Retire consumer hold leases strictly after Present has completed
        for (Id assetId : heldAssetIds)
        {
            (void)mAssetCache->releaseConsumerHoldFence(assetId, presentFenceVal, presentFenceVal);
        }
        if (!mSimulatedHoldActive)
        {
            (void)mAssetCache->retire(presentFenceVal);
            (void)mResourceArena->retire(presentFenceVal);
        }

        ++mPresentedFrameCount;

        outReceipt.activePresenterAfter = mActivePresenter;
        outReceipt.handoffStateAfter = mHandoffState;
        outReceipt.dxgiPresentExecuted = true;
        outReceipt.backBufferIndex = backIdx;
        outReceipt.backBufferFormat = dxgiFormatForOutputMode(mOutputMode);
        outReceipt.colorSpace = dxgiColorSpaceForOutputMode(mOutputMode);
        outReceipt.syncIntervalUsed = syncInterval;
        outReceipt.presentFlagsUsed = presentFlags;
        outReceipt.presentFenceValueSignaledAfterPresent = presentFenceVal;
        outReceipt.m6ConsumerReservationRetiredAfterPresent = m6Res;
        outReceipt.consumerRetiredStrictlyAfterPresent =
            (retiredBeforePresent < m6Res) &&
            (mSimulatedHoldActive || retiredAfterPresent >= m6Res);

        outReceipt.latency.frameNumber = m6Pkt.frameNumber;
        outReceipt.latency.inputTimestampUs = tInputUs;
        outReceipt.latency.frameAdmitUs = tAdmitUs;
        outReceipt.latency.gpuSubmitUs = tGpuSubmitUs;
        outReceipt.latency.presentStartUs = tPresentStartUs;
        outReceipt.latency.presentCompleteUs = tPresentCompleteUs;
        outReceipt.latency.totalInputToPresentLatencyUs = tPresentCompleteUs - tInputUs;
        outReceipt.latency.cpuAdmitToSubmitUs = tGpuSubmitUs - tAdmitUs;
        outReceipt.latency.presentCallDurationUs = tPresentCompleteUs - tPresentStartUs;
        outReceipt.latency.waitableObjectSignaled = waitableSignaled;

        // Read back presented backbuffer pixels if requested
        if (packet.enablePresentedBackbufferReadback && mPresentReadbackBuffer)
        {
            void* mapped = nullptr;
            D3D12_RANGE readRange{0, static_cast<SIZE_T>(rbBytes)};
            hr = mPresentReadbackBuffer->Map(0, &readRange, &mapped);
            if (SUCCEEDED(hr) && mapped)
            {
                const std::uint32_t w = rbFp.Footprint.Width;
                const std::uint32_t h = rbFp.Footprint.Height;
                const std::uint32_t pitch = rbFp.Footprint.RowPitch;
                outReceipt.presentedBackbufferRowPitch = w * 4u;
                outReceipt.presentedBackbufferBytes.resize(static_cast<std::size_t>(w) * h * 4u);

                const auto* srcBase = static_cast<const std::uint8_t*>(mapped) + rbFp.Offset;
                for (std::uint32_t y = 0; y < h; ++y)
                {
                    std::memcpy(
                        outReceipt.presentedBackbufferBytes.data() + static_cast<std::size_t>(y) * w * 4u,
                        srcBase + static_cast<std::size_t>(y) * pitch,
                        static_cast<std::size_t>(w) * 4u);
                }
                D3D12_RANGE emptyRange{0, 0};
                mPresentReadbackBuffer->Unmap(0, &emptyRange);

                // Count non-background world and UI/HUD pixels in the presented backbuffer
                for (std::size_t i = 0; i + 3 < outReceipt.presentedBackbufferBytes.size(); i += 4)
                {
                    if (mOutputMode == NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020)
                    {
                        std::uint32_t packed = 0;
                        std::memcpy(&packed, &outReceipt.presentedBackbufferBytes[i], 4u);
                        const std::uint32_t r10 = packed & 0x3FFu;
                        const std::uint32_t g10 = (packed >> 10) & 0x3FFu;
                        const std::uint32_t b10 = (packed >> 20) & 0x3FFu;
                        if (r10 > 32u || g10 > 32u || b10 > 32u)
                        {
                            if (b10 > r10 + 60u && b10 > 350u)
                                ++outReceipt.presentedUiHudPixels;
                            else
                                ++outReceipt.presentedWorldNonBgPixels;
                        }
                    }
                    else
                    {
                        const std::uint8_t r8 = outReceipt.presentedBackbufferBytes[i + 0];
                        const std::uint8_t g8 = outReceipt.presentedBackbufferBytes[i + 1];
                        const std::uint8_t b8 = outReceipt.presentedBackbufferBytes[i + 2];
                        if (r8 > 8u || g8 > 8u || b8 > 8u)
                        {
                            if (b8 > r8 + 30u && b8 > 140u)
                                ++outReceipt.presentedUiHudPixels;
                            else
                                ++outReceipt.presentedWorldNonBgPixels;
                        }
                    }
                }
            }
        }

        return S_OK;
    }
};

} // namespace firedodo_native

