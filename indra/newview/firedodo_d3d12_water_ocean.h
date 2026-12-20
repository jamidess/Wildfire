// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_water_ocean.h
 * @brief Native D3D12 AAA Ocean Simulation:
 *        - 3-Cascade 256x256 JONSWAP/TMA (Horvath 2015) GPU Compute FFT ocean
 *          generating synced displacement, analytical slopes, and exact 2x2 Jacobian
 *          minor-eigenvalue / determinant folding maps (SRV 8192u, 6 slices, 5 mips).
 *        - 512x512 RG16_FLOAT persistent world-anchored ping-pong foam advection &
 *          dissipation simulation (SRV 8193u) driven by multi-cascade Jacobian breaking
 *          and shallow-water terrain surf.
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_weather_director.h"

#include <array>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeWaterOceanFftHlsl() noexcept;
    const char* firedodoGetNativeWaterFoamSimHlsl() noexcept;

    struct DirectNativeWaterOceanSimContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        U32 frameSlot = 0u;
        const std::array<float, 3>& camOrigin;
        const firedodo_weather::FiredodoWeatherFrameSnapshot& weatherSnap;
        std::array<float, 4> eepWaterWaveDirs{0.8f, 0.2f, -0.3f, 0.7f};
        float eepWaterNormalScaleX = 1.0f;
        float primaryWaterHeightZ = 20.0f;
        float geoWaveAmpScale = 1.0f;
        float shoreFoamStrength = 0.0f;
        bool terrainHeightValid = false;
        std::array<float, 2> terrainOriginXY{0.0f, 0.0f};
        float terrainInvSizeM = 0.0f;
        bool worldTeleported = false;
    };

    bool ensureDirectNativeWaterOceanSimResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept;

    bool recordDirectNativeWaterOceanSimPassLocked(
        const DirectNativeWaterOceanSimContext& ctx) noexcept;

    void releaseDirectNativeWaterOceanSimResourcesLocked(
        DirectNativeNextGenState& ng) noexcept;
} // namespace firedodo_d3d12_cutover
