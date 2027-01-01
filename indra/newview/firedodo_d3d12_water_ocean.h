// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_water_ocean.h
 * @brief The waves of the region water and their foam, made on the graphics card for every picture:
 *        - 3 tiles of 256x256 waves added up with FFT (SRV 8192u, 6 slices, 5 mips): how the surface moves, how it
 *          slopes and how hard the crests are drawn together.
 *        - two foam maps of 512x512 around the camera, 160 m and 640 m wide (SRV 8193u): what breaks turns white
 *          and fades again.
 *        - spray that a hard wind tears off the crests, drawn together with the rain.
 *        How high, long and white the sea is comes from firedodo_weather_sea_state.h, and the constants of the
 *        passes from firedodo_d3d12_water_ocean_sim.h.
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
    const char* firedodoGetNativeWaterSprayHlsl() noexcept;

    struct DirectNativeWaterOceanSimContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        U32 frameSlot = 0u;
        const std::array<float, 3>& camOrigin;
        const firedodo_weather::FiredodoWeatherFrameSnapshot& weatherSnap;
        float primaryWaterHeightZ = 20.0f;
        bool surfaceMoves = true;                       // false = the waves are only drawn on flat water
        std::array<std::array<float, 3>, 2> landPlaces{}; // the near and the far land map: corner, 1 / width (0 = none)
        bool worldTeleported = false;
        U64 regionHandle = 0u;
    };

    struct DirectNativeWaterSprayContext
    {
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        const std::array<float, 16>& viewProj;          // for places counted from the camera
        const std::array<float, 3>& camOrigin;
        float waterHeightZ = 20.0f;
        std::array<float, 3> light{};                   // on the spray, linear
        float fogExtinction = 0.0f;                     // of the weather (1/m)
        U32 targetWidth = 0u;
        U32 targetHeight = 0u;
        DXGI_FORMAT targetRtvFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        std::array<float, 4> roofs{};                   // xyz = middle and top of the roof map, w = its height, 0 = no map
        D3D12_GPU_DESCRIPTOR_HANDLE roofsAndDepth{0u};  // the roof map and the depth of the picture
    };

    bool ensureDirectNativeWaterOceanSimResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept;

    bool recordDirectNativeWaterOceanSimPassLocked(
        const DirectNativeWaterOceanSimContext& ctx) noexcept;

    // True when there is spray to draw into this picture. The picture, its size and triangles are set by the caller.
    bool prepareDirectNativeWaterSprayLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept;

    void recordDirectNativeWaterSprayLocked(
        const DirectNativeWaterSprayContext& ctx) noexcept;

    void releaseDirectNativeWaterOceanSimResourcesLocked(
        DirectNativeNextGenState& ng) noexcept;

    static constexpr U32 kDirectNativeMaxWaterWakeStamps = 32u;

    struct WaterWakeStampCpu48
    {
        std::array<float, 4> p0p1{0.0f, 0.0f, 0.0f, 0.0f};            // xy = prev region XY, zw = cur region XY
        std::array<float, 4> dirSpeedKind{1.0f, 0.0f, 0.0f, 0.0f};    // xy = unit fwd XY, z = horiz speed (m/s), w = 0 swimmer / 1 boat
        std::array<float, 4> sizeStrength{0.35f, 0.35f, 1.0f, 0.0f};  // x = halfWidth (m), y = halfLength (m), z = strength [0..1.5], w = reserved
    };
    static_assert(sizeof(WaterWakeStampCpu48) == 48u, "WaterWakeStampCpu48 must be 48 bytes");

    void publishWaterWakeStamps(
        const WaterWakeStampCpu48* stamps,
        U32 count,
        U64 regionHandle) noexcept;

    // How far above or below the flat water (m) the waves are where the camera is, a few pictures old, so that the
    // sound goes under when the waves do. False when nothing is known, and then the water is flat there.
    bool firedodoTryReadPublishedOceanWaveHeight(
        float camX,
        float camY,
        float& outWaveDispZ) noexcept;
} // namespace firedodo_d3d12_cutover
