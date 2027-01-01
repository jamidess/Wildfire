// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pipelines_internal.h
 * @brief Native D3D12 PSO builders, bindless sampler/impostor/fallback SRV helpers (M2g).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <cstdint>
#include <vector>

namespace firedodo_d3d12_cutover
{
    bool compileDirectNativeHlslCached(
        const char* shaderTag,
        const char* hlslSource,
        const char* entryPoint,
        const char* targetProfile,
        std::vector<std::uint8_t>& outBytecode) noexcept;

    void updateDirectNativeShadowSrvLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept;

    void deferReleasePsoLocked(
        FiredodoD3D12NativeCutoverState& st,
        ID3D12PipelineState*& pso) noexcept;

    void writeDirectNativeBindlessSamplerBank(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* heap,
        U32 bankIdx,
        float dlssMipBias) noexcept;

    bool ensureDirectNativeImpostorAtlasResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 requiredSlices = 1u,
        ID3D12GraphicsCommandList* copyCmdList = nullptr) noexcept;

    void releaseDirectNativeBindlessScenePsosLocked(
        DirectNativeNextGenState& ng,
        bool keepDepthOnlyPsos,
        FiredodoD3D12NativeCutoverState* deferState = nullptr) noexcept;

    bool ensureDirectNativeBindlessAndIndirectPipelinesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DXGI_FORMAT expectedWorldRtvFormat,
        bool sdrWorldColor,
        bool hdrWorldColor) noexcept;

    void writeWave2BMasterHeapTypedFallbackSrvsLocked(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* heap,
        U32 descriptorSize,
        ID3D12Resource* existingShadowDepthRes = nullptr) noexcept;

    bool ensureDirectNativePipelineStatesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DXGI_FORMAT rtvFormat,
        bool sdrWorldColor,
        bool hdrWorldColor) noexcept;

    // The same, made side by side. On the start screen the picture does not wait for the world's pipelines:
    // true as soon as the pipeline of the UI is there.
    bool ensureDirectNativePipelinesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DXGI_FORMAT rtvFormat, bool sdrWorldColor, bool hdrWorldColor,
        bool startScreen) noexcept;
} // namespace firedodo_d3d12_cutover
