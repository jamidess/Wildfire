// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_water_and_lights_internal.h
 * @brief Water mesh/fog, edit gizmo handles, EEP sky params, and punctual lights pass (M4b).
 */

#pragma once

#include "firedodo_d3d12_scene_pass_common_internal.h"
#include "firedodo_d3d12_scene_eep_and_sky_internal.h"
#include "firedodo_eep_sky_textures.h"
#include "firedodo_native_lighting_parameters.h"
#include "firedodo_weather_daylight.h"
#include "firedodo_world_eep_lighting.h"
#include "firedodo_world_light_input.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <vector>

namespace firedodo_d3d12_scene
{
    struct SceneWaterSkyLightsInput
    {
        U32 width = 1u;
        U32 height = 1u;
        float zFar = 256.0f;
        float aspect = 1.0f;
        U32 frameNum = 0u;
        std::array<float, 3> camOriginArr{};
        LLVector3 up{0.0f, 0.0f, 1.0f};
        std::array<float, 16> viewProjMat{};
        float waterHeight = 20.0f;
        float cameraWaterHeight = 20.0f;
        bool cameraInsideWaterExclusion = false;
        bool regionChangedOrUnloaded = false;
        std::uint64_t staticArenaGeneration = 1u;
        const FiredodoWorldEepLighting* completedEep = nullptr;
        FiredodoWorldEepSkyTextureProof* skyTextureProof = nullptr;
        const FiredodoWorldLightInput* lightInput = nullptr;
        const firedodo_native::TerrainLightingParameters* surfaceLight = nullptr; // light of the region, null = not known
        bool wantProjectorShadows = false;
        ScenePassCallbacks cb{};
        std::vector<firedodo_d3d12_cutover::D3D12NativeSceneVertex>& mergedVerts;
        std::vector<U32>& mergedIndices;
        std::vector<firedodo_d3d12_cutover::D3D12NativeMeshDrawItem>& mergedDraws;
        U32& waterDrawsEmitted;
        const std::vector<ActiveRegionWaterSpan>& activeRegionWaterSpans;
        const std::vector<firedodo_d3d12_cutover::FiredodoGpuRegionWaterEntry>& frameRegionWaterEntries;
        U32& frameWaterRegionDiscontinuitiesCount;
    };

    struct SceneWaterSkyLightsOutput
    {
        U32 moveHandleTriangles = 0u;
        U32 rotateHandleTriangles = 0u;
        U32 scaleHandleTriangles = 0u;
        std::chrono::steady_clock::time_point tStep2cEnd{};
        firedodo_d3d12_cutover::FiredodoEepSkyParams frameEepSkyParams{};
        bool frameEepSkyParamsReady = false;
        std::array<float, 2> frameCloudScrollXY{0.0f, 0.0f};
        std::array<float, 2> frameStarBrightnessAndTime{0.0f, 0.0f};
        std::array<float, 3> sunDirection{0.351123f, 0.451444f, 0.822632f};
        std::array<float, 4> eepSunColorAndIntensity{0.52f, 0.50f, 0.46f, 2.0f};
        std::array<float, 4> eepAmbientColorAndProbeAmb{0.44f, 0.46f, 0.50f, 0.0f};
        std::array<float, 4> eepSkyZenithAndMoon{0.24f, 0.34f, 0.58f, 0.0f};
        std::array<float, 4> eepSkyHorizonAndHaze{0.78f, 0.93f, 1.34f, 1.0f};
        std::array<float, 4> eepCloudColorAndDensity{1.15f, 1.20f, 1.28f, 0.27f};
        U32 cloudNoiseSlot = 0u;
        U32 sunTexSlot = 0u;
        U32 moonTexSlot = 0u;
        std::array<float, 4> cloudScaleCovDensVar{0.42f, 0.27f, 1.0f, 0.0f};
        std::array<float, 3> linearCloudColorRGB{0.78f, 0.84f, 0.94f};
        std::array<float, 3> moonDirection{0.0f, -0.45f, 0.89f};
        std::array<float, 2> moonPhaseAndBrightness{0.5f, 0.5f};
        std::array<float, 4> sunBillboardUpAndScale{0.0f, 0.0f, 1.0f, 1.0f};
        std::array<float, 4> moonBillboardUpAndScale{0.0f, 0.0f, 1.0f, 1.0f};
        std::array<float, 3> probeLinearSun{0.32f, 0.34f, 0.40f};
        std::array<float, 3> probeLinearAmb{0.42f, 0.43f, 0.45f};
        std::array<float, 3> probeLinearSky{0.75f, 0.84f, 1.12f};
        std::array<float, 4> waterFogColor{0.04f, 0.22f, 0.34f, 0.86f};
        firedodo_weather::WeatherDaylight weatherDaylight{}; // what the clouds of the weather make of the region's light
        U32 frameProjShadowCount = 0u;
        std::array<std::array<float, 16>, firedodo_d3d12_cutover::kDirectNativeProjectorShadowSlotCount> frameProjShadowVp{};
        std::array<std::array<float, 4>, firedodo_d3d12_cutover::kDirectNativeProjectorShadowSlotCount> frameProjShadowSphere{};
        std::vector<firedodo_d3d12_cutover::FiredodoGpuPunctualLight>* punctualLights = nullptr;
        std::array<U32, firedodo_d3d12_cutover::kFiredodoPunctualLightMaskWords> punctualLightSlotChangedMask{};
    };

    void firedodoSceneHarvestWaterSkyAndLights(
        const SceneWaterSkyLightsInput& in,
        SceneWaterSkyLightsOutput& out);
} // namespace firedodo_d3d12_scene
