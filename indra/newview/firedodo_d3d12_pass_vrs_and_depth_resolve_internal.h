// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_vrs_and_depth_resolve_internal.h
 * @brief Native VRS build, MipFeedback clear, DLSS Reactive Mask, and World-Depth-to-UI DSV resolve passes (M3c).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <atomic>

namespace firedodo_d3d12_cutover
{
    struct DirectNativeVrsAndMipFeedbackContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        U32 srvFrameDescriptorBase = 0u;
        U32 mainImpostorBillboardCount = 0u;
        U64 pktFrameIndex = 0u;
        bool wantNativeVrsThisFrame = false;
        bool sceneBuffersReady = false;
        bool hasValidPrevCamRelHistory = false;
        bool bindlessActiveThisFrame = false;
        bool zeroGlStartupOrDisconnected = false;
        bool frameSnapshotFlag = false;
        bool frameCubeSnapshotFlag = false;
        bool& vrsReadyForOpaqueDraws;
        bool& mipFeedbackRecordedThisFrame;
    };

    void recordDirectNativeVrsBuildAndMipFeedbackClearLocked(
        DirectNativeVrsAndMipFeedbackContext& ctx) noexcept;

    struct DirectNativeDlssReactiveMaskContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        const std::atomic<bool>& preAlphaHdrSnapshotRecorded;
        ID3D12Resource*& reactiveMaskForDlss;
        D3D12_RESOURCE_STATES& reactiveMaskStateForDlss;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        bool canRunDlssHdrThisFrame = false;
        bool hasSortedAlphaForReactive = false;
        bool wantDlssReactiveMask = false;
        bool ebActiveThisFrame = false;
    };

    void recordDirectNativeDlssReactiveMaskLocked(
        DirectNativeDlssReactiveMaskContext& ctx) noexcept;

    struct DirectNativeResolveDepthToUiContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        const D3D12_VIEWPORT& outputVpDesc;
        const D3D12_RECT& outputScissor;
        D3D12_CPU_DESCRIPTOR_HANDLE uiDsv{};
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        U32 width = 0u;
        U32 height = 0u;
        bool zeroGlStartupOrDisconnected = false;
        bool scaledWorldRender = false;
        bool reverseMainDepthPrepass = false;
        bool& uiDepthResolvedThisFrame;
    };

    void recordDirectNativeResolveWorldDepthToUiDsvLocked(
        DirectNativeResolveDepthToUiContext& ctx) noexcept;
} // namespace firedodo_d3d12_cutover
