// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_ray_picking_internal.h
 * @brief Main-thread & cutover-locked ray picking (M3b).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace firedodo_d3d12_cutover
{
    struct MainThreadPickFallbackDraw
    {
        U32 drawId = 0u;
        U32 indexCount = 0u;
        std::array<float, 3> centerCamRel{};
    };

    struct MainThreadPickState
    {
        std::mutex mutex;
        U32 viewportWidth = 0u;
        U32 viewportHeight = 0u;
        std::array<float, 16> invViewProjMatrix{};
        std::vector<D3D12PickableObjectRecord> pickableObjects;
        std::size_t sceneIndexCount = 0u;
        std::vector<MainThreadPickFallbackDraw> fallbackDraws;
    };

    MainThreadPickState& mainThreadPickState() noexcept;
    void updateMainThreadPickStateFromCutoverLocked(const FiredodoD3D12NativeCutoverState& st) noexcept;

    bool tryPickObjectRayMainThread(
        const MainThreadPickState& mp,
        S32 screenX,
        S32 screenY,
        U32& outObjectDrawId,
        float& outNormalizedDepth) noexcept;

    bool tryPickObjectUuidRayMainThread(
        const MainThreadPickState& mp,
        S32 screenX,
        S32 screenY,
        bool allowUnselectable,
        LLUUID& outObjectUuid,
        std::uintptr_t& outRegionKey,
        float& outNormalizedDepth,
        float* outHitDistanceMeters = nullptr) noexcept;
} // namespace firedodo_d3d12_cutover
