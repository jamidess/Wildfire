// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_gtao_and_hiz_internal.h
 * @brief Pass_WaveCGtao and Pass_HiZPyramidAndCullCompute render-pass recorders (M3c).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <array>
#include <cstddef>

namespace firedodo_d3d12_cutover
{
    struct DirectNativeGtaoContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        const D3D12_VIEWPORT& vpDesc;
        const D3D12_RECT& fullScissor;
        const std::array<float, 16>& pktViewMatrix;
        const std::array<float, 16>& pktProjMatrix;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        U64 pktFrameIndex = 0u;
        bool gtaoPassReadyThisFrame = false;
        bool ebActiveThisFrame = false;
        bool reverseMainDepthPrepass = false;
        float frameCamNearZ = 0.1f;
        float frameCamFarZ = 1024.0f;
        float pktSsaoFactor = 1.0f;
        float pktSsaoEffect = 0.8f;
        float pktGtaoRadiusMeters = 1.0f;
        float pktSsaoMaxScale = 64.0f;
    };

    void recordDirectNativeWaveCGtaoLocked(
        const DirectNativeGtaoContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept;

    struct DirectNativeScreenShadowContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        U64 pktFrameIndex = 0u;
        U32 activeShadowDim = 2048u;
        bool screenShadowPassReadyThisFrame = false;
        bool reverseMainDepthPrepass = false;
        bool rtxReplaceShadowsActive = false;
        bool allowPcss = true;
        ID3D12Resource* prevDxrShadowTex = nullptr;
        ID3D12Resource* curLinDepthTex = nullptr;
        bool prevLinDepthValid = false;
        bool isCurrentFrameDxr = false;
    };

    void recordDirectNativeScreenShadowMaskLocked(
        const DirectNativeScreenShadowContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept;

    struct DirectNativeHiZContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        const std::array<float, 16>& rasterViewProj;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        std::size_t pureOpaqueDrawCount = 0u;
        bool hiZPredicationReady = false;
        bool reverseMainDepthPrepass = false;
    };

    void recordDirectNativeHiZOrFallbackLocked(
        const DirectNativeHiZContext& ctx,
        const DirectNativeGtaoContext& gtaoCtx,
        const DirectNativeScreenShadowContext& screenShadowCtx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        bool runScreenShadowMask = true) noexcept;
} // namespace firedodo_d3d12_cutover
