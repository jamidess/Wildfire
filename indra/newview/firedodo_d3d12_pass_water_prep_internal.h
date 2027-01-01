// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_water_prep_internal.h
 * @brief Pre-alpha HDR snapshot, Wave B water prepass/exclusion mask, and opaque shore depth copy (M3c).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <vector>

namespace firedodo_d3d12_cutover
{
    struct DirectNativePreAlphaHdrSnapshotContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        std::atomic<bool>& preAlphaHdrSnapshotRecorded;
        D3D12_CPU_DESCRIPTOR_HANDLE worldRtv{};
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
        bool wantDlssReactiveMask = false;
        bool hasSortedAlphaForReactive = false;
    };

    void recordDirectNativePreAlphaHdrSnapshotLocked(
        const DirectNativePreAlphaHdrSnapshotContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept;

    struct DirectNativeWaterPreAlphaContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        std::atomic<bool>& waterExclInCommon;
        const D3D12_VIEWPORT& vpDesc;
        const D3D12_RECT& fullScissor;
        const std::array<float, 16>& rasterViewProj;
        const D3D12_VERTEX_BUFFER_VIEW& dedicatedWaterExclVbv;
        const D3D12_INDEX_BUFFER_VIEW& dedicatedWaterExclIbv;
        const D3D12_VERTEX_BUFFER_VIEW& gpuSkinnedVbv;
        const D3D12_INDEX_BUFFER_VIEW& gpuRiggedIbv;
        const D3D12_VERTEX_BUFFER_VIEW& staticVbv;
        const D3D12_INDEX_BUFFER_VIEW& staticIbv;
        const D3D12_VERTEX_BUFFER_VIEW& dynamicVbv;
        const D3D12_INDEX_BUFFER_VIEW& dynamicIbv;
        const std::vector<D3D12NativeMeshDrawItem>& pktWaterExclDraws;
        const std::vector<D3D12NativeMeshDrawItem>& activeDrawsRef;
        const U32* waterExclusionDrawIndicesPtr = nullptr;
        std::size_t waterExclusionDrawIndicesCount = 0u;
        std::size_t activeDrawsTotalCount = 0u;
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
        bool ebActiveThisFrame = false;
        bool needWaterExclusionMaskPass = false;
        bool hasWaterExclDrawsThisFrame = false;
        bool dedicatedWaterExclBuffersReady = false;
        bool gpuSkinnedBuffersReady = false;
        bool staticBuffersReady = false;
        bool dynamicBuffersReady = false;
    };

    void recordDirectNativeWaterPreAlphaAndExclusionLocked(
        const DirectNativeWaterPreAlphaContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        D3D12_CPU_DESCRIPTOR_HANDLE& outReadOnlyDsv) noexcept;

    struct DirectNativeCopyShoreDepthContext
    {
        FiredodoD3D12NativeCutoverState& st;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        D3D12_CPU_DESCRIPTOR_HANDLE worldRtv{};
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
        bool zeroGlStartupOrDisconnected = false;
        ID3D12Resource* glassPreAlphaHdrTex = nullptr;
    };

    void recordDirectNativeCopyOpaqueShoreDepthLocked(
        const DirectNativeCopyShoreDepthContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept;

    // The glass that is drawn after the water bends the picture as it is then. The copy that the water itself reads is
    // from before the water, so glass that kept to it would show the bare bottom.
    struct DirectNativeGlassBackdropContext
    {
        FiredodoD3D12NativeCutoverState& st;
        ID3D12Resource* backdrop = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE worldRtv{};
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
    };

    void recordDirectNativeGlassBackdropLocked(
        const DirectNativeGlassBackdropContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept;
} // namespace firedodo_d3d12_cutover
