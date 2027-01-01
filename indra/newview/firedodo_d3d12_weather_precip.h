// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_precip.h
 * @brief Native D3D12 procedural GPU instanced precipitation (rain, snow, sleet, blizzard)
 *        and 512x512 top-down orthographic shelter heightmap (stops rain & snow indoors).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_d3d12_water_grid.h"
#include "firedodo_weather_director.h"

#include <array>
#include <cstddef>
#include <functional>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeWeatherPrecipHlsl() noexcept;
    const char* firedodoGetNativeWeatherAtmoFxHlsl() noexcept;
    const char* firedodoGetNativeIndoorDustHlsl() noexcept;
    const char* firedodoGetNativeWeatherLightningHlsl() noexcept;
    const char* firedodoGetNativeWeatherShelterHlsl() noexcept;
    const char* firedodoGetNativeWeatherShelterMergeHlsl() noexcept;
    const char* firedodoGetNativeSeaBedThingHlsl() noexcept;
    const char* firedodoGetNativeSeaBedSquareHlsl() noexcept;
    const char* firedodoGetNativeSeaLandHlsl() noexcept;
    const char* firedodoGetNativeWeatherSkyOpennessHlsl() noexcept;
    const char* firedodoGetNativeWeatherShelterAudioProbeHlsl() noexcept;

    struct DirectNativeWeatherShelterContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        const std::array<float, 3>& camOrigin;
        const std::array<float, 16>& mainViewProj;
        const D3D12NativeMeshDrawItem* activeDraws = nullptr;
        std::size_t activeDrawCount = 0u;
        std::size_t staticMaxIdxCount = 0u;
        std::size_t dynamicMaxIdxCount = 0u;
        D3D12_VERTEX_BUFFER_VIEW staticVbv{};
        D3D12_INDEX_BUFFER_VIEW staticIbv{};
        D3D12_VERTEX_BUFFER_VIEW dynamicVbv{};
        D3D12_INDEX_BUFFER_VIEW dynamicIbv{};
        bool staticBuffersReady = false;
        bool dynamicBuffersReady = false;
        bool worldTeleported = false;
        U64 frameIndex = 0u;
        U32 frameSlot = 0u;
    };

    // Finds what lies in the sea around the camera, one square of 128 m for each picture, and raises the land under the
    // waves to it (firedodo_weather_sea_bed.h). ground: the maps that syncDirectNativeWaterTerrainHeightLocked has put on
    // the graphics card. textureOf: where a texture lies for the shaders, a white one as long as it is not there. Returns
    // the texture with the land that counts, which is the ground as long as nothing lies there.
    ID3D12Resource* recordDirectNativeSeaBedPassLocked(
        const DirectNativeWeatherShelterContext& ctx,
        float waterZ,
        const std::array<SeaLandMap, 2>& ground,
        const std::function<D3D12_GPU_DESCRIPTOR_HANDLE(U32)>& textureOf) noexcept;

    // Thread-safe atomic snapshot of camera roof & enclosure metrics harvested zero-stall
    // from the 512x512 Shelter Map readback for Phase 4 indoor weather audio occlusion.
    void firedodoGetWeatherAudioShelterMetrics(
        float& outUnderRoof,
        float& outEnclosure,
        float& outRoofDistM) noexcept;

    struct DirectNativeWeatherPrecipContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv{0u};
        ID3D12Resource* sceneDepthRes = nullptr;
        U32 targetWidth = 0u;
        U32 targetHeight = 0u;
        U32 frameSlot = 0u;
        const std::array<float, 16>& viewProj;
        const std::array<float, 3>& camOrigin;
        const std::array<float, 3>& camDeltaPerFrame;
        const std::array<float, 4>& eepSunColor;
        const std::array<float, 4>& eepHorizonHaze;
        const firedodo_weather::FiredodoWeatherFrameSnapshot& weatherSnap;
        U32 frameIndex = 0u;
        bool reverseZ = false;
        DXGI_FORMAT targetRtvFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        float waterHeightZ = 20.0f;
        firedodo_weather::WeatherDaylight weatherDaylight{};
        bool indoorDustEnabled = false;
        float indoorDustIntensity = 0.0f;
        bool weatherShelterCurrentThisFrame = false;
        std::array<float, 3> sunDir{0.0f, 0.0f, 1.0f};
        float elapsedTimeSec = 0.0f;
    };

    bool ensureDirectNativeWeatherShelterResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept;

    bool recordDirectNativeWeatherShelterPassLocked(
        const DirectNativeWeatherShelterContext& ctx) noexcept;

    bool ensureDirectNativeWeatherPrecipPipelinesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept;

    bool recordDirectNativeWeatherPrecipPassLocked(
        const DirectNativeWeatherPrecipContext& ctx) noexcept;

    void releaseDirectNativeWeatherPrecipAuxResourcesLocked() noexcept;

    // Region Water AAA Foam: Lazily upload 512x512 mipmapped R8_UNORM sea-foam PNG
    // (weather_water_foam.png) and bind it to global SRV slot 8220u (kDirectNativeWaterFoamSrvSlot).
    bool ensureAndSyncDirectNativeWaterFoamLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        D3D12FramePerfStats& perf,
        ID3D12GraphicsCommandList* cmdList,
        U32 frameSlot) noexcept;
} // namespace firedodo_d3d12_cutover
