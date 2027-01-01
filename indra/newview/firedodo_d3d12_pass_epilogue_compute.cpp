// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_epilogue_compute.cpp
 * @brief Direct/Async Epilogue Compute passes (Contact Shadows, SSGI, SSR, VolRays, VolFog)
 *        orchestrated through ng.epilogueComputeRenderGraph (Paket E / ARCH C5).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_pass_epilogue_compute_internal.h"
#include "firedodo_d3d12_dxr_air_light_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_weather_clouds.h"
#include "firedodo_weather_director.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace firedodo_d3d12_cutover
{
    void recordDirectNativeEpilogueComputePassesLocked(
        DirectNativeEpilogueComputeContext& ctx) noexcept
    {
        if (!ctx.runContactShadowsThisFrame &&
            !ctx.runSkinSsssThisFrame &&
            !ctx.runSsgiThisFrame &&
            !ctx.runSsrThisFrame &&
            !ctx.runVolRaysThisFrame &&
            !ctx.runVolFogThisFrame &&
            !ctx.runWeatherVolCloudsThisFrame)
        {
            return;
        }
        if (!ctx.epCsCmd)
        {
            return;
        }

        using namespace firedodo_d3d12_render_graph;

        struct ContactShadowsConsts
        {
            std::array<float, 16> invViewProj;
            std::array<float, 16> viewProj;
            float sunDirX;
            float sunDirY;
            float sunDirZ;
            float rayMaxDist;
            U32 width;
            U32 height;
            U32 reverseZ;
            U32 frameIndex;
        };

        struct SkinSsssConsts
        {
            std::array<float, 16> invViewProj;
            U32 width;
            U32 height;
            U32 flags;
            float sssStrength;
            float projScaleY;
            float nearClip;
            float farClip;
            float pad0;
        };
        static_assert(sizeof(SkinSsssConsts) == 24u * 4u, "SkinSsssConsts must be 24 DWORDs");

        struct SsgiConsts
        {
            std::array<float, 16> invViewProj;
            U32 fullW;
            U32 fullH;
            U32 halfW;
            U32 halfH;
            float radius;
            float bounceIntensity;
            float emissiveBounce;
            float motionScaleX;
            float motionScaleY;
            U32 reverseZ;
            U32 frameIndex;
            U32 historyValid;
        };

        struct SsrHiZConsts
        {
            U32 fullW;
            U32 fullH;
            U32 hiZW;
            U32 hiZH;
            U32 reverseZ;
            U32 pad0;
            U32 pad1;
            U32 pad2;
        };
        static_assert(sizeof(SsrHiZConsts) == 8u * 4u, "SsrHiZConsts must be 8 DWORDs");

        struct SsrConsts
        {
            std::array<float, 16> invViewProj;
            std::array<float, 16> viewProj;
            U32 fullW;
            U32 fullH;
            U32 halfW;
            U32 halfH;
            float maxRoughness;
            float maxDistance;
            float thickness;
            U32 reverseZ;
            U32 hiZW;
            U32 hiZH;
            U32 hiZMipCount;
            U32 flags;
            float motionScaleX;
            float motionScaleY;
            U32 frameIndex;
            float dxrRoughCut;
        };
        static_assert(sizeof(SsrConsts) == 48u * 4u, "SsrConsts must be 48 DWORDs");

        struct VolRaysConsts
        {
            U32 fullW;
            U32 fullH;
            U32 halfW;
            U32 halfH;
            float sunScreenX;
            float sunScreenY;
            float density;
            float sunVisWeight;
            float sunR;
            float sunG;
            float sunB;
            U32 reverseZ;
        };

        struct VolFogConsts
        {
            std::array<float, 16> invViewProj;
            float sunDirX;
            float sunDirY;
            float sunDirZ;
            float sunVis;
            float fogR;
            float fogG;
            float fogB;
            float density;
            U32 fullW;
            U32 fullH;
            U32 halfW;
            U32 halfH;
            U32 lightCount;
            U32 reverseZ;
            U32 frameIndex;
            U32 flags;
            float motionScaleX;
            float motionScaleY;
            float nearZ;
            float farZ;
        };
        static_assert(sizeof(VolFogConsts) == 36u * 4u, "VolFogConsts must be 36 DWORDs");

        struct EpilogueGraphExecState
        {
            DirectNativeEpilogueComputeContext* ctx = nullptr;
            ContactShadowsConsts csConsts{};
            D3D12_GPU_DESCRIPTOR_HANDLE csGpu{};
            SkinSsssConsts skinSsssConsts{};
            D3D12_GPU_DESCRIPTOR_HANDLE skinSsssGpu[2]{};
            SsgiConsts ssgiConsts{};
            D3D12_GPU_DESCRIPTOR_HANDLE ssgiGpu[4]{};
            bool runSsgiTrace = false;
            SsrHiZConsts ssrHiZConsts{};
            D3D12_GPU_DESCRIPTOR_HANDLE ssrHiZGpu{};
            SsrConsts ssrConsts{};
            D3D12_GPU_DESCRIPTOR_HANDLE ssrGpu[3]{};
            VolRaysConsts volConsts{};
            D3D12_GPU_DESCRIPTOR_HANDLE volGpu[2]{};
            VolFogConsts vfConsts{};
            D3D12_GPU_DESCRIPTOR_HANDLE vfGpu[3]{};
        } execState{};
        execState.ctx = &ctx;

        // 1. Pre-populate per-pass shader-visible descriptors and root constant payloads.
        if (ctx.runSkinSsssThisFrame && ctx.ng.skinSsssScratchD3D12 && ctx.ng.directPresentPrimaryAlbedoD3D12)
        {
            auto ssssCpu = [&](U32 setIdx, U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedSkinSsssOffset,
                    setIdx * 8u + localIdx);
            };
            for (U32 si = 0u; si < 2u; ++si)
            {
                execState.skinSsssGpu[si] = unifiedSvGpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedSkinSsssOffset,
                    si * 8u);
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1u;

            D3D12_SHADER_RESOURCE_VIEW_DESC gbufSrv = depthSrv;
            const DXGI_FORMAT rawThinFmt = ctx.ng.directPresentThinGBufferD3D12->GetDesc().Format;
            gbufSrv.Format = (rawThinFmt != DXGI_FORMAT_UNKNOWN && rawThinFmt != DXGI_FORMAT_R10G10B10A2_TYPELESS)
                ? rawThinFmt
                : DXGI_FORMAT_R10G10B10A2_UNORM;

            D3D12_SHADER_RESOURCE_VIEW_DESC albSrv = depthSrv;
            albSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;

            D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv = depthSrv;
            hdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

            D3D12_SHADER_RESOURCE_VIEW_DESC reactSrv = depthSrv;
            reactSrv.Format = DXGI_FORMAT_R8_UNORM;

            const bool skinDirectSpecActive =
                ctx.ng.skinDirectSpecValidThisFrame &&
                ctx.ng.skinDirectSpecOverlayD3D12 != nullptr &&
                ctx.ng.skinDirectSpecWidth == ctx.renderW &&
                ctx.ng.skinDirectSpecHeight == ctx.renderH;
            D3D12_SHADER_RESOURCE_VIEW_DESC directSpecSrv = depthSrv;
            directSpecSrv.Format = DXGI_FORMAT_R11G11B10_FLOAT;

            D3D12_UNORDERED_ACCESS_VIEW_DESC hdrUav = {};
            hdrUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

            const bool rrSssGuideActive =
                ctx.writeRrSssGuideThisFrame &&
                ctx.ng.rrSssGuideD3D12 != nullptr &&
                ctx.ng.rrSssGuideWidth == ctx.renderW &&
                ctx.ng.rrSssGuideHeight == ctx.renderH;
            D3D12_UNORDERED_ACCESS_VIEW_DESC rrSssGuideUav = {};
            rrSssGuideUav.Format = DXGI_FORMAT_R16_FLOAT;
            rrSssGuideUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

            // Set 0: Horizontal SSSS (WorldHdr SRV -> skinSsssScratch UAV)
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssssCpu(0u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssssCpu(0u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentPrimaryAlbedoD3D12, &albSrv, ssssCpu(0u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentWorldHdrD3D12, &hdrSrv, ssssCpu(0u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &reactSrv, ssssCpu(0u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(
                skinDirectSpecActive ? ctx.ng.skinDirectSpecOverlayD3D12 : nullptr, &directSpecSrv, ssssCpu(0u, 5u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.ng.skinSsssScratchD3D12, nullptr, &hdrUav, ssssCpu(0u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &rrSssGuideUav, ssssCpu(0u, 7u));

            // Set 1: Vertical SSSS (skinSsssScratch SRV -> WorldHdr UAV + optional DLSS-RR SSS Guide UAV)
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssssCpu(1u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssssCpu(1u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentPrimaryAlbedoD3D12, &albSrv, ssssCpu(1u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.skinSsssScratchD3D12, &hdrSrv, ssssCpu(1u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &reactSrv, ssssCpu(1u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(
                skinDirectSpecActive ? ctx.ng.skinDirectSpecOverlayD3D12 : nullptr, &directSpecSrv, ssssCpu(1u, 5u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.st.directPresentWorldHdrD3D12, nullptr, &hdrUav, ssssCpu(1u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(
                rrSssGuideActive ? ctx.ng.rrSssGuideD3D12 : nullptr, nullptr, &rrSssGuideUav, ssssCpu(1u, 7u));

            const U32 ssssFlags =
                (ctx.reverseMainDepthPrepass ? 1u : 0u) |
                (ctx.reactiveMaskTex != nullptr ? 2u : 0u) |
                (skinDirectSpecActive ? 4u : 0u) |
                (rrSssGuideActive ? 8u : 0u);
            execState.skinSsssConsts = {
                ctx.rasterInvViewProj,
                ctx.renderW,
                ctx.renderH,
                ssssFlags,
                std::clamp(ctx.clampedSkinSsssStrength, 0.0f, 1.5f),
                ctx.skinSsssProjScaleY,
                ctx.frameCamNearZ,
                ctx.frameCamFarZ,
                0.0f};
        }

        if (ctx.runContactShadowsThisFrame)
        {
            auto csCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedContactShadowsOffset,
                    localIdx);
            };
            execState.csGpu = unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap,
                ctx.st.directPresentSrvDescriptorSize,
                ctx.slot,
                kUnifiedPostPassesBase + kUnifiedContactShadowsOffset,
                0u);

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1u;
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, csCpu(0u));

            D3D12_SHADER_RESOURCE_VIEW_DESC gbufSrv = depthSrv;
            const DXGI_FORMAT rawThinFmt = ctx.ng.directPresentThinGBufferD3D12->GetDesc().Format;
            gbufSrv.Format = (rawThinFmt != DXGI_FORMAT_UNKNOWN && rawThinFmt != DXGI_FORMAT_R10G10B10A2_TYPELESS)
                ? rawThinFmt
                : DXGI_FORMAT_R10G10B10A2_UNORM;
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, csCpu(1u));

            // R81 (B6): Bind alpha/water/particle overlay mask at t2 so contact shadows never darken foreground alpha.
            D3D12_SHADER_RESOURCE_VIEW_DESC reactSrv = depthSrv;
            reactSrv.Format = DXGI_FORMAT_R8_UNORM;
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &reactSrv, csCpu(2u));

            // Paket 3: Bind PrimaryAlbedo (flags8 in .a, bit 4 = isRiggedSurf) at t3 so contact shadows
            // never darken avatar eyes/eyelids/faces.
            const bool hasPrimaryAlbedoTex = (ctx.ng.directPresentPrimaryAlbedoD3D12 != nullptr);
            D3D12_SHADER_RESOURCE_VIEW_DESC albSrv = depthSrv;
            albSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            ctx.st.directPresentDevice->CreateShaderResourceView(
                hasPrimaryAlbedoTex ? ctx.ng.directPresentPrimaryAlbedoD3D12 : nullptr,
                &albSrv,
                csCpu(3u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC hdrUav = {};
            hdrUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.st.directPresentWorldHdrD3D12, nullptr, &hdrUav, csCpu(4u));

            execState.csConsts = {
                ctx.rasterInvViewProj,
                ctx.rasterViewProj,
                ctx.csx,
                ctx.csy,
                ctx.csz,
                0.85f,
                ctx.renderW,
                ctx.renderH,
                (ctx.reverseMainDepthPrepass ? 1u : 0u) | (hasPrimaryAlbedoTex ? 2u : 0u),
                static_cast<U32>(ctx.st.directPresentFrameSerial & 0xFFFFFFFFu)};
        }

        const U32 prevHistIdx = ctx.ng.ssgiHistoryPingPongIdx & 1u;
        const U32 currHistIdx = prevHistIdx ^ 1u;
        ID3D12Resource* const prevHistTex = ctx.runSsgiThisFrame ? ctx.ng.ssgiHistoryD3D12[prevHistIdx] : nullptr;
        ID3D12Resource* const currHistTex = ctx.runSsgiThisFrame ? ctx.ng.ssgiHistoryD3D12[currHistIdx] : nullptr;
        if (ctx.runSsgiThisFrame)
        {
            auto ssgiCpu = [&](U32 setIdx, U32 descIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedSsgiOffset,
                    setIdx * 8u + descIdx);
            };
            for (U32 si = 0u; si < 4u; ++si)
            {
                execState.ssgiGpu[si] = unifiedSvGpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedSsgiOffset,
                    si * 8u);
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1u;

            D3D12_SHADER_RESOURCE_VIEW_DESC gbufSrv = depthSrv;
            const DXGI_FORMAT rawThinFmt = ctx.ng.directPresentThinGBufferD3D12->GetDesc().Format;
            gbufSrv.Format = (rawThinFmt != DXGI_FORMAT_UNKNOWN && rawThinFmt != DXGI_FORMAT_R10G10B10A2_TYPELESS)
                ? rawThinFmt
                : DXGI_FORMAT_R10G10B10A2_UNORM;

            D3D12_SHADER_RESOURCE_VIEW_DESC velSrv = depthSrv;
            velSrv.Format = DXGI_FORMAT_R16G16_FLOAT;

            D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv = depthSrv;
            hdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

            D3D12_UNORDERED_ACCESS_VIEW_DESC hdrUav = {};
            hdrUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

            // Set 0: CSSsgiTrace
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssgiCpu(0u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssgiCpu(0u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentVelocityD3D12, &velSrv, ssgiCpu(0u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.ssgiPrevHdrD3D12, &hdrSrv, ssgiCpu(0u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssgiCpu(0u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssgiCpu(0u, 5u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.ng.ssgiRawD3D12, nullptr, &hdrUav, ssgiCpu(0u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, ssgiCpu(0u, 7u));

            // Set 1: CSSsgiTemporalDenoise
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssgiCpu(1u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssgiCpu(1u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentVelocityD3D12, &velSrv, ssgiCpu(1u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssgiCpu(1u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.ssgiRawD3D12, &hdrSrv, ssgiCpu(1u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(prevHistTex, &hdrSrv, ssgiCpu(1u, 5u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(currHistTex, nullptr, &hdrUav, ssgiCpu(1u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, ssgiCpu(1u, 7u));

            // Set 2: CSSsgiDownsamplePrevHdr — R81 (B6): prefer pre-alpha opaque HDR when available so SSGI
            // does not bounce floating transparent particles/overlays into indirect diffuse irradiance.
            ID3D12Resource* const ssgiSourceHdr = ctx.preAlphaHdrTex
                ? ctx.preAlphaHdrTex
                : ctx.st.directPresentWorldHdrD3D12;
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &depthSrv, ssgiCpu(2u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &gbufSrv, ssgiCpu(2u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &velSrv, ssgiCpu(2u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ssgiSourceHdr, &hdrSrv, ssgiCpu(2u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssgiCpu(2u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssgiCpu(2u, 5u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.ng.ssgiPrevHdrD3D12, nullptr, &hdrUav, ssgiCpu(2u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, ssgiCpu(2u, 7u));

            // Set 3: CSSsgiComposite — R81 (B6): bind alpha/water/particle overlay mask at t3
            // and true prepass PrimaryAlbedo (R8G8B8A8_UNORM sRGB + flags8) at t5 so SSGI bounce
            // multiplies by real diffuse albedo (0.0 on pure black latex/cubes instead of grey fog).
            D3D12_SHADER_RESOURCE_VIEW_DESC ssgiReactSrv = depthSrv;
            ssgiReactSrv.Format = DXGI_FORMAT_R8_UNORM;
            D3D12_SHADER_RESOURCE_VIEW_DESC ssgiAlbSrv = depthSrv;
            ssgiAlbSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssgiCpu(3u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssgiCpu(3u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &velSrv, ssgiCpu(3u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &ssgiReactSrv, ssgiCpu(3u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(currHistTex, &hdrSrv, ssgiCpu(3u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentPrimaryAlbedoD3D12, &ssgiAlbSrv, ssgiCpu(3u, 5u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, ssgiCpu(3u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.st.directPresentWorldHdrD3D12, nullptr, &hdrUav, ssgiCpu(3u, 7u));

            execState.ssgiConsts = {
                ctx.rasterInvViewProj,
                ctx.renderW,
                ctx.renderH,
                ctx.ng.ssgiWidth,
                ctx.ng.ssgiHeight,
                ctx.clampedSsgiRadius,
                ctx.clampedSsgiIntensity,
                ctx.clampedSsgiEmissive,
                ctx.ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, ctx.renderW)),
                ctx.ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, ctx.renderH)),
                ctx.reverseMainDepthPrepass ? 1u : 0u,
                static_cast<U32>(ctx.st.directPresentFrameSerial & 0xFFFFFFFFu),
                (ctx.ng.ssgiHistoryValid && ctx.hasValidPrevCamRelHistory) ? 1u : 0u};
            execState.runSsgiTrace = ctx.ng.ssgiPrevHdrValid && ctx.hasValidPrevCamRelHistory;
        }

        const U32 ssrPrevHistIdx = ctx.ng.ssrHistoryPingPongIdx & 1u;
        const U32 ssrCurrHistIdx = ssrPrevHistIdx ^ 1u;
        ID3D12Resource* const ssrPrevHistTex = ctx.runSsrThisFrame ? ctx.ng.ssrHistoryD3D12[ssrPrevHistIdx] : nullptr;
        ID3D12Resource* const ssrCurrHistTex = ctx.runSsrThisFrame ? ctx.ng.ssrHistoryD3D12[ssrCurrHistIdx] : nullptr;
        if (ctx.runSsrThisFrame)
        {
            // R96 (B8): 5 slots for SPD 4-mip closest-Z Hi-Z build + 3 sets x 9 slots (7 SRV + 2 UAV) = 32 slots.
            auto ssrHiZCpu = [&](U32 descIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedSsrOffset,
                    descIdx);
            };
            execState.ssrHiZGpu = unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap,
                ctx.st.directPresentSrvDescriptorSize,
                ctx.slot,
                kUnifiedPostPassesBase + kUnifiedSsrOffset,
                0u);

            auto ssrCpu = [&](U32 setIdx, U32 descIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedSsrOffset,
                    5u + setIdx * 9u + descIdx);
            };
            for (U32 si = 0u; si < 3u; ++si)
            {
                execState.ssrGpu[si] = unifiedSvGpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedSsrOffset,
                    5u + si * 9u);
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1u;

            D3D12_SHADER_RESOURCE_VIEW_DESC minHiZSrv = depthSrv;
            minHiZSrv.Texture2D.MipLevels = 4u;

            D3D12_SHADER_RESOURCE_VIEW_DESC gbufSrv = depthSrv;
            const DXGI_FORMAT rawThinFmt = ctx.ng.directPresentThinGBufferD3D12->GetDesc().Format;
            gbufSrv.Format = (rawThinFmt != DXGI_FORMAT_UNKNOWN && rawThinFmt != DXGI_FORMAT_R10G10B10A2_TYPELESS)
                ? rawThinFmt
                : DXGI_FORMAT_R10G10B10A2_UNORM;

            D3D12_SHADER_RESOURCE_VIEW_DESC velSrv = depthSrv;
            velSrv.Format = DXGI_FORMAT_R16G16_FLOAT;

            D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv = depthSrv;
            hdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

            D3D12_UNORDERED_ACCESS_VIEW_DESC hdrUav = {};
            hdrUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

            // SPD Hi-Z Build table: t0=gDepth, u0..u3=ssrMinHiZ mip 0..3
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssrHiZCpu(0u));
            for (U32 m = 0u; m < 4u; ++m)
            {
                D3D12_UNORDERED_ACCESS_VIEW_DESC hiZUav = {};
                hiZUav.Format = DXGI_FORMAT_R32_FLOAT;
                hiZUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                hiZUav.Texture2D.MipSlice = m;
                ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.ng.ssrMinHiZD3D12, nullptr, &hiZUav, ssrHiZCpu(1u + m));
            }

            // Set 0: CSSsrTrace — R81 (B6) pre-alpha opaque HDR + R96 (B8) 4-mip closest-Z Hi-Z pyramid at t4.
            ID3D12Resource* const ssrSourceHdr = ctx.preAlphaHdrTex
                ? ctx.preAlphaHdrTex
                : ctx.st.directPresentWorldHdrD3D12;
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssrCpu(0u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssrCpu(0u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ssrSourceHdr, &hdrSrv, ssrCpu(0u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssrCpu(0u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.ssrMinHiZD3D12, &minHiZSrv, ssrCpu(0u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &velSrv, ssrCpu(0u, 5u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssrCpu(0u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.ng.ssrHalfResD3D12, nullptr, &hdrUav, ssrCpu(0u, 7u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, ssrCpu(0u, 8u));

            // Set 1: CSSsrTemporalResolve — 3x3 variance-clipped temporal blend reading ssrHalfRes (t3), velocity (t5), prevHist (t6) -> currHist (u0).
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssrCpu(1u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssrCpu(1u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssrCpu(1u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.ssrHalfResD3D12, &hdrSrv, ssrCpu(1u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &minHiZSrv, ssrCpu(1u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentVelocityD3D12, &velSrv, ssrCpu(1u, 5u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ssrPrevHistTex, &hdrSrv, ssrCpu(1u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ssrCurrHistTex, nullptr, &hdrUav, ssrCpu(1u, 7u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, ssrCpu(1u, 8u));

            // Set 2: CSSsrComposite — bind alpha/water/particle overlay mask at t2 and stabilized currHist at t3.
            D3D12_SHADER_RESOURCE_VIEW_DESC ssrReactSrv = depthSrv;
            ssrReactSrv.Format = DXGI_FORMAT_R8_UNORM;
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, ssrCpu(2u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.directPresentThinGBufferD3D12, &gbufSrv, ssrCpu(2u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &ssrReactSrv, ssrCpu(2u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ssrCurrHistTex, &hdrSrv, ssrCpu(2u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &minHiZSrv, ssrCpu(2u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &velSrv, ssrCpu(2u, 5u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &hdrSrv, ssrCpu(2u, 6u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, ssrCpu(2u, 7u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.st.directPresentWorldHdrD3D12, nullptr, &hdrUav, ssrCpu(2u, 8u));

            execState.ssrHiZConsts = {
                ctx.renderW,
                ctx.renderH,
                ctx.ng.ssrMinHiZWidth,
                ctx.ng.ssrMinHiZHeight,
                ctx.reverseMainDepthPrepass ? 1u : 0u,
                0u,
                0u,
                0u};

            U32 ssrFlags = 0u;
            if (ctx.ng.ssrMinHiZD3D12 != nullptr && ctx.ng.ssrMinHiZWidth >= 8u && ctx.ng.ssrMinHiZHeight >= 8u)
            {
                ssrFlags |= 1u;
            }
            if (ctx.ng.ssrHistoryValid && ctx.hasValidPrevCamRelHistory && !ctx.worldTeleportedThisFrame)
            {
                ssrFlags |= 2u;
            }
            if (ctx.ng.directPresentVelocityD3D12 != nullptr)
            {
                ssrFlags |= 4u;
            }
            if (ctx.ssrDxrHybridRoughOnly)
            {
                ssrFlags |= 8u;
            }
            execState.ssrConsts = {
                ctx.pktInvViewProjMatrix,
                ctx.pktViewProjMatrix,
                ctx.renderW,
                ctx.renderH,
                ctx.ng.ssrWidth,
                ctx.ng.ssrHeight,
                0.55f,
                64.0f,
                0.55f,
                ctx.reverseMainDepthPrepass ? 1u : 0u,
                ctx.ng.ssrMinHiZWidth,
                ctx.ng.ssrMinHiZHeight,
                4u,
                ssrFlags,
                ctx.ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, ctx.renderW)),
                ctx.ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, ctx.renderH)),
                static_cast<U32>(ctx.st.directPresentFrameSerial & 0xFFFFFFFFu),
                0.35f};
        }

        if (ctx.runVolRaysThisFrame)
        {
            auto volCpu = [&](U32 setIdx, U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedVolRaysOffset,
                    setIdx * 4u + localIdx);
            };
            for (U32 si = 0u; si < 2u; ++si)
            {
                execState.volGpu[si] = unifiedSvGpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedVolRaysOffset,
                    si * 4u);
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1u;

            D3D12_SHADER_RESOURCE_VIEW_DESC halfSrv = depthSrv;
            halfSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

            D3D12_UNORDERED_ACCESS_VIEW_DESC hdrUav = {};
            hdrUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

            // Set 0: CSVolumetricRaysHalfRes
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, volCpu(0u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &halfSrv, volCpu(0u, 1u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.ng.volRaysHalfResD3D12, nullptr, &hdrUav, volCpu(0u, 2u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, volCpu(0u, 3u));

            // Set 1: CSVolumetricRaysComposite
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, volCpu(1u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.volRaysHalfResD3D12, &halfSrv, volCpu(1u, 1u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, volCpu(1u, 2u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.st.directPresentWorldHdrD3D12, nullptr, &hdrUav, volCpu(1u, 3u));

            execState.volConsts = {
                ctx.renderW,
                ctx.renderH,
                ctx.ng.volRaysWidth,
                ctx.ng.volRaysHeight,
                ctx.volRaysSunUvX,
                ctx.volRaysSunUvY,
                ctx.clampedVolumetricDensity,
                ctx.volRaysSunVisWeight,
                // R78 (B10): Remove artificial 0.25/0.20/0.15 floor so night scenes do not emit fake sun shafts.
                std::clamp(ctx.st.eepSunColorAndIntensity[0], 0.0f, 4.0f),
                std::clamp(ctx.st.eepSunColorAndIntensity[1], 0.0f, 4.0f),
                std::clamp(ctx.st.eepSunColorAndIntensity[2], 0.0f, 4.0f),
                ctx.reverseMainDepthPrepass ? 1u : 0u};
        }

        const U32 vfPrevHistIdx = ctx.ng.volFogHistoryPingPongIdx & 1u;
        const U32 vfCurrHistIdx = vfPrevHistIdx ^ 1u;
        ID3D12Resource* const vfPrevHistTex = ctx.runVolFogThisFrame ? ctx.ng.volFogHistoryD3D12[vfPrevHistIdx] : nullptr;
        ID3D12Resource* const vfCurrHistTex = ctx.runVolFogThisFrame ? ctx.ng.volFogHistoryD3D12[vfCurrHistIdx] : nullptr;
        ID3D12Resource* const vfIntegratedTex = ctx.runVolFogThisFrame ? ctx.ng.volFogFroxelIntegratedD3D12 : nullptr;
        const bool vfUseFroxel3d =
            ctx.runVolFogThisFrame && vfPrevHistTex != nullptr && vfCurrHistTex != nullptr &&
            vfIntegratedTex != nullptr &&
            ctx.ng.volFogCsmUpload[ctx.slot] != nullptr && ctx.ng.volFogCsmMapped[ctx.slot] != nullptr;
        if (ctx.runSsrThisFrame)
        {
            ctx.ng.ssrHistoryPingPongIdx = ssrCurrHistIdx;
            ctx.ng.ssrHistoryValid = true;
        }
        else
        {
            ctx.ng.ssrHistoryValid = false;
        }
        if (vfUseFroxel3d)
        {
            struct VolFogCsmDataCpu
            {
                std::array<float, 16> csmViewProj0;
                std::array<float, 16> csmViewProj1;
                std::array<float, 16> csmViewProj2;
                std::array<float, 16> prevViewProjForCurrCamRel;
                std::array<float, 4> prevCamDeltaAndFroxelDepth;
                std::array<float, 4> eepHazeColorAndDensity;
                std::array<float, 4> csmSplits;
                std::array<U32, 4> projCookieWorldSlots;
                std::array<float, 4> weatherFogParams;
                std::array<float, 4> weatherFogOptions;
                std::array<float, 4> fogBankCenterAndFade;
                std::array<float, 4> fogBankExtentsAndExt;
                std::array<float, 4> fogBankScaleHAndBaseZ;
                std::array<float, 4> coastalFrontParams;
                std::array<float, 4> coastalFrontTiming;
                std::array<float, 4> cloudMapParams;
                std::array<float, 4> weatherFogLight;
                std::array<float, 4> weatherRoofs;
                std::array<std::array<float, 4>, 3> airLightRows;
                std::array<float, 4> indoorDustParams;
            };
            static_assert(sizeof(VolFogCsmDataCpu) == 544u, "VolFogCsmDataCpu must match HLSL layout (544B <= 1024B)");

            // The grid of traced light tells the fog where it is, under open sky or in a room, and which lamps get there.
            firedodo_dxr_air_light::View vfAirView{};
            ID3D12Resource* vfAirGrid =
                ctx.ng.ptReplaceIndirectActiveThisFrame ? firedodoGetDxrAirLight(vfAirView) : nullptr;
            if (vfAirGrid != nullptr &&
                !firedodo_dxr_air_light::cameraStayedNear(vfAirView, ctx.camWorldPos[0], ctx.camWorldPos[1], ctx.camWorldPos[2]))
            {
                vfAirGrid = nullptr;
            }

            // R89 (B9): Validate up to 4 active projector cookie textures so VolFog samples real gobos/cookies.
            std::array<U32, 4> boundProjCookieSlots{0u, 0u, 0u, 0u};
            if (ctx.st.directPresentSrvMasterHeap != nullptr)
            {
                std::lock_guard<std::mutex> regLock(ctx.st.mutex);
                for (U32 ci = 0u; ci < 4u; ++ci)
                {
                    const U32 rawSlot = ctx.ng.volFogProjCookieSlots[ci];
                    if (rawSlot > 2u && rawSlot < kDirectNativeSrvHeapDescriptors)
                    {
                        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(rawSlot);
                        if (wi < kDirectNativeWorldTexSlotCount &&
                            ctx.st.directPresentWorldTexD3D12[wi] != nullptr &&
                            ctx.st.directPresentWorldTexResourceInSrvState[wi])
                        {
                            boundProjCookieSlots[ci] = rawSlot;
                        }
                    }
                }
            }

            if (ctx.ng.volFogCsmMapped[ctx.slot] != nullptr)
            {
                VolFogCsmDataCpu csmCpu{};
                csmCpu.csmViewProj0 = ctx.pktCsmViewProj[0];
                csmCpu.csmViewProj1 = ctx.pktCsmViewProj[1];
                csmCpu.csmViewProj2 = ctx.pktCsmViewProj[2];
                csmCpu.prevViewProjForCurrCamRel = ctx.prevViewProjForCurrCamRel;
                csmCpu.prevCamDeltaAndFroxelDepth = {
                    ctx.prevCamDelta[0],
                    ctx.prevCamDelta[1],
                    ctx.prevCamDelta[2],
                    static_cast<float>(std::max<U32>(1u, ctx.ng.volFogDepth))};
                float hazeR = std::clamp(ctx.pktEepHorizonHaze[0], 0.01f, 2.5f);
                float hazeG = std::clamp(ctx.pktEepHorizonHaze[1], 0.01f, 2.5f);
                float hazeB = std::clamp(ctx.pktEepHorizonHaze[2], 0.01f, 2.5f);
                if (ctx.weatherFogActive)
                {
                    const auto wSnapVf = firedodo_weather::readGlobalWeatherSnapshot();
                    if (wSnapVf.active)
                    {
                        // Subtle thermal atmospheric haze tint: warm golden summer air (>= 28 C),
                        // crisp cool arctic air (<= -10 C), strictly preserving user EEP sky mood.
                        if (wSnapVf.temperatureC > 28.0f)
                        {
                            const float warmW = std::clamp((wSnapVf.temperatureC - 28.0f) / 14.0f, 0.0f, 1.0f) * 0.18f;
                            hazeR *= (1.0f + 0.14f * warmW);
                            hazeG *= (1.0f + 0.02f * warmW);
                            hazeB *= (1.0f - 0.18f * warmW);
                        }
                        else if (wSnapVf.temperatureC < -10.0f)
                        {
                            const float coldW = std::clamp((-10.0f - wSnapVf.temperatureC) / 12.0f, 0.0f, 1.0f) * 0.16f;
                            hazeR *= (1.0f - 0.08f * coldW);
                            hazeG *= (1.0f + 0.01f * coldW);
                            hazeB *= (1.0f + 0.12f * coldW);
                        }
                    }
                }
                csmCpu.eepHazeColorAndDensity = {
                    std::clamp(hazeR, 0.01f, 2.5f),
                    std::clamp(hazeG, 0.01f, 2.5f),
                    std::clamp(hazeB, 0.01f, 2.5f),
                    std::clamp(ctx.pktEepHorizonHaze[3], 0.0f, 1.0f)};
                const bool vfHasWaterPlane =
                    ctx.volFogWaterPlaneActive && std::isfinite(ctx.waterHeightZ);
                csmCpu.csmSplits = ctx.pktCsmSplits;
                if (vfHasWaterPlane)
                {
                    csmCpu.csmSplits[3] = ctx.waterHeightZ;
                }
                csmCpu.projCookieWorldSlots = boundProjCookieSlots;
                csmCpu.weatherFogParams = {
                    ctx.weatherFogActive ? std::clamp(ctx.weatherFogExtinction, 0.0f, 0.5f) : 0.0f,
                    ctx.weatherFogBaseZ,
                    std::clamp(ctx.weatherFogScaleHeight, 0.5f, 2000.0f),
                    ctx.camWorldPos[2]};
                csmCpu.weatherFogOptions = {
                    std::clamp(ctx.weatherFogBaseR91Density, 0.0f, 2.5f),
                    std::clamp(ctx.weatherFogFarMaxDist, 129.0f, 4096.0f),
                    ctx.weatherFogActive ? 1.0f : 0.0f,
                    std::clamp(ctx.enhancedEepHazeBoost, 0.0f, 1.5f)};
                csmCpu.fogBankCenterAndFade = {
                    ctx.fogBankCenter[0],
                    ctx.fogBankCenter[1],
                    ctx.fogBankCenter[2],
                    std::clamp(ctx.fogBankFadeM, 0.25f, 500.0f)};
                csmCpu.fogBankExtentsAndExt = {
                    std::clamp(ctx.fogBankHalfExtents[0], 1.0f, 512.0f),
                    std::clamp(ctx.fogBankHalfExtents[1], 1.0f, 512.0f),
                    std::clamp(ctx.fogBankHalfExtents[2], 1.0f, 256.0f),
                    ctx.fogBankActive ? std::clamp(ctx.fogBankExtinction, 0.0f, 0.5f) : 0.0f};
                csmCpu.fogBankScaleHAndBaseZ = {
                    std::clamp(ctx.fogBankScaleHeight, 0.5f, 2000.0f),
                    ctx.fogBankBaseZ,
                    ctx.fogBankActive ? 1.0f : 0.0f,
                    ctx.camWorldPos[0]};
                csmCpu.coastalFrontParams = {
                    ctx.coastalFrontOriginXY[0],
                    ctx.coastalFrontOriginXY[1],
                    ctx.coastalFrontDirXY[0],
                    ctx.coastalFrontDirXY[1]};
                csmCpu.coastalFrontTiming = {
                    ctx.coastalFrontPosAlongDir,
                    std::clamp(ctx.coastalFrontHalfWidth, 4.0f, 1000.0f),
                    ctx.coastalFrontActive ? 1.0f : 0.0f,
                    ctx.camWorldPos[1]};
                const bool vfHasCloudMap =
                    ctx.ng.weatherCloudMapValid && (ctx.ng.weatherCloudMapD3D12 != nullptr) &&
                    ctx.weatherSnap.hasCloudMap();
                csmCpu.cloudMapParams = {
                    ctx.ng.weatherCloudMapOriginXY[0],
                    ctx.ng.weatherCloudMapOriginXY[1],
                    vfHasCloudMap ? (1.0f / 2048.0f) : 0.0f,
                    vfHasCloudMap ? std::clamp(ctx.cloudShadowStrength, 0.0f, 1.0f) : 0.0f};
                const std::array<float, 3> fogLight = firedodo_weather::lightInFog(
                    ctx.weatherDaylight, {hazeR, hazeG, hazeB}, std::fabs(ctx.pktEepSunColor[3]));
                csmCpu.weatherFogLight = {fogLight[0], fogLight[1], fogLight[2], 0.0f};
                csmCpu.weatherRoofs = {
                    ctx.ng.weatherShelterAnchorWorld[0],
                    ctx.ng.weatherShelterAnchorWorld[1],
                    ctx.ng.weatherShelterAnchorWorld[2] + 96.0f,
                    ctx.weatherSnap.shelterOcclusionEnabled ? 1.0f : 0.0f};
                if (vfAirGrid != nullptr)
                {
                    csmCpu.airLightRows = firedodo_dxr_air_light::rowsForCamera(
                        vfAirView, ctx.camWorldPos[0], ctx.camWorldPos[1], ctx.camWorldPos[2]);
                }
                const float clampedDust = std::clamp(ctx.indoorDustStrength, 0.0f, 2.0f);
                const bool dustOnlyMode =
                    (clampedDust > 1e-3f) &&
                    (ctx.weatherFogBaseR91Density <= 1e-3f) &&
                    !ctx.weatherFogActive &&
                    (ctx.enhancedEepHazeBoost <= 1e-3f);
                csmCpu.indoorDustParams = {
                    clampedDust,
                    ctx.elapsedTimeSec,
                    dustOnlyMode ? 1.0f : 0.0f,
                    0.0f};
                std::memcpy(ctx.ng.volFogCsmMapped[ctx.slot], &csmCpu, sizeof(VolFogCsmDataCpu));
            }

            auto vfCpu = [&](U32 setIdx, U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedVolFogOffset,
                    setIdx * 14u + localIdx);
            };
            for (U32 si = 0u; si < 3u; ++si)
            {
                execState.vfGpu[si] = unifiedSvGpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.slot,
                    kUnifiedPostPassesBase + kUnifiedVolFogOffset,
                    si * 14u);
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1u;

            D3D12_SHADER_RESOURCE_VIEW_DESC lightsSrv = {};
            lightsSrv.Format = DXGI_FORMAT_UNKNOWN;
            lightsSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            lightsSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            lightsSrv.Buffer.FirstElement = 0u;
            lightsSrv.Buffer.NumElements = std::max<U32>(1u, ctx.clampedPunctualLightCount);
            lightsSrv.Buffer.StructureByteStride = static_cast<U32>(sizeof(FiredodoGpuPunctualLight));
            lightsSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;

            D3D12_SHADER_RESOURCE_VIEW_DESC froxel3dSrv = {};
            froxel3dSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            froxel3dSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            froxel3dSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            froxel3dSrv.Texture3D.MostDetailedMip = 0u;
            froxel3dSrv.Texture3D.MipLevels = 1u;

            D3D12_SHADER_RESOURCE_VIEW_DESC nullCookieSrv = depthSrv;
            nullCookieSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;

            D3D12_SHADER_RESOURCE_VIEW_DESC reactSrv = depthSrv;
            reactSrv.Format = DXGI_FORMAT_R8_UNORM;

            D3D12_SHADER_RESOURCE_VIEW_DESC csmSrv = {};
            csmSrv.Format = DXGI_FORMAT_R32_FLOAT;
            csmSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            csmSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            csmSrv.Texture2DArray.MipLevels = 1u;
            csmSrv.Texture2DArray.FirstArraySlice = 0u;
            csmSrv.Texture2DArray.ArraySize = kDirectNativeCsmCascadeCount;

            D3D12_SHADER_RESOURCE_VIEW_DESC csmDataSrv = {};
            csmDataSrv.Format = DXGI_FORMAT_UNKNOWN;
            csmDataSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            csmDataSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            csmDataSrv.Buffer.FirstElement = 0u;
            csmDataSrv.Buffer.NumElements = 1u;
            csmDataSrv.Buffer.StructureByteStride = static_cast<U32>(sizeof(VolFogCsmDataCpu));
            csmDataSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;

            D3D12_SHADER_RESOURCE_VIEW_DESC projShadowSrv = {};
            projShadowSrv.Format = DXGI_FORMAT_R32_FLOAT;
            projShadowSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            projShadowSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            projShadowSrv.Texture2DArray.MipLevels = 1u;
            projShadowSrv.Texture2DArray.FirstArraySlice = 0u;
            projShadowSrv.Texture2DArray.ArraySize = kDirectNativeProjectorShadowSlotCount;

            D3D12_UNORDERED_ACCESS_VIEW_DESC froxel3dUav = {};
            froxel3dUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            froxel3dUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            froxel3dUav.Texture3D.MipSlice = 0u;
            froxel3dUav.Texture3D.FirstWSlice = 0u;
            froxel3dUav.Texture3D.WSize = std::max<U32>(1u, ctx.ng.volFogDepth);

            D3D12_UNORDERED_ACCESS_VIEW_DESC hdrUav = {};
            hdrUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

            ID3D12Resource* const vfCsmRes =
                (ctx.volFogCsmShadowActive && ctx.st.directPresentShadowDepthD3D12 != nullptr)
                    ? ctx.st.directPresentShadowDepthD3D12
                    : nullptr;
            ID3D12Resource* const vfProjRes =
                (ctx.volFogProjShadowActive && ctx.ng.projectorShadowDepthD3D12 != nullptr)
                    ? ctx.ng.projectorShadowDepthD3D12
                    : nullptr;

            // Set 0: CSVolumetricFogHalfRes (R91 3D Froxel Inject: 12 SRVs t0..t11 + 2 UAVs u0..u1)
            const bool vfBindCloudMap =
                ctx.ng.weatherCloudMapValid && (ctx.ng.weatherCloudMapD3D12 != nullptr) &&
                ctx.weatherSnap.hasCloudMap();
            D3D12_SHADER_RESOURCE_VIEW_DESC cloudMapR16Srv = depthSrv;
            cloudMapR16Srv.Format = DXGI_FORMAT_R16_FLOAT;
            ctx.st.directPresentDevice->CreateShaderResourceView(
                vfBindCloudMap ? ctx.ng.weatherCloudMapD3D12 : nullptr,
                vfBindCloudMap ? &cloudMapR16Srv : &depthSrv,
                vfCpu(0u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.punctualLightsUpload[ctx.slot], &lightsSrv, vfCpu(0u, 1u));
            // t2 is the finished fog in the last pass. Here it is the grid of traced light, which has the same format and
            // rests in COMMON between the passes that use it, so it needs no barrier.
            ctx.st.directPresentDevice->CreateShaderResourceView(vfAirGrid, &froxel3dSrv, vfCpu(0u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(vfCsmRes, &csmSrv, vfCpu(0u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.volFogCsmUpload[ctx.slot], &csmDataSrv, vfCpu(0u, 4u));
            // The mask of t5 is for the composite pass. Here it is the map of roofs, which keeps the fog out of the rooms.
            const bool vfBindRoofs =
                ctx.weatherShelterCurrentThisFrame &&
                ctx.weatherSnap.shelterOcclusionEnabled &&
                ctx.ng.weatherShelterValid && ctx.ng.weatherShelterActiveSrvD3D12 != nullptr;
            ctx.st.directPresentDevice->CreateShaderResourceView(
                vfBindRoofs ? ctx.ng.weatherShelterActiveSrvD3D12 : nullptr,
                vfBindRoofs ? &depthSrv : &reactSrv,
                vfCpu(0u, 5u));
            ctx.st.directPresentDevice->CreateShaderResourceView(vfPrevHistTex, &froxel3dSrv, vfCpu(0u, 6u));
            ctx.st.directPresentDevice->CreateShaderResourceView(vfProjRes, &projShadowSrv, vfCpu(0u, 7u));
            const D3D12_CPU_DESCRIPTOR_HANDLE masterHeapStart =
                ctx.st.directPresentSrvMasterHeap
                    ? ctx.st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart()
                    : D3D12_CPU_DESCRIPTOR_HANDLE{0u};
            for (U32 ci = 0u; ci < 4u; ++ci)
            {
                if (boundProjCookieSlots[ci] > 2u && ctx.st.directPresentSrvMasterHeap != nullptr)
                {
                    D3D12_CPU_DESCRIPTOR_HANDLE srcCookie = masterHeapStart;
                    srcCookie.ptr += static_cast<SIZE_T>(boundProjCookieSlots[ci]) * ctx.st.directPresentSrvDescriptorSize;
                    ctx.st.directPresentDevice->CopyDescriptorsSimple(
                        1u, vfCpu(0u, 8u + ci), srcCookie, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                }
                else
                {
                    ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &nullCookieSrv, vfCpu(0u, 8u + ci));
                }
            }
            ctx.st.directPresentDevice->CreateUnorderedAccessView(vfCurrHistTex, nullptr, &froxel3dUav, vfCpu(0u, 12u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, vfCpu(0u, 13u));

            // Set 1: CSVolumetricFogAccumulate (64-slice front-to-back analytical accumulation)
            D3D12_SHADER_RESOURCE_VIEW_DESC lightsNullSrv = lightsSrv;
            lightsNullSrv.Buffer.NumElements = 1u;
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &depthSrv, vfCpu(1u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &lightsNullSrv, vfCpu(1u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &froxel3dSrv, vfCpu(1u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &csmSrv, vfCpu(1u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.volFogCsmUpload[ctx.slot], &csmDataSrv, vfCpu(1u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &reactSrv, vfCpu(1u, 5u));
            ctx.st.directPresentDevice->CreateShaderResourceView(vfCurrHistTex, &froxel3dSrv, vfCpu(1u, 6u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &projShadowSrv, vfCpu(1u, 7u));
            for (U32 ci = 0u; ci < 4u; ++ci)
            {
                ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &nullCookieSrv, vfCpu(1u, 8u + ci));
            }
            ctx.st.directPresentDevice->CreateUnorderedAccessView(vfIntegratedTex, nullptr, &froxel3dUav, vfCpu(1u, 12u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &hdrUav, vfCpu(1u, 13u));

            // Set 2: CSVolumetricFogComposite (full-res depth-matched trilinear 3D froxel lookup + alpha/water blend)
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.st.directPresentDepthD3D12, &depthSrv, vfCpu(2u, 0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &lightsNullSrv, vfCpu(2u, 1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(vfIntegratedTex, &froxel3dSrv, vfCpu(2u, 2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &csmSrv, vfCpu(2u, 3u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.volFogCsmUpload[ctx.slot], &csmDataSrv, vfCpu(2u, 4u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &reactSrv, vfCpu(2u, 5u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &froxel3dSrv, vfCpu(2u, 6u));
            ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &projShadowSrv, vfCpu(2u, 7u));
            const bool vfHasWaterPlane =
                ctx.volFogWaterPlaneActive && std::isfinite(ctx.waterHeightZ);
            const bool vfHasWaterExclMask =
                vfHasWaterPlane && (ctx.waterExclusionMaskTex != nullptr);
            if (vfHasWaterExclMask)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC exclSrv{};
                exclSrv.Format = DXGI_FORMAT_R8_UNORM;
                exclSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                exclSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                exclSrv.Texture2D.MipLevels = 1u;
                ctx.st.directPresentDevice->CreateShaderResourceView(ctx.waterExclusionMaskTex, &exclSrv, vfCpu(2u, 8u));
                for (U32 ci = 1u; ci < 4u; ++ci)
                {
                    ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &nullCookieSrv, vfCpu(2u, 8u + ci));
                }
            }
            else
            {
                for (U32 ci = 0u; ci < 4u; ++ci)
                {
                    ctx.st.directPresentDevice->CreateShaderResourceView(nullptr, &nullCookieSrv, vfCpu(2u, 8u + ci));
                }
            }
            ctx.st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &froxel3dUav, vfCpu(2u, 12u));
            ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.st.directPresentWorldHdrD3D12, nullptr, &hdrUav, vfCpu(2u, 13u));

            const float sx = ctx.pktSunDir[0];
            const float sy = ctx.pktSunDir[1];
            const float sz = ctx.pktSunDir[2];
            const float sLenSq = sx * sx + sy * sy + sz * sz;
            const float invSLen = (sLenSq > 1e-6f) ? (1.0f / std::sqrt(sLenSq)) : 0.0f;
            const float sunVis = (invSLen > 0.0f) ? std::clamp((sz * invSLen) * 3.0f, 0.0f, 1.0f) : 0.0f;
            const float fogR = std::clamp(ctx.pktEepSunColor[0], 0.0f, 2.5f);
            const float fogG = std::clamp(ctx.pktEepSunColor[1], 0.0f, 2.5f);
            const float fogB = std::clamp(ctx.pktEepSunColor[2], 0.0f, 2.5f);
            const bool vfHistValidNow =
                ctx.ng.volFogHistoryValid &&
                ctx.hasValidPrevCamRelHistory && !ctx.worldTeleportedThisFrame &&
                !ctx.weatherFogResetHistory;
            // Do NOT attenuate composite fog by gReactiveMask (bit 4) in production: gReactiveMask is a 3x3 dilated
            // DLSS reactivity mask, so skipping composite fog where gReactiveMask > 0 caused opaque PBR geometry with
            // PBR alpha overlays (grass, snow, decals, shoreline water, glass) to punch straight through fog with blocky
            // edges. Instead, unified CSVolumetricFogComposite fogs opaque, PBR alpha, and water-plane rays (bit 7) in
            // one pass without double-fogging water (bit 4 stays wired in HLSL for the R95 GPU test suite);
            // bit 8 binds per-pixel waterExclusionMaskTex so boat hulls/docks exclude water clamp locally without ocean flicker.
            (void)ctx.volFogFroxelForwardAlphaActive;
            const U32 vfFlags =
                ((vfCsmRes != nullptr && ctx.ng.volFogCsmUpload[ctx.slot] != nullptr) ? 1u : 0u) |
                (vfHistValidNow ? 2u : 0u) |
                ((vfProjRes != nullptr) ? 8u : 0u) |
                (ctx.weatherFogActive ? 32u : 0u) |
                (vfBindCloudMap ? 64u : 0u) |
                (vfHasWaterPlane ? 128u : 0u) |
                (vfHasWaterExclMask ? 256u : 0u) |
                (vfBindRoofs ? 512u : 0u) |
                (vfAirGrid != nullptr ? 1024u : 0u);

            execState.vfConsts = {
                ctx.pktInvViewProjMatrix,
                sx,
                sy,
                sz,
                sunVis,
                fogR,
                fogG,
                fogB,
                ctx.clampedVolFogDensity,
                ctx.renderW,
                ctx.renderH,
                ctx.ng.volFogWidth,
                ctx.ng.volFogHeight,
                std::min<U32>(ctx.clampedPunctualLightCount, 64u),
                ctx.reverseMainDepthPrepass ? 1u : 0u,
                static_cast<U32>(ctx.st.directPresentFrameSerial & 0xFFFFFFFFu),
                vfFlags,
                0.25f,   // kVolFogFroxelNearM
                128.0f,  // kVolFogFroxelFarM
                ctx.frameCamNearZ,
                ctx.frameCamFarZ};
        }

        // 2. Declare persistent external resources and passes in ng.epilogueComputeRenderGraph.
        //    This eliminates redundant per-pass DEPTH_WRITE <-> SRV and HDR RT <-> UAV round-trips
        //    and routes all async-compute barriers cleanly through ctx.epCsCmd.
        auto& rg = ctx.ng.epilogueComputeRenderGraph;
        rg.reset();

        const bool anyHdrUavWrite =
            ctx.runContactShadowsThisFrame ||
            ctx.runSkinSsssThisFrame ||
            (ctx.runSsgiThisFrame && execState.runSsgiTrace) ||
            ctx.runSsrThisFrame ||
            ctx.runVolRaysThisFrame ||
            ctx.runVolFogThisFrame ||
            ctx.runWeatherVolCloudsThisFrame;

        auto mapAsyncHdrStateToAccess = [](D3D12_RESOURCE_STATES s) noexcept -> RgResourceAccess {
            if (s == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) return RgResourceAccess::UnorderedAccess;
            if (s == D3D12_RESOURCE_STATE_COMMON) return RgResourceAccess::Common;
            return RgResourceAccess::ShaderReadCS;
        };

        const RgResourceAccess hdrInitial = ctx.canAsyncEpilogueCompute
            ? mapAsyncHdrStateToAccess(ctx.asyncEpilogueWorldHdrState)
            : RgResourceAccess::RenderTarget;
        const RgResourceAccess hdrFinal = ctx.canAsyncEpilogueCompute
            ? (anyHdrUavWrite ? RgResourceAccess::UnorderedAccess : RgResourceAccess::ShaderReadCS)
            : RgResourceAccess::RenderTarget;
        const RgResourceAccess depthInitial = ctx.canAsyncEpilogueCompute
            ? RgResourceAccess::ShaderReadCS
            : RgResourceAccess::DepthWrite;
        const RgResourceAccess depthFinal = depthInitial;

        RgResourceDesc hdrDesc{};
        hdrDesc.name = "EpilogueWorldHdr";
        hdrDesc.resource = ctx.st.directPresentWorldHdrD3D12;
        hdrDesc.initialAccess = hdrInitial;
        hdrDesc.finalAccess = hdrFinal;
        hdrDesc.isPersistentHistory = true;
        hdrDesc.isAliasEligible = false;
        const std::uint32_t rgWorldHdr = rg.declareResource(hdrDesc);

        RgResourceDesc depthDesc{};
        depthDesc.name = "EpilogueWorldDepth";
        depthDesc.resource = ctx.st.directPresentDepthD3D12;
        depthDesc.initialAccess = depthInitial;
        depthDesc.finalAccess = depthFinal;
        depthDesc.isPersistentHistory = true;
        depthDesc.isAliasEligible = false;
        const std::uint32_t rgDepth = rg.declareResource(depthDesc);

        std::uint32_t rgSsgiPrevHdr = UINT32_MAX;
        std::uint32_t rgSsgiCurrHist = UINT32_MAX;
        if (ctx.runSsgiThisFrame)
        {
            RgResourceDesc prevDesc{};
            prevDesc.name = "EpilogueSsgiPrevHdr";
            prevDesc.resource = ctx.ng.ssgiPrevHdrD3D12;
            prevDesc.initialAccess = RgResourceAccess::ShaderReadCS;
            prevDesc.finalAccess = RgResourceAccess::ShaderReadCS;
            prevDesc.isPersistentHistory = true;
            prevDesc.isAliasEligible = false;
            rgSsgiPrevHdr = rg.declareResource(prevDesc);

            if (execState.runSsgiTrace && currHistTex)
            {
                RgResourceDesc histDesc{};
                histDesc.name = "EpilogueSsgiCurrHist";
                histDesc.resource = currHistTex;
                histDesc.initialAccess = RgResourceAccess::ShaderReadCS;
                histDesc.finalAccess = RgResourceAccess::ShaderReadCS;
                histDesc.isPersistentHistory = true;
                histDesc.isAliasEligible = false;
                rgSsgiCurrHist = rg.declareResource(histDesc);
            }
        }

        std::uint32_t rgReactiveMask = UINT32_MAX;
        if (ctx.reactiveMaskTex != nullptr &&
            (ctx.runContactShadowsThisFrame || ctx.runSkinSsssThisFrame || ctx.runSsgiThisFrame || ctx.runSsrThisFrame ||
             ctx.runWeatherVolCloudsThisFrame || vfUseFroxel3d))
        {
            RgResourceDesc reactDesc{};
            reactDesc.name = "EpilogueReactiveAlphaMask";
            reactDesc.resource = ctx.reactiveMaskTex;
            reactDesc.initialAccess = RgResourceAccess::Common;
            reactDesc.finalAccess = RgResourceAccess::Common;
            reactDesc.isPersistentHistory = true;
            reactDesc.isAliasEligible = false;
            rgReactiveMask = rg.declareResource(reactDesc);
        }

        ID3D12Resource* const volCloudsAlphaOptDepthTex =
            (ctx.runWeatherVolCloudsThisFrame &&
             ctx.ng.alphaOpticalDepthValidThisFrame &&
             ctx.ng.alphaOpticalDepthD3D12 != nullptr &&
             ctx.ng.phase2TargetsWidth == ctx.renderW &&
             ctx.ng.phase2TargetsHeight == ctx.renderH)
                ? ctx.ng.alphaOpticalDepthD3D12
                : nullptr;
        std::uint32_t rgVolCloudsAlphaOptDepth = UINT32_MAX;
        if (volCloudsAlphaOptDepthTex != nullptr)
        {
            RgResourceDesc optDesc{};
            optDesc.name = "EpilogueVolCloudsAlphaOptDepth";
            optDesc.resource = volCloudsAlphaOptDepthTex;
            optDesc.initialAccess = ctx.canAsyncEpilogueCompute
                ? RgResourceAccess::ShaderReadCS
                : RgResourceAccess::ShaderReadPS;
            optDesc.finalAccess = optDesc.initialAccess;
            optDesc.isPersistentHistory = true;
            optDesc.isAliasEligible = false;
            rgVolCloudsAlphaOptDepth = rg.declareResource(optDesc);
        }

        std::uint32_t rgSkinSsssScratch = UINT32_MAX;
        std::uint32_t rgSkinDirectSpec = UINT32_MAX;
        std::uint32_t rgRrSssGuide = UINT32_MAX;
        if (ctx.runSkinSsssThisFrame && ctx.ng.skinSsssScratchD3D12 != nullptr)
        {
            RgResourceDesc scratchDesc{};
            scratchDesc.name = "EpilogueSkinSsssScratch";
            scratchDesc.resource = ctx.ng.skinSsssScratchD3D12;
            scratchDesc.initialAccess = RgResourceAccess::Common;
            scratchDesc.finalAccess = RgResourceAccess::Common;
            scratchDesc.isPersistentHistory = true;
            scratchDesc.isAliasEligible = false;
            rgSkinSsssScratch = rg.declareResource(scratchDesc);

            if (ctx.ng.skinDirectSpecValidThisFrame &&
                ctx.ng.skinDirectSpecOverlayD3D12 != nullptr &&
                ctx.ng.skinDirectSpecWidth == ctx.renderW &&
                ctx.ng.skinDirectSpecHeight == ctx.renderH)
            {
                RgResourceDesc specDesc{};
                specDesc.name = "EpilogueSkinDirectSpec";
                specDesc.resource = ctx.ng.skinDirectSpecOverlayD3D12;
                specDesc.initialAccess = RgResourceAccess::ShaderReadCS;
                specDesc.finalAccess = RgResourceAccess::ShaderReadCS;
                specDesc.isPersistentHistory = true;
                specDesc.isAliasEligible = false;
                rgSkinDirectSpec = rg.declareResource(specDesc);
            }
            if (ctx.writeRrSssGuideThisFrame &&
                ctx.ng.rrSssGuideD3D12 != nullptr &&
                ctx.ng.rrSssGuideWidth == ctx.renderW &&
                ctx.ng.rrSssGuideHeight == ctx.renderH)
            {
                RgResourceDesc rrGuideDesc{};
                rrGuideDesc.name = "EpilogueDlssRrSssGuide";
                rrGuideDesc.resource = ctx.ng.rrSssGuideD3D12;
                rrGuideDesc.initialAccess = RgResourceAccess::ShaderReadCS;
                rrGuideDesc.finalAccess = RgResourceAccess::ShaderReadCS;
                rrGuideDesc.isPersistentHistory = true;
                rrGuideDesc.isAliasEligible = false;
                rgRrSssGuide = rg.declareResource(rrGuideDesc);
            }
        }

        std::uint32_t rgSsrMinHiZ = UINT32_MAX;
        std::uint32_t rgSsrCurrHist = UINT32_MAX;
        if (ctx.runSsrThisFrame)
        {
            RgResourceDesc ssrHiZDesc{};
            ssrHiZDesc.name = "EpilogueSsrMinHiZ4Mip";
            ssrHiZDesc.resource = ctx.ng.ssrMinHiZD3D12;
            ssrHiZDesc.initialAccess = RgResourceAccess::ShaderReadCS;
            ssrHiZDesc.finalAccess = RgResourceAccess::ShaderReadCS;
            ssrHiZDesc.isPersistentHistory = true;
            ssrHiZDesc.isAliasEligible = false;
            rgSsrMinHiZ = rg.declareResource(ssrHiZDesc);

            RgResourceDesc ssrHistDesc{};
            ssrHistDesc.name = "EpilogueSsrCurrHist";
            ssrHistDesc.resource = ssrCurrHistTex;
            ssrHistDesc.initialAccess = RgResourceAccess::ShaderReadCS;
            ssrHistDesc.finalAccess = RgResourceAccess::ShaderReadCS;
            ssrHistDesc.isPersistentHistory = true;
            ssrHistDesc.isAliasEligible = false;
            rgSsrCurrHist = rg.declareResource(ssrHistDesc);
        }

        std::uint32_t rgVolFogCurrHist = UINT32_MAX;
        std::uint32_t rgVolFogIntegrated = UINT32_MAX;
        // Rests in PS|NON_PS on Direct queue (for forward alpha/water slot 8225u), or in NON_PS on Async Compute queue
        // (bracketed by stageABars/stageBBars on Direct queue). A pixel shader state there fails the whole list, and
        // everything that is made only once in it (the noise of the clouds) is then lost for the session.
        const RgResourceAccess vfIntegratedRest = ctx.canAsyncEpilogueCompute
            ? RgResourceAccess::ShaderReadCS
            : RgResourceAccess::ShaderReadAll;
        std::uint32_t rgVolFogCsmShadow = UINT32_MAX;
        std::uint32_t rgVolFogProjShadow = UINT32_MAX;
        std::uint32_t rgWaterExclMask = UINT32_MAX;
        if (ctx.runSsrThisFrame)
        {
            ctx.ng.ssrHistoryPingPongIdx = ssrCurrHistIdx;
            ctx.ng.ssrHistoryValid = true;
        }
        else
        {
            ctx.ng.ssrHistoryValid = false;
        }
        if (vfUseFroxel3d)
        {
            RgResourceDesc vfHistDesc{};
            vfHistDesc.name = "EpilogueVolFogCurrFroxel";
            vfHistDesc.resource = vfCurrHistTex;
            vfHistDesc.initialAccess = RgResourceAccess::ShaderReadCS;
            vfHistDesc.finalAccess = RgResourceAccess::ShaderReadCS;
            vfHistDesc.isPersistentHistory = true;
            vfHistDesc.isAliasEligible = false;
            rgVolFogCurrHist = rg.declareResource(vfHistDesc);

            RgResourceDesc vfIntDesc{};
            vfIntDesc.name = "EpilogueVolFogIntegrated3D";
            vfIntDesc.resource = vfIntegratedTex;
            vfIntDesc.initialAccess = vfIntegratedRest;
            vfIntDesc.finalAccess = vfIntegratedRest;
            vfIntDesc.isPersistentHistory = true;
            vfIntDesc.isAliasEligible = false;
            rgVolFogIntegrated = rg.declareResource(vfIntDesc);

            if (ctx.volFogCsmShadowActive && ctx.st.directPresentShadowDepthD3D12 != nullptr)
            {
                RgResourceDesc vfCsmDesc{};
                vfCsmDesc.name = "EpilogueVolFogCsmShadow";
                vfCsmDesc.resource = ctx.st.directPresentShadowDepthD3D12;
                vfCsmDesc.initialAccess = ctx.canAsyncEpilogueCompute
                    ? RgResourceAccess::ShaderReadCS
                    : RgResourceAccess::ShaderReadPS;
                vfCsmDesc.finalAccess = vfCsmDesc.initialAccess;
                vfCsmDesc.isPersistentHistory = true;
                vfCsmDesc.isAliasEligible = false;
                rgVolFogCsmShadow = rg.declareResource(vfCsmDesc);
            }
            if (ctx.volFogProjShadowActive && ctx.ng.projectorShadowDepthD3D12 != nullptr)
            {
                RgResourceDesc vfProjDesc{};
                vfProjDesc.name = "EpilogueVolFogProjShadow";
                vfProjDesc.resource = ctx.ng.projectorShadowDepthD3D12;
                vfProjDesc.initialAccess = RgResourceAccess::ShaderReadCS;
                vfProjDesc.finalAccess = RgResourceAccess::ShaderReadCS;
                vfProjDesc.isPersistentHistory = true;
                vfProjDesc.isAliasEligible = false;
                rgVolFogProjShadow = rg.declareResource(vfProjDesc);
            }
            if (ctx.volFogWaterPlaneActive && std::isfinite(ctx.waterHeightZ) &&
                ctx.waterExclusionMaskTex != nullptr)
            {
                RgResourceDesc exclDesc{};
                exclDesc.name = "EpilogueVolFogWaterExclMask";
                exclDesc.resource = ctx.waterExclusionMaskTex;
                exclDesc.initialAccess = RgResourceAccess::Common;
                exclDesc.finalAccess = RgResourceAccess::Common;
                exclDesc.isPersistentHistory = true;
                exclDesc.isAliasEligible = false;
                rgWaterExclMask = rg.declareResource(exclDesc);
            }
        }

        std::uint32_t lastPassId = UINT32_MAX;
        std::uint32_t activePassCount = 0u;
        auto chainPass = [&](const char* name,
                             const RgPassAccess* acc,
                             std::uint32_t accCount,
                             void (*execFn)(void*, ID3D12GraphicsCommandList*)) noexcept {
            const std::uint32_t pid = rg.addPass(name, ctx.epQueueKind, acc, accCount, execFn, &execState);
            if (lastPassId != UINT32_MAX)
            {
                rg.addDependency(lastPassId, pid);
            }
            lastPassId = pid;
            ++activePassCount;
        };

        // Pass callbacks
        auto execSkinSsssH = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSkinSeparableSssH");
            cl->SetComputeRootSignature(c.ng.skinSsssRootSig);
            cl->SetComputeRoot32BitConstants(0u, 24u, &es.skinSsssConsts, 0u);
            cl->SetPipelineState(c.ng.skinSsssHPso);
            cl->SetComputeRootDescriptorTable(1u, es.skinSsssGpu[0]);
            cl->Dispatch((c.renderW + 7u) / 8u, (c.renderH + 7u) / 8u, 1u);
        };

        auto execSkinSsssV = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSkinSeparableSssV");
            cl->SetComputeRootSignature(c.ng.skinSsssRootSig);
            cl->SetComputeRoot32BitConstants(0u, 24u, &es.skinSsssConsts, 0u);
            cl->SetPipelineState(c.ng.skinSsssVPso);
            cl->SetComputeRootDescriptorTable(1u, es.skinSsssGpu[1]);
            cl->Dispatch((c.renderW + 7u) / 8u, (c.renderH + 7u) / 8u, 1u);
        };

        auto execContactShadows = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeContactShadows");
            cl->SetComputeRootSignature(c.ng.contactShadowsRootSig);
            cl->SetComputeRoot32BitConstants(0u, 40u, &es.csConsts, 0u);
            cl->SetPipelineState(c.ng.contactShadowsPso);
            cl->SetComputeRootDescriptorTable(1u, es.csGpu);
            cl->Dispatch((c.renderW + 7u) / 8u, (c.renderH + 7u) / 8u, 1u);
        };

        auto execSsgiTraceAndDenoise = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSsgiTraceDenoise");
            cl->SetComputeRootSignature(c.ng.ssgiRootSig);
            cl->SetComputeRoot32BitConstants(0u, 28u, &es.ssgiConsts, 0u);
            c.ng.epilogueComputeTransientPool.activateForPass(
                cl, RgTransientSlot::SsgiRaw, RgResourceAccess::UnorderedAccess,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
            cl->SetPipelineState(c.ng.ssgiTracePso);
            cl->SetComputeRootDescriptorTable(1u, es.ssgiGpu[0]);
            cl->Dispatch((c.ng.ssgiWidth + 7u) / 8u, (c.ng.ssgiHeight + 7u) / 8u, 1u);

            c.ng.epilogueComputeTransientPool.transitionSlot(
                cl, RgTransientSlot::SsgiRaw, RgResourceAccess::ShaderReadCS,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
            cl->SetPipelineState(c.ng.ssgiDenoisePso);
            cl->SetComputeRootDescriptorTable(1u, es.ssgiGpu[1]);
            cl->Dispatch((c.ng.ssgiWidth + 7u) / 8u, (c.ng.ssgiHeight + 7u) / 8u, 1u);

            c.ng.epilogueComputeTransientPool.transitionSlot(
                cl, RgTransientSlot::SsgiRaw, RgResourceAccess::Common,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
        };

        auto execSsgiDownsamplePrev = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSsgiDownsamplePrev");
            cl->SetComputeRootSignature(c.ng.ssgiRootSig);
            cl->SetComputeRoot32BitConstants(0u, 28u, &es.ssgiConsts, 0u);
            cl->SetPipelineState(c.ng.ssgiDownsamplePrevPso);
            cl->SetComputeRootDescriptorTable(1u, es.ssgiGpu[2]);
            cl->Dispatch((c.ng.ssgiWidth + 7u) / 8u, (c.ng.ssgiHeight + 7u) / 8u, 1u);
        };

        auto execSsgiComposite = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSsgiComposite");
            cl->SetComputeRootSignature(c.ng.ssgiRootSig);
            cl->SetComputeRoot32BitConstants(0u, 28u, &es.ssgiConsts, 0u);
            cl->SetPipelineState(c.ng.ssgiCompositePso);
            cl->SetComputeRootDescriptorTable(1u, es.ssgiGpu[3]);
            cl->Dispatch((c.renderW + 7u) / 8u, (c.renderH + 7u) / 8u, 1u);
        };

        auto execSsrBuildHiZ = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSsrBuildMinHiZ");
            cl->SetComputeRootSignature(c.ng.ssrHiZRootSig);
            cl->SetComputeRoot32BitConstants(0u, 8u, &es.ssrHiZConsts, 0u);
            cl->SetPipelineState(c.ng.ssrBuildHiZPso);
            cl->SetComputeRootDescriptorTable(1u, es.ssrHiZGpu);
            cl->Dispatch((c.ng.ssrMinHiZWidth + 7u) / 8u, (c.ng.ssrMinHiZHeight + 7u) / 8u, 1u);
        };

        auto execSsrTrace = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSsrTrace");
            cl->SetComputeRootSignature(c.ng.ssrRootSig);
            cl->SetComputeRoot32BitConstants(0u, 48u, &es.ssrConsts, 0u);
            c.ng.epilogueComputeTransientPool.activateForPass(
                cl, RgTransientSlot::SsrHalfRes, RgResourceAccess::UnorderedAccess,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
            cl->SetPipelineState(c.ng.ssrTracePso);
            cl->SetComputeRootDescriptorTable(1u, es.ssrGpu[0]);
            cl->Dispatch((c.ng.ssrWidth + 7u) / 8u, (c.ng.ssrHeight + 7u) / 8u, 1u);
            c.ng.epilogueComputeTransientPool.transitionSlot(
                cl, RgTransientSlot::SsrHalfRes, RgResourceAccess::ShaderReadCS,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
        };

        auto execSsrTemporalResolve = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSsrTemporalResolve");
            cl->SetComputeRootSignature(c.ng.ssrRootSig);
            cl->SetComputeRoot32BitConstants(0u, 48u, &es.ssrConsts, 0u);
            cl->SetPipelineState(c.ng.ssrTemporalPso);
            cl->SetComputeRootDescriptorTable(1u, es.ssrGpu[1]);
            cl->Dispatch((c.ng.ssrWidth + 7u) / 8u, (c.ng.ssrHeight + 7u) / 8u, 1u);
            c.ng.epilogueComputeTransientPool.transitionSlot(
                cl, RgTransientSlot::SsrHalfRes, RgResourceAccess::Common,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
        };

        auto execSsrComposite = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeSsrComposite");
            cl->SetComputeRootSignature(c.ng.ssrRootSig);
            cl->SetComputeRoot32BitConstants(0u, 48u, &es.ssrConsts, 0u);
            cl->SetPipelineState(c.ng.ssrCompositePso);
            cl->SetComputeRootDescriptorTable(1u, es.ssrGpu[2]);
            cl->Dispatch((c.renderW + 7u) / 8u, (c.renderH + 7u) / 8u, 1u);
        };

        auto execVolRays = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeVolumetricRays");
            cl->SetComputeRootSignature(c.ng.volRaysRootSig);
            cl->SetComputeRoot32BitConstants(0u, 12u, &es.volConsts, 0u);
            cl->SetComputeRootDescriptorTable(1u, es.volGpu[0]);
            c.ng.epilogueComputeTransientPool.activateForPass(
                cl, RgTransientSlot::VolRaysHalfRes, RgResourceAccess::UnorderedAccess,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
            cl->SetPipelineState(c.ng.volRaysTracePso);
            cl->Dispatch((c.ng.volRaysWidth + 7u) / 8u, (c.ng.volRaysHeight + 7u) / 8u, 1u);

            c.ng.epilogueComputeTransientPool.transitionSlot(
                cl, RgTransientSlot::VolRaysHalfRes, RgResourceAccess::ShaderReadCS,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
            cl->SetPipelineState(c.ng.volRaysCompositePso);
            cl->SetComputeRootDescriptorTable(1u, es.volGpu[1]);
            cl->Dispatch((c.renderW + 7u) / 8u, (c.renderH + 7u) / 8u, 1u);

            c.ng.epilogueComputeTransientPool.transitionSlot(
                cl, RgTransientSlot::VolRaysHalfRes, RgResourceAccess::Common,
                c.epQueueKind, c.ebActiveThisFrame,
                &c.perf.resourceBarrierCalls, &c.perf.resourceTransitionsCount);
        };

        auto execWeatherVolClouds = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_WeatherVolumetricClouds");
            ID3D12Resource* const alphaOptRes =
                (c.ng.alphaOpticalDepthValidThisFrame &&
                 c.ng.alphaOpticalDepthD3D12 != nullptr &&
                 c.ng.phase2TargetsWidth == c.renderW &&
                 c.ng.phase2TargetsHeight == c.renderH)
                    ? c.ng.alphaOpticalDepthD3D12
                    : nullptr;
            const DirectNativeWeatherVolCloudsContext vcCtx{
                c.st, c.ng, c.perf, cl,
                c.slot, c.renderW, c.renderH,
                c.st.directPresentDepthD3D12,
                c.reactiveMaskTex,
                alphaOptRes,
                c.preAlphaHdrTex,
                c.st.directPresentWorldHdrD3D12,
                c.pktInvViewProjMatrix,
                c.prevViewProjForCurrCamRel,
                c.camWorldPos,
                c.prevCamDelta,
                c.pktSunDir,
                c.pktEepSunColor,
                c.pktEepHorizonHaze,
                c.pktEepSkyZenith,
                c.pktEepCloudColor,
                c.weatherSnap,
                c.eepCloudCoverage,
                c.frameCamFarZ,
                c.weatherFrameIndex,
                c.reverseMainDepthPrepass,
                c.hasValidPrevCamRelHistory,
                c.worldTeleportedThisFrame,
                true,
                c.canAsyncEpilogueCompute,
                c.regionHandle,
                c.weatherDaylight};
            (void)recordDirectNativeWeatherVolCloudsPassLocked(vcCtx);
        };

        auto execVolFogTrace = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeVolumetricFogFroxelInject");
            cl->SetComputeRootSignature(c.ng.volFogRootSig);
            cl->SetComputeRoot32BitConstants(0u, 36u, &es.vfConsts, 0u);
            cl->SetPipelineState(c.ng.volFogTracePso);
            cl->SetComputeRootDescriptorTable(1u, es.vfGpu[0]);
            cl->Dispatch(
                (c.ng.volFogWidth + 7u) / 8u,
                (c.ng.volFogHeight + 7u) / 8u,
                (std::max<U32>(1u, c.ng.volFogDepth) + 3u) / 4u);
        };

        auto execVolFogAccumulate = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeVolumetricFogFroxelAccum");
            cl->SetComputeRootSignature(c.ng.volFogRootSig);
            cl->SetComputeRoot32BitConstants(0u, 36u, &es.vfConsts, 0u);
            cl->SetPipelineState(c.ng.volFogAccumulatePso);
            cl->SetComputeRootDescriptorTable(1u, es.vfGpu[1]);
            cl->Dispatch((c.ng.volFogWidth + 7u) / 8u, (c.ng.volFogHeight + 7u) / 8u, 1u);
        };

        auto execVolFogComposite = [](void* raw, ID3D12GraphicsCommandList* cl) {
            auto& es = *static_cast<EpilogueGraphExecState*>(raw);
            auto& c = *es.ctx;
            D3D12ScopedPixEvent pix(cl, L"Pass_NativeVolumetricFogComposite");
            cl->SetComputeRootSignature(c.ng.volFogRootSig);
            cl->SetComputeRoot32BitConstants(0u, 36u, &es.vfConsts, 0u);
            cl->SetPipelineState(c.ng.volFogCompositePso);
            cl->SetComputeRootDescriptorTable(1u, es.vfGpu[2]);
            cl->Dispatch((c.renderW + 7u) / 8u, (c.renderH + 7u) / 8u, 1u);
        };

        if (ctx.runSkinSsssThisFrame && rgSkinSsssScratch != UINT32_MAX)
        {
            RgPassAccess hAcc[5] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::ShaderReadCS},
                {rgSkinSsssScratch, RgResourceAccess::UnorderedAccess},
                {0u, RgResourceAccess::Common},
                {0u, RgResourceAccess::Common}};
            std::uint32_t hN = 3u;
            if (rgReactiveMask != UINT32_MAX)
            {
                hAcc[hN++] = {rgReactiveMask, RgResourceAccess::ShaderReadCS};
            }
            if (rgSkinDirectSpec != UINT32_MAX)
            {
                hAcc[hN++] = {rgSkinDirectSpec, RgResourceAccess::ShaderReadCS};
            }
            chainPass("Epilogue_SkinSsssH", hAcc, hN, execSkinSsssH);

            RgPassAccess vAcc[6] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgSkinSsssScratch, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::UnorderedAccess},
                {0u, RgResourceAccess::Common},
                {0u, RgResourceAccess::Common},
                {0u, RgResourceAccess::Common}};
            std::uint32_t vN = 3u;
            if (rgReactiveMask != UINT32_MAX)
            {
                vAcc[vN++] = {rgReactiveMask, RgResourceAccess::ShaderReadCS};
            }
            if (rgSkinDirectSpec != UINT32_MAX)
            {
                vAcc[vN++] = {rgSkinDirectSpec, RgResourceAccess::ShaderReadCS};
            }
            if (rgRrSssGuide != UINT32_MAX)
            {
                vAcc[vN++] = {rgRrSssGuide, RgResourceAccess::UnorderedAccess};
            }
            chainPass("Epilogue_SkinSsssV", vAcc, vN, execSkinSsssV);
        }

        if (ctx.runContactShadowsThisFrame)
        {
            RgPassAccess acc[3] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::UnorderedAccess},
                {0u, RgResourceAccess::Common}};
            std::uint32_t accN = 2u;
            if (rgReactiveMask != UINT32_MAX)
            {
                acc[accN++] = {rgReactiveMask, RgResourceAccess::ShaderReadCS};
            }
            chainPass("Epilogue_ContactShadows", acc, accN, execContactShadows);
        }

        if (ctx.runSsgiThisFrame)
        {
            if (execState.runSsgiTrace)
            {
                const RgPassAccess traceAcc[3] = {
                    {rgDepth, RgResourceAccess::ShaderReadCS},
                    {rgSsgiPrevHdr, RgResourceAccess::ShaderReadCS},
                    {rgSsgiCurrHist, RgResourceAccess::UnorderedAccess}};
                chainPass("Epilogue_SsgiTraceDenoise", traceAcc, 3u, execSsgiTraceAndDenoise);
            }
            const RgPassAccess downAcc[2] = {
                {rgWorldHdr, RgResourceAccess::ShaderReadCS},
                {rgSsgiPrevHdr, RgResourceAccess::UnorderedAccess}};
            chainPass("Epilogue_SsgiDownsamplePrev", downAcc, 2u, execSsgiDownsamplePrev);

            if (execState.runSsgiTrace)
            {
                RgPassAccess compAcc[5] = {
                    {rgDepth, RgResourceAccess::ShaderReadCS},
                    {rgSsgiCurrHist, RgResourceAccess::ShaderReadCS},
                    {rgSsgiPrevHdr, RgResourceAccess::ShaderReadCS},
                    {rgWorldHdr, RgResourceAccess::UnorderedAccess},
                    {0u, RgResourceAccess::Common}};
                std::uint32_t compN = 4u;
                if (rgReactiveMask != UINT32_MAX)
                {
                    compAcc[compN++] = {rgReactiveMask, RgResourceAccess::ShaderReadCS};
                }
                chainPass("Epilogue_SsgiComposite", compAcc, compN, execSsgiComposite);
            }
        }

        if (ctx.runSsrThisFrame)
        {
            const RgPassAccess hiZAcc[2] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgSsrMinHiZ, RgResourceAccess::UnorderedAccess}};
            chainPass("Epilogue_SsrBuildHiZ", hiZAcc, 2u, execSsrBuildHiZ);

            const RgPassAccess traceAcc[3] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgSsrMinHiZ, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::ShaderReadCS}};
            chainPass("Epilogue_SsrTrace", traceAcc, 3u, execSsrTrace);

            const RgPassAccess tempAcc[2] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgSsrCurrHist, RgResourceAccess::UnorderedAccess}};
            chainPass("Epilogue_SsrTemporalResolve", tempAcc, 2u, execSsrTemporalResolve);

            RgPassAccess compAcc[4] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgSsrCurrHist, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::UnorderedAccess},
                {0u, RgResourceAccess::Common}};
            std::uint32_t compN = 3u;
            if (rgReactiveMask != UINT32_MAX)
            {
                compAcc[compN++] = {rgReactiveMask, RgResourceAccess::ShaderReadCS};
            }
            chainPass("Epilogue_SsrComposite", compAcc, compN, execSsrComposite);
        }

        if (ctx.runVolRaysThisFrame)
        {
            const RgPassAccess acc[2] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::UnorderedAccess}};
            chainPass("Epilogue_VolRays", acc, 2u, execVolRays);
        }

        if (ctx.runSsrThisFrame)
        {
            ctx.ng.ssrHistoryPingPongIdx = ssrCurrHistIdx;
            ctx.ng.ssrHistoryValid = true;
        }
        else
        {
            ctx.ng.ssrHistoryValid = false;
        }
        if (ctx.runWeatherVolCloudsThisFrame)
        {
            RgPassAccess vcAcc[4] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::UnorderedAccess},
                {0u, RgResourceAccess::Common},
                {0u, RgResourceAccess::Common}};
            std::uint32_t vcN = 2u;
            if (rgReactiveMask != UINT32_MAX)
            {
                vcAcc[vcN++] = {rgReactiveMask, RgResourceAccess::ShaderReadCS};
            }
            if (rgVolCloudsAlphaOptDepth != UINT32_MAX)
            {
                vcAcc[vcN++] = {rgVolCloudsAlphaOptDepth, RgResourceAccess::ShaderReadCS};
            }
            chainPass("Epilogue_WeatherVolClouds", vcAcc, vcN, execWeatherVolClouds);
        }

        if (vfUseFroxel3d)
        {
            RgPassAccess traceAcc[3] = {
                {rgVolFogCurrHist, RgResourceAccess::UnorderedAccess},
                {0u, RgResourceAccess::Common},
                {0u, RgResourceAccess::Common}};
            std::uint32_t traceN = 1u;
            if (rgVolFogCsmShadow != UINT32_MAX)
            {
                traceAcc[traceN++] = {rgVolFogCsmShadow, RgResourceAccess::ShaderReadCS};
            }
            if (rgVolFogProjShadow != UINT32_MAX)
            {
                traceAcc[traceN++] = {rgVolFogProjShadow, RgResourceAccess::ShaderReadCS};
            }
            chainPass("Epilogue_VolFogTrace", traceAcc, traceN, execVolFogTrace);

            const RgPassAccess accumAcc[2] = {
                {rgVolFogCurrHist, RgResourceAccess::ShaderReadCS},
                {rgVolFogIntegrated, RgResourceAccess::UnorderedAccess}};
            chainPass("Epilogue_VolFogAccumulate", accumAcc, 2u, execVolFogAccumulate);

            RgPassAccess compAcc[5] = {
                {rgDepth, RgResourceAccess::ShaderReadCS},
                {rgVolFogIntegrated, RgResourceAccess::ShaderReadCS},
                {rgWorldHdr, RgResourceAccess::UnorderedAccess},
                {0u, RgResourceAccess::Common},
                {0u, RgResourceAccess::Common}};
            std::uint32_t compN = 3u;
            if (rgReactiveMask != UINT32_MAX)
            {
                compAcc[compN++] = {rgReactiveMask, RgResourceAccess::ShaderReadCS};
            }
            if (rgWaterExclMask != UINT32_MAX)
            {
                compAcc[compN++] = {rgWaterExclMask, RgResourceAccess::ShaderReadCS};
            }
            chainPass("Epilogue_VolFogComposite", compAcc, compN, execVolFogComposite);
        }

        // Finalize pass returns all persistent external resources to their exact post-epilogue states.
        RgPassAccess finAcc[16] = {};
        std::uint32_t finN = 0u;
        finAcc[finN++] = {rgWorldHdr, hdrFinal};
        finAcc[finN++] = {rgDepth, depthFinal};
        if (rgSsgiPrevHdr != UINT32_MAX)
        {
            finAcc[finN++] = {rgSsgiPrevHdr, RgResourceAccess::ShaderReadCS};
        }
        if (rgSsgiCurrHist != UINT32_MAX)
        {
            finAcc[finN++] = {rgSsgiCurrHist, RgResourceAccess::ShaderReadCS};
        }
        if (rgReactiveMask != UINT32_MAX)
        {
            finAcc[finN++] = {rgReactiveMask, RgResourceAccess::Common};
        }
        if (rgVolCloudsAlphaOptDepth != UINT32_MAX)
        {
            finAcc[finN++] = {
                rgVolCloudsAlphaOptDepth,
                ctx.canAsyncEpilogueCompute ? RgResourceAccess::ShaderReadCS : RgResourceAccess::ShaderReadPS};
        }
        if (rgSsrMinHiZ != UINT32_MAX)
        {
            finAcc[finN++] = {rgSsrMinHiZ, RgResourceAccess::ShaderReadCS};
        }
        if (rgSsrCurrHist != UINT32_MAX)
        {
            finAcc[finN++] = {rgSsrCurrHist, RgResourceAccess::ShaderReadCS};
        }
        if (rgVolFogCurrHist != UINT32_MAX)
        {
            finAcc[finN++] = {rgVolFogCurrHist, RgResourceAccess::ShaderReadCS};
        }
        if (rgVolFogIntegrated != UINT32_MAX)
        {
            finAcc[finN++] = {rgVolFogIntegrated, vfIntegratedRest};
        }
        if (rgVolFogCsmShadow != UINT32_MAX)
        {
            finAcc[finN++] = {
                rgVolFogCsmShadow,
                ctx.canAsyncEpilogueCompute ? RgResourceAccess::ShaderReadCS : RgResourceAccess::ShaderReadPS};
        }
        if (rgVolFogProjShadow != UINT32_MAX)
        {
            finAcc[finN++] = {rgVolFogProjShadow, RgResourceAccess::ShaderReadCS};
        }
        if (rgWaterExclMask != UINT32_MAX)
        {
            finAcc[finN++] = {rgWaterExclMask, RgResourceAccess::Common};
        }
        chainPass("Epilogue_Finalize", finAcc, finN, nullptr);

        if (rg.compile(false))
        {
            // Execute with legacy transitions (matching RenderTarget/DepthWrite/SRV/UAV contracts
            // across both Direct and Async Compute epilogue command lists without COMMON round-trips).
            rg.execute(
                ctx.epCsCmd,
                false,
                &ctx.perf.resourceBarrierCalls,
                &ctx.perf.resourceTransitionsCount);
            sEpilogueComputeRgExecCount.fetch_add(1u, std::memory_order_relaxed);
            sEpilogueComputeRgPassesExecuted.fetch_add(activePassCount, std::memory_order_relaxed);
        }

        if (ctx.canAsyncEpilogueCompute)
        {
            ctx.asyncEpilogueWorldHdrState = toLegacyState(hdrFinal, ctx.epQueueKind);
        }

        if (ctx.runSsgiThisFrame)
        {
            if (execState.runSsgiTrace)
            {
                ctx.ng.ssgiHistoryPingPongIdx = currHistIdx;
                ctx.ng.ssgiHistoryValid = true;
            }
            else
            {
                ctx.ng.ssgiHistoryValid = false;
            }
            ctx.ng.ssgiPrevHdrValid = true;
        }
        if (ctx.runSsrThisFrame)
        {
            ctx.ng.ssrHistoryPingPongIdx = ssrCurrHistIdx;
            ctx.ng.ssrHistoryValid = true;
        }
        else
        {
            ctx.ng.ssrHistoryValid = false;
        }
        if (!ctx.runWeatherVolCloudsThisFrame)
        {
            ctx.ng.weatherVolCloudsHistoryValid = false;
        }
        if (vfUseFroxel3d)
        {
            ctx.ng.volFogHistoryPingPongIdx = vfCurrHistIdx;
            ctx.ng.volFogHistoryValid = true;
            ctx.ng.volFogFroxelIntegratedValid = true;
        }
        else if (!ctx.runVolFogThisFrame)
        {
            ctx.ng.volFogHistoryValid = false;
            ctx.ng.volFogFroxelIntegratedValid = false;
        }
    }
} // namespace firedodo_d3d12_cutover
