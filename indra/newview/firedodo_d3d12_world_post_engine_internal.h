// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_world_post_engine_internal.h
 * @brief Internal facade for NativeD3D12WorldPostEngine (M2e).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <cstdint>

namespace firedodo_d3d12_cutover
{
    bool firedodoWorldPostIsEnhancedBarriersActive(ID3D12Device* dev) noexcept;
    bool firedodoWorldPostIsTransientAliasingEnabled() noexcept;

    class NativeD3D12WorldPostEngine
    {
    public:
        static NativeD3D12WorldPostEngine& instance() noexcept;

        void resetHistory() noexcept;
        void commitSubmittedState() noexcept;
        void rollbackUnsubmittedState() noexcept;
        void invalidateSceneSrvs() noexcept;
        void release() noexcept;
        ID3D12Resource* currentExposureTexture() const noexcept;

        bool record(
            ID3D12Device* dev,
            ID3D12GraphicsCommandList* cmdList,
            U32 slot,
            U32 width,
            U32 height,
            ID3D12Resource* worldHdrTex,
            DXGI_FORMAT displayFormat,
            D3D12_CPU_DESCRIPTOR_HANDLE displayRtv,
            const CutoverDisplayAndExposurePolicy& rawPolicy,
            bool policyReady,
            bool hdr10Active,
            float hdrPaperWhiteNits,
            float hdrPeakNits,
            float hdrMaxFullFrameNits,
            D3D12FramePerfStats& perf,
            U32 srcWidth = 0u,
            U32 srcHeight = 0u,
            ID3D12Resource* worldDepthTex = nullptr,
            U32 depthWidth = 0u,
            U32 depthHeight = 0u,
            float nearZ = 0.1f,
            float farZ = 512.0f,
            bool reverseZ = false,
            bool dlssEvaluatedThisFrame = false,
            ID3D12Resource* glowMaskSourceTex = nullptr,
            ID3D12Resource* surfacesTex = nullptr) noexcept; // from the prepass, ready for compute shaders

        bool recordDisplayComposite(
            ID3D12Device* dev,
            ID3D12GraphicsCommandList* cmdList,
            U32 slot,
            U32 width,
            U32 height,
            ID3D12Resource* hudlessTex,
            DXGI_FORMAT hudlessSrvFormat,
            ID3D12Resource* uiLayerTex,
            DXGI_FORMAT compositeFormat,
            D3D12_CPU_DESCRIPTOR_HANDLE compositeRtv,
            bool hdr10Active,
            float hdrPaperWhiteNits,
            float hdrPeakNits,
            float hdrMaxFullFrameNits,
            D3D12FramePerfStats& perf) noexcept;
    };

    inline NativeD3D12WorldPostEngine& nativeWorldPostEngine() noexcept
    {
        return NativeD3D12WorldPostEngine::instance();
    }
} // namespace firedodo_d3d12_cutover
