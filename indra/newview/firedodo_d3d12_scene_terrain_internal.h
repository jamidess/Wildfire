// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_terrain_internal.h
 * @brief Multi-region 3D terrain heightfield & water-span harvest pass (M4b).
 */

#pragma once

#include "firedodo_d3d12_scene_pass_common_internal.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class LLViewerRegion;

namespace firedodo_d3d12_scene
{
    struct SceneTerrainPassInput
    {
        std::array<float, 3> camOriginArr{};
        float zFar = 256.0f;
        U32 frameNum = 0u;
        std::uint64_t staticArenaGeneration = 1u;
        std::array<float, 16> identityCamRelMatrix{};
        ScenePassCallbacks cb{};
        std::vector<firedodo_d3d12_cutover::D3D12NativeSceneVertex>& mergedVerts;
        std::vector<U32>& mergedIndices;
        U32& staticArenaDrawsEmittedThisFrame;
        float& cameraWaterHeight;
        std::vector<ActiveRegionWaterSpan>& activeRegionWaterSpans;
        std::vector<firedodo_d3d12_cutover::FiredodoGpuTerrainRegionMaterial>& frameTerrainRegions;
        std::vector<firedodo_d3d12_cutover::FiredodoGpuRegionWaterEntry>& frameRegionWaterEntries;
        float& frameHomeWaterZ;
        bool& frameCameraInsideWaterExclusion;
        std::vector<const F32*>& staticRegionRenderMatPtrs;
    };

    struct SceneTerrainPassOutput
    {
        LLViewerRegion* region = nullptr;
        float waterHeight = 20.0f;
        std::size_t staticVertsEmitted = 0u;
        std::size_t staticIndicesEmitted = 0u;
    };

    void firedodoSceneHarvestTerrainAndWaterSpans(
        const SceneTerrainPassInput& in,
        SceneTerrainPassOutput& out);
} // namespace firedodo_d3d12_scene
