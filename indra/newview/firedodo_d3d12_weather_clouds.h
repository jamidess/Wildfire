// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_clouds.h
 * @brief Native D3D12 Phase 4:
 *        - 256x256 world-space 2D Cloud Coverage Map (SRV 8253u) driving cloud shadows,
 *          VolFog sunbeams, volumetric 3D clouds, and water/sky reflections in sync.
 *        - One-time GPU-baked 128^3 Perlin-Worley + 32^3 Worley erosion 3D noise textures (~8.1 MiB VRAM).
 *        - Quarter-res Nubis-style volumetric 3D cloud raymarch with 4-frame temporal reprojection (SRV 8254u)
 *          and depth-aware linear HDR composite.
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_weather_director.h"

#include <array>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeWeatherCloudMapHlsl() noexcept;
    const char* firedodoGetNativeWeatherCloudNoiseBakeHlsl() noexcept;
    const char* firedodoGetNativeWeatherVolCloudsHlsl() noexcept;

    struct DirectNativeWeatherCloudMapContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        U32 frameSlot = 0u;
        const std::array<float, 3>& camOrigin;
        const firedodo_weather::FiredodoWeatherFrameSnapshot& weatherSnap;
        float eepCloudCoverage = 0.0f;
        std::array<float, 2> eepCloudScroll{0.0f, 0.0f};
    };

    struct DirectNativeWeatherVolCloudsContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        U32 frameSlot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        ID3D12Resource* sceneDepthRes = nullptr;
        ID3D12Resource* reactiveMaskRes = nullptr;
        ID3D12Resource* worldHdrRes = nullptr;
        const std::array<float, 16>& invViewProj;
        const std::array<float, 16>& prevViewProjForCurrCamRel;
        const std::array<float, 3>& camOrigin;
        const std::array<float, 3>& prevCamDelta;
        const std::array<float, 3>& sunDir;
        const std::array<float, 4>& eepSunColorAndScale;
        const std::array<float, 4>& eepSkyHorizon;
        const std::array<float, 4>& eepSkyZenith;
        const std::array<float, 4>& eepCloudColor;
        const firedodo_weather::FiredodoWeatherFrameSnapshot& weatherSnap;
        float eepCloudCoverage = 0.0f;
        float farZ = 512.0f;
        U32 frameIndex = 0u;
        bool reverseZ = false;
        bool hasValidPrevHistory = false;
        bool worldTeleported = false;
        bool worldHdrAlreadyUav = false;
        bool runningOnComputeQueue = false;
    };

    bool ensureDirectNativeWeatherCloudMapResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept;

    bool recordDirectNativeWeatherCloudMapPassLocked(
        const DirectNativeWeatherCloudMapContext& ctx) noexcept;

    bool ensureDirectNativeWeatherVolCloudsResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        U32 renderW,
        U32 renderH) noexcept;

    bool recordDirectNativeWeatherVolCloudsPassLocked(
        const DirectNativeWeatherVolCloudsContext& ctx) noexcept;

    // Region Water 9C Step 3: Lazy 256x256 R32_FLOAT terrain heightfield upload to GPU SRV 8255u.
    bool syncDirectNativeWaterTerrainHeightLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        D3D12FramePerfStats& perf,
        ID3D12GraphicsCommandList* cmdList,
        U32 frameSlot) noexcept;

    void releaseDirectNativeWeatherCloudsAuxResourcesLocked() noexcept;
} // namespace firedodo_d3d12_cutover
