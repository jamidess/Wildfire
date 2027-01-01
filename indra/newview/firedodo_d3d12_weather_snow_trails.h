// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_snow_trails.h
 * @brief Native D3D12 Weather Phase 5 Persistent GPU Snow Trail Map (SRV 8199u):
 *        - Avatar-centered (camera fallback when camming far away), texel-snapped ping-pong RGBA32_FLOAT simulation
 *          (512x512 over 24x24m Standard or 1024x1024 over 36x36m Ultra).
 *        - Channels: .r = footprint compression, .g = displaced snow rim lift,
 *          .b = refZ-relative surface height (for bridge / multi-story isolation),
 *          .a = print freshness.
 *        - Thread-safe CPU foot capsule mailbox fed by viewer-thread avatar harvest.
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_weather_director.h"

#include <array>
#include <cstdint>

namespace firedodo_d3d12_cutover
{
    struct DirectNativeNextGenState;
    static constexpr U32 kDirectNativeMaxSnowTrailStamps = 64u;
    static constexpr U32 kDirectNativeMaxWeatherBreathEmitters = 8u;

    struct WeatherBreathEmitterCpu32
    {
        std::array<float, 4> mouthPosAndRate{0.0f, 0.0f, 0.0f, 0.0f}; // xyz=mouthWorldPos, w=breathRateHz (0=off)
        std::array<float, 4> fwdDirAndPhase{1.0f, 0.0f, 0.0f, 0.0f};  // xyz=unitHeadFwd, w=phaseOffset01
    };

    const char* firedodoGetNativeWeatherSnowTrailSimHlsl() noexcept;
    const char* firedodoGetNativeWeatherSnowBlanketBakeHlsl() noexcept;

    // Thread-safe viewer-thread -> render-thread mailbox for harvested avatar foot capsules.
    void firedodoPublishWeatherSnowTrailStamps(
        const FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48* stamps,
        U32 stampCount) noexcept;

    // Thread-safe viewer-thread -> render-thread mailbox for self-avatar snow trail anchor
    // so orbiting or moving the camera around the avatar never erases existing footprints.
    void firedodoPublishWeatherSnowTrailAnchor(
        float worldX,
        float worldY,
        float worldZ,
        bool valid) noexcept;

    // Thread-safe viewer-thread -> render-thread mailbox for B5 Cold Breath Vapor avatar emitters.
    void firedodoPublishWeatherBreathEmitters(
        const WeatherBreathEmitterCpu32* emitters,
        U32 emitterCount) noexcept;

    struct DirectNativeWeatherSnowTrailContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        U32 frameSlot = 0u;
        const std::array<float, 3>& camOrigin;
        const firedodo_weather::FiredodoWeatherFrameSnapshot& weatherSnap;
        bool shelterValid = false;
        std::array<float, 4> shelterBounds{0.0f, 0.0f, 0.0f, 0.0f};
        bool worldTeleported = false;
    };

    bool ensureDirectNativeWeatherSnowTrailResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        U32 qualityTier) noexcept;

    bool recordDirectNativeWeatherSnowTrailPassLocked(
        const DirectNativeWeatherSnowTrailContext& ctx) noexcept;

    struct DirectNativeWeatherSnowBlanketBakeContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        U32 frameSlot = 0u;
        const std::array<float, 3>& camOrigin;
        const D3D12NativeFrameConstantsCPU& frameConsts;
    };

    bool recordDirectNativeWeatherSnowBlanketBakePassLocked(
        const DirectNativeWeatherSnowBlanketBakeContext& ctx) noexcept;

    void releaseDirectNativeWeatherSnowTrailResourcesLocked(
        DirectNativeNextGenState& ng) noexcept;
} // namespace firedodo_d3d12_cutover
