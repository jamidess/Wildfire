/**
 * @file firedodo_d3d12_pass_epilogue_compute_internal.h
 * @brief Direct/Async Epilogue Compute passes (Contact Shadows, SSGI, SSR, VolRays, VolFog) (M3a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace firedodo_d3d12_cutover
{
    inline std::atomic<std::uint64_t> sEpilogueComputeRgExecCount{0u};
    inline std::atomic<std::uint64_t> sEpilogueComputeRgPassesExecuted{0u};
    struct DirectNativeEpilogueComputeContext
    {
        FiredodoD3D12NativeCutoverState& st;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        ID3D12GraphicsCommandList* epCsCmd = nullptr;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        firedodo_d3d12_render_graph::RgQueueKind epQueueKind = firedodo_d3d12_render_graph::RgQueueKind::Direct;
        D3D12_RESOURCE_STATES& asyncEpilogueWorldHdrState;
        U32 slot = 0u;
        U32 renderW = 0u;
        U32 renderH = 0u;
        bool canAsyncEpilogueCompute = false;
        bool ebActiveThisFrame = false;
        bool hasValidPrevCamRelHistory = false;
        bool reverseMainDepthPrepass = false;
        bool runContactShadowsThisFrame = false;
        bool runSsgiThisFrame = false;
        bool runSsrThisFrame = false;
        bool runVolRaysThisFrame = false;
        bool runVolFogThisFrame = false;
        U32 clampedPunctualLightCount = 0u;
        float clampedSsgiEmissive = 0.0f;
        float clampedSsgiIntensity = 0.0f;
        float clampedSsgiRadius = 0.0f;
        float clampedVolFogDensity = 0.0f;
        float clampedVolumetricDensity = 0.0f;
        float volRaysSunUvX = 0.5f;
        float volRaysSunUvY = 0.5f;
        float volRaysSunVisWeight = 0.0f;
        float csx = 0.0f;
        float csy = 0.0f;
        float csz = 0.0f;
        const std::array<float, 16>& rasterInvViewProj;
        const std::array<float, 16>& rasterViewProj;
        const std::array<float, 16>& pktInvViewProjMatrix;
        const std::array<float, 16>& pktViewProjMatrix;
        const std::array<float, 3>& pktSunDir;
        const std::array<float, 4>& pktEepSunColor;
        ID3D12Resource* reactiveMaskTex = nullptr;
        ID3D12Resource* preAlphaHdrTex = nullptr;
        bool volFogCsmShadowActive = false;
        bool volFogProjShadowActive = false;
        bool worldTeleportedThisFrame = false;
        float frameCamNearZ = 0.1f;
        float frameCamFarZ = 1024.0f;
        const std::array<std::array<float, 16>, 4>& pktCsmViewProj;
        const std::array<float, 4>& pktCsmSplits;
        const std::array<float, 4>& pktEepHorizonHaze;
        const std::array<float, 16>& prevViewProjForCurrCamRel;
        const std::array<float, 3>& prevCamDelta;
        bool volFogFroxelForwardAlphaActive = false;
        bool ssrDxrHybridRoughOnly = false;
    };

    void recordDirectNativeEpilogueComputePassesLocked(
        DirectNativeEpilogueComputeContext& ctx) noexcept;
} // namespace firedodo_d3d12_cutover
