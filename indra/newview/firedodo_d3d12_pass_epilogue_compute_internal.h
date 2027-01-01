// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_epilogue_compute_internal.h
 * @brief Direct/Async Epilogue Compute passes (Contact Shadows, SSGI, SSR, VolRays, VolFog) (M3a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_weather_director.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace firedodo_d3d12_cutover
{
    inline std::atomic<std::uint64_t> sEpilogueComputeRgExecCount{0u};
    inline std::atomic<std::uint64_t> sEpilogueComputeRgPassesExecuted{0u};
    struct DirectNativeEpilogueComputeContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* epCsCmd = nullptr;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        firedodo_d3d12_render_graph::RgQueueKind epQueueKind = firedodo_d3d12_render_graph::RgQueueKind::Direct;
        D3D12_RESOURCE_STATES& asyncEpilogueWorldHdrState;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        bool canAsyncEpilogueCompute = false;
        bool ebActiveThisFrame = false;
        bool hasValidPrevCamRelHistory = false;
        bool reverseMainDepthPrepass = false;
        bool runContactShadowsThisFrame = false;
        bool runSsgiThisFrame = false;
        bool runSsrThisFrame = false;
        bool runVolRaysThisFrame = false;
        bool runVolFogThisFrame = false;
        U32 clampedPunctualLightCount = 0u;
        float clampedSsgiEmissive = 0.0f;
        float clampedSsgiIntensity = 0.0f;
        float clampedSsgiRadius = 0.0f;
        float clampedVolFogDensity = 0.0f;
        float clampedVolumetricDensity = 0.0f;
        float volRaysSunUvX = 0.5f;
        float volRaysSunUvY = 0.5f;
        float volRaysSunVisWeight = 0.0f;
        float csx = 0.0f;
        float csy = 0.0f;
        float csz = 0.0f;
        const std::array<float, 16>& rasterInvViewProj;
        const std::array<float, 16>& rasterViewProj;
        const std::array<float, 16>& pktInvViewProjMatrix;
        const std::array<float, 16>& pktViewProjMatrix;
        const std::array<float, 3>& pktSunDir;
        const std::array<float, 4>& pktEepSunColor;
        ID3D12Resource* reactiveMaskTex = nullptr;
        ID3D12Resource* preAlphaHdrTex = nullptr;
        bool volFogCsmShadowActive = false;
        bool volFogProjShadowActive = false;
        bool worldTeleportedThisFrame = false;
        float frameCamNearZ = 0.1f;
        float frameCamFarZ = 1024.0f;
        const std::array<std::array<float, 16>, 4>& pktCsmViewProj;
        const std::array<float, 4>& pktCsmSplits;
        const std::array<float, 4>& pktEepHorizonHaze;
        const std::array<float, 16>& prevViewProjForCurrCamRel;
        const std::array<float, 3>& prevCamDelta;
        bool volFogFroxelForwardAlphaActive = false;
        bool ssrDxrHybridRoughOnly = false;
        // Weather Phase 1/1b/2: Height fog, OBB fog banks, coastal front & Enhanced EEP haze in R91 froxel
        bool weatherFogActive = false;
        bool weatherFogResetHistory = false;
        float weatherFogBaseR91Density = 0.0f;
        float weatherFogExtinction = 0.0f;
        float weatherFogBaseZ = 22.0f;
        float weatherFogScaleHeight = 18.0f;
        float weatherFogFarMaxDist = 512.0f;
        float enhancedEepHazeBoost = 0.0f;
        std::array<float, 3> camWorldPos{0.0f, 0.0f, 0.0f};
        bool fogBankActive = false;
        std::array<float, 3> fogBankCenter{0.0f, 0.0f, 0.0f};
        std::array<float, 3> fogBankHalfExtents{35.0f, 35.0f, 12.0f};
        float fogBankFadeM = 10.0f;
        float fogBankExtinction = 0.0f;
        float fogBankBaseZ = 22.0f;
        float fogBankScaleHeight = 10.0f;
        bool coastalFrontActive = false;
        std::array<float, 2> coastalFrontOriginXY{0.0f, 0.0f};
        std::array<float, 2> coastalFrontDirXY{1.0f, 0.0f};
        float coastalFrontPosAlongDir = 0.0f;
        float coastalFrontHalfWidth = 45.0f;
        // Weather Phase 4: Quarter-res volumetric 3D clouds + 2D cloud map sunbeam shadows in VolFog
        bool runWeatherVolCloudsThisFrame = false;
        float eepCloudCoverage = 0.0f;
        float cloudShadowStrength = 0.65f;
        std::array<float, 4> pktEepSkyZenith{0.22f, 0.42f, 0.78f, 0.0f};
        std::array<float, 4> pktEepCloudColor{0.82f, 0.84f, 0.88f, 0.0f};
        firedodo_weather::FiredodoWeatherFrameSnapshot weatherSnap{};
        U32 weatherFrameIndex = 0u;
        bool volFogWaterPlaneActive = false;
        float waterHeightZ = 20.0f;
        ID3D12Resource* waterExclusionMaskTex = nullptr;
        U64 regionHandle = 0u;
        firedodo_weather::WeatherDaylight weatherDaylight{};
        // Phase 5: Two-pass Separable Screen-Space Subsurface Scattering (Jimenez / UE5 Burley)
        bool runSkinSsssThisFrame = false;
        bool writeRrSssGuideThisFrame = false;
        float clampedSkinSsssStrength = 0.0f;
        float skinSsssProjScaleY = 1.732f;
        bool weatherShelterCurrentThisFrame = false;
        float indoorDustStrength = 0.0f;
        float elapsedTimeSec = 0.0f;
    };

    void recordDirectNativeEpilogueComputePassesLocked(
        DirectNativeEpilogueComputeContext& ctx) noexcept;
} // namespace firedodo_d3d12_cutover
