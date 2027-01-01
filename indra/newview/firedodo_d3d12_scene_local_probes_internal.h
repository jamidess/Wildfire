// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_local_probes_internal.h
 * @brief Local reflection probe selection, scene capture cache, and multi-probe planner (M4b).
 */

#pragma once

#include "firedodo_d3d12_scene_pass_common_internal.h"
#include "firedodo_final_world_groups.h"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace firedodo_d3d12_scene
{
    struct SceneLocalProbesInput
    {
        firedodo_d3d12_cutover::FiredodoD3D12NativeCutoverState& st;
        std::array<float, 3> camOriginArr{};
        U32 frameNum = 0u;
        float waterHeight = 20.0f;
        bool planarMirrorActive = false;
        std::array<float, 4> planarMirrorPlaneWorld{0.0f, 0.0f, 1.0f, 0.0f};
        std::uint64_t staticArenaGeneration = 1u;
        std::uint64_t gltfMatMutationEpoch = 0u;
        std::uint64_t staticWorldVolumeOctreeEpoch = 1u;
        FiredodoLocalProbeSeedProof* localProbeSeedProof = nullptr;
        const FiredodoSelectedFinalWorldGroups& finalGroups;
        const std::vector<LocalProbeCandidate>& localProbes;
        const std::vector<CachedManualProbeEntry>& cachedManualProbeObjects;
        std::vector<CachedStep2bCandidate>& cachedStep2bCandidates;
        const std::vector<firedodo_d3d12_cutover::FiredodoGpuTerrainRegionMaterial>& frameTerrainRegions;
        std::array<float, 3> sunDirection{};
        std::array<float, 3> probeLinearSun{};
        std::array<float, 3> probeLinearAmb{};
        std::array<float, 3> probeLinearSky{};
        std::array<float, 4> eepSunColorAndIntensity{};
        std::array<float, 4> eepSkyZenithAndMoon{};
        std::array<float, 4> eepSkyHorizonAndHaze{};
        std::array<float, 4> eepCloudColorAndDensity{};
        std::array<float, 4> waterFogColor{};
        const std::vector<firedodo_d3d12_cutover::FiredodoGpuPunctualLight>* punctualLights = nullptr;
        ScenePassCallbacks cb{};
    };

    struct SceneLocalProbesOutput
    {
        U64 probeRegionHandle = 0u;
        std::shared_ptr<firedodo_native::CutoverProbeScene> probeScene;
        std::array<PlannedMultiProbeSlot, firedodo_d3d12_cutover::kFiredodoMaxActiveMultiProbes> plannedMultiProbes{};
        U32 plannedMultiCount = 0u;
    };

    void firedodoSceneClearCachedProbeScenes() noexcept;

    void firedodoSceneHarvestLocalProbes(
        const SceneLocalProbesInput& in,
        SceneLocalProbesOutput& out);
} // namespace firedodo_d3d12_scene
