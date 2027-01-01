// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_post_and_present_internal.h
 * @brief DXR Denoise/Composite, VRS Luma Downsample, Native TAA, World Post, and Display Composite / SwapChain Copy (M3b).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <array>
#include <cstdint>

namespace firedodo_d3d12_cutover
{
    struct DirectNativeDxrDenoiseCompositeContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        ID3D12Resource* dxrReflTex = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE worldRtv{};
        const D3D12_VIEWPORT& vpDesc;
        const D3D12_RECT& fullScissor;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        bool ebActiveThisFrame = false;
        bool prepassTargetsReadyThisFrame = false;
        bool hdrWorldColor = false;
        bool worldTeleportedThisFrame = false;
        bool reverseMainDepthPrepass = false;
        bool hasValidPrevCamRelHistory = false;
        float frameCamNearZ = 0.1f;
        float frameCamFarZ = 1024.0f;
        bool skipHandDenoiseForDlssRr = false;
        bool restirTemporalDenoiseActive = false;
        ID3D12Resource* reactiveMaskTex = nullptr;
        ID3D12Resource* dxrHitDistTex = nullptr;
        ID3D12Resource* dxrRestirDiTex = nullptr;
        ID3D12Resource* dxrDiffGiTex = nullptr;
        const std::array<float, 16>& invViewProj;
        const std::array<float, 16>& prevViewProjForCurrCamRel;
        float frameDeltaSec = 1.0f / 60.0f;
        bool restirGiActive = false;
    };

    void recordDirectNativeDxrDenoiseCompositeLocked(
        const DirectNativeDxrDenoiseCompositeContext& ctx) noexcept;

    struct DirectNativeVrsTaaPostContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
        U32 slot = 0u;
        U32 width = 0u;
        U32 height = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        bool vrsReadyForOpaqueDraws = false;
        bool hdrWorldColor = false;
        bool zeroGlStartupOrDisconnected = false;
        bool nativeTaaActiveThisFrame = false;
        bool prepassTargetsReadyThisFrame = false;
        bool hasValidPrevCamRelHistory = false;
        bool reverseMainDepthPrepass = false;
        bool hdr10ActiveThisFrame = false;
        bool periodicCollectorActive = false;
        bool& dlssEvaluatedThisFrame;
        float frameCamNearZ = 0.1f;
        float frameCamFarZ = 1024.0f;
        float effectiveHdrPaperWhiteNits = 203.0f;
        const std::array<float, 2>& frameJitterPixels;
        const FiredodoRenderSettingsSnapshot& pktSettings;
        const CutoverDisplayAndExposurePolicy& pktDisplayPolicy;
        bool pktDisplayPolicyReady = false;
        bool pktNoPost = false;
        bool pktBloomEnabled = false;
        float pktBloomIntensity = 0.0f;
        float pktBloomThreshold = 1.0f;
        float pktBloomKnee = 0.5f;
        U32 pktBloomIterations = 5u;
        bool pktDofEnabled = false;
        float pktDofFocusDistance = 10.0f;
        float pktDofFNumber = 5.6f;
        float pktDofFocalLengthMm = 50.0f;
        float pktDofMaxCoCPixels = 8.0f;
        float pktDofFovRadians = 1.04719755f;
        U32 pktFsaaMode = 0u;
        ID3D12Resource* reactiveMaskTex = nullptr;
        // Weather Phase 2/3: Post-DLSS/TAA full-res linear HDR GPU precipitation (zero temporal motion erasure).
        D3D12_CPU_DESCRIPTOR_HANDLE worldHdrRtv{0u};
        D3D12_CPU_DESCRIPTOR_HANDLE worldHdrUpscaledRtv{0u};
        const std::array<float, 16>& unjitteredViewProj;
        const std::array<float, 16>& rasterViewProj;
        const std::array<float, 3>& pktCamOrigin;
        const std::array<float, 4>& pktEepSunColor;
        const std::array<float, 4>& pktEepHorizonHaze;
        U64 pktFrameIndex = 0u;
        bool frameCubeSnapshotFlag = false;
        bool fsr3EvaluatedThisFrame = false;
        float pktWaterHeight = 20.0f;
        firedodo_weather::WeatherDaylight weatherDaylight{};
        std::array<float, 3> pktSunDir{0.0f, 0.0f, 1.0f};
        float elapsedTimeSec = 0.0f;
        bool weatherShelterCurrentThisFrame = false;
    };

    void recordDirectNativeVrsTaaAndPostTonemapLocked(
        DirectNativeVrsTaaPostContext& ctx) noexcept;

    struct DirectNativeDisplayCompositeContext
    {
        FiredodoD3D12NativeCutoverState& st;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        ID3D12Resource* swapChainBackBuffer = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE compositeRtv{};
        DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
        DXGI_FORMAT scBackBufferFmt = DXGI_FORMAT_UNKNOWN;
        U32 slot = 0u;
        U32 width = 0u;
        U32 height = 0u;
        bool frameSnapshotFlag = false;
        bool frameCubeSnapshotFlag = false;
        bool hdr10ActiveThisFrame = false;
        bool sdrWorldColor = false;
        bool periodicCollectorActive = false;
        float effectiveHdrPaperWhiteNits = 203.0f;
    };

    void recordDirectNativeDisplayCompositeAndSwapCopyLocked(
        const DirectNativeDisplayCompositeContext& ctx) noexcept;
} // namespace firedodo_d3d12_cutover
