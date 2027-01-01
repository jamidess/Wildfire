// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_gtao_and_hiz.cpp
 * @brief Pass_WaveCGtao and Pass_HiZPyramidAndCullCompute render-pass recorders (M3c).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_pass_gtao_and_hiz_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace firedodo_d3d12_cutover
{
    void recordDirectNativeWaveCGtaoLocked(
        const DirectNativeGtaoContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        const D3D12_VIEWPORT& vpDesc = ctx.vpDesc;
        const D3D12_RECT& fullScissor = ctx.fullScissor;
        const std::array<float, 16>& pktViewMatrix = ctx.pktViewMatrix;
        const std::array<float, 16>& pktProjMatrix = ctx.pktProjMatrix;
        const U32 slot = ctx.slot;
        const U32 renderW = ctx.renderW;
        const U32 renderH = ctx.renderH;
        const U64 pktFrameIndex = ctx.pktFrameIndex;
        const bool gtaoPassReadyThisFrame = ctx.gtaoPassReadyThisFrame;
        const bool ebActiveThisFrame = ctx.ebActiveThisFrame;
        const bool reverseMainDepthPrepass = ctx.reverseMainDepthPrepass;
        const float frameCamNearZ = ctx.frameCamNearZ;
        const float frameCamFarZ = ctx.frameCamFarZ;
        const float pktSsaoFactor = ctx.pktSsaoFactor;
        const float pktSsaoEffect = ctx.pktSsaoEffect;
        const float pktGtaoRadiusMeters = ctx.pktGtaoRadiusMeters;
        const float pktSsaoMaxScale = ctx.pktSsaoMaxScale;

        if (!gtaoPassReadyThisFrame ||
            !st.directPresentDepthD3D12 ||
            !ng.directPresentThinGBufferD3D12 ||
            !ng.gtaoRawTex ||
            !ng.gtaoOcclusionTex ||
            !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u ||
            !ng.gtaoRtvHeap ||
            !ng.gtaoRootSig ||
            !ng.gtaoHorizonPso ||
            !ng.gtaoBlurPso)
        {
            if (st.directPresentTimestampQueryHeap)
            {
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 10u);
                noteDirectNativeTimestampMask(st, slot, 1u << 10u);
            }
            return;
        }

        D3D12ScopedPixEvent pixGtao(recList, L"Pass_WaveCGtao");
        auto gtaoGpuSrv = [&](U32 idx) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
            return unifiedSvGpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                slot,
                kUnifiedPostPassesBase + kUnifiedGtaoOffset,
                idx);
        };
        D3D12_CPU_DESCRIPTOR_HANDLE rawRtv = ng.gtaoRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE occRtv = rawRtv;
        occRtv.ptr += static_cast<SIZE_T>(ng.gtaoRtvStride);

        WaveCGtaoConstants gtaoCb{};
        gtaoCb.viewRow0[0] = pktViewMatrix[0];
        gtaoCb.viewRow0[1] = pktViewMatrix[1];
        gtaoCb.viewRow0[2] = pktViewMatrix[2];
        gtaoCb.viewRow0[3] = std::isfinite(pktProjMatrix[2]) ? pktProjMatrix[2] : 0.0f;
        gtaoCb.viewRow1[0] = pktViewMatrix[4];
        gtaoCb.viewRow1[1] = pktViewMatrix[5];
        gtaoCb.viewRow1[2] = pktViewMatrix[6];
        gtaoCb.viewRow1[3] = std::isfinite(pktProjMatrix[6]) ? pktProjMatrix[6] : 0.0f;
        gtaoCb.viewRow2[0] = pktViewMatrix[8];
        gtaoCb.viewRow2[1] = pktViewMatrix[9];
        gtaoCb.viewRow2[2] = pktViewMatrix[10];
        gtaoCb.viewRow2[3] = 0.0f;
        const float projX = std::max(1e-4f, std::fabs(pktProjMatrix[0]));
        const float projY = std::max(1e-4f, std::fabs(pktProjMatrix[5]));
        gtaoCb.projScaleX = projX;
        gtaoCb.projScaleY = projY;
        gtaoCb.nearZ = frameCamNearZ;
        gtaoCb.farZ = frameCamFarZ;
        gtaoCb.renderW = std::max<U32>(1u, renderW);
        gtaoCb.renderH = std::max<U32>(1u, renderH);
        gtaoCb.reverseZ = reverseMainDepthPrepass ? 1u : 0u;
        gtaoCb.frameIndex = static_cast<U32>(pktFrameIndex & 0xFFFFu);
        gtaoCb.ssaoFactor = std::isfinite(pktSsaoFactor) ? std::max(0.05f, pktSsaoFactor) : 1.0f;
        gtaoCb.ssaoEffect = std::isfinite(pktSsaoEffect) ? std::clamp(pktSsaoEffect, 0.0f, 1.0f) : 0.8f;
        gtaoCb.gtaoRadiusMeters = pktGtaoRadiusMeters;
        gtaoCb.ssaoMaxScale = std::isfinite(pktSsaoMaxScale) ? std::max(4.0f, pktSsaoMaxScale) : 64.0f;

        if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
        {
            using namespace firedodo_d3d12_render_graph;
            static thread_local FiredodoRenderGraph sGtaoRg{};
            sGtaoRg.reset();

            RgResourceDesc depthDesc{};
            depthDesc.name = "GtaoWorldDepth";
            depthDesc.resource = st.directPresentDepthD3D12;
            depthDesc.initialAccess = RgResourceAccess::DepthWrite;
            depthDesc.finalAccess = RgResourceAccess::DepthWrite;
            depthDesc.isPersistentHistory = true;
            depthDesc.isAliasEligible = false;
            const std::uint32_t rDepth = sGtaoRg.declareResource(depthDesc);

            struct GtaoRgPayload
            {
                DirectNativeNextGenState* ngPtr = nullptr;
                WorkerSceneRecordStats* lsPtr = nullptr;
                WaveCGtaoConstants cb{};
                D3D12_VIEWPORT vp{};
                D3D12_RECT scissor{};
                D3D12_CPU_DESCRIPTOR_HANDLE rawRtv{};
                D3D12_CPU_DESCRIPTOR_HANDLE occRtv{};
                D3D12_GPU_DESCRIPTOR_HANDLE srv0{};
                D3D12_GPU_DESCRIPTOR_HANDLE srv2{};
                bool ebActive = false;
            } payload{
                &ng, &ls, gtaoCb, vpDesc, fullScissor,
                rawRtv, occRtv, gtaoGpuSrv(0u), gtaoGpuSrv(2u), ebActiveThisFrame};

            auto execHorizon = [](void* raw, ID3D12GraphicsCommandList* cl) {
                auto& p = *static_cast<GtaoRgPayload*>(raw);
                p.ngPtr->directTransientPool.activateForPass(
                    cl, RgTransientSlot::GtaoRaw, RgResourceAccess::RenderTarget,
                    RgQueueKind::Direct, p.ebActive,
                    &p.lsPtr->resourceBarrierCalls, &p.lsPtr->resourceTransitionsCount);
                cl->SetGraphicsRootSignature(p.ngPtr->gtaoRootSig);
                cl->SetGraphicsRoot32BitConstants(0u, sizeof(WaveCGtaoConstants) / 4u, &p.cb, 0u);
                cl->SetGraphicsRootDescriptorTable(1u, p.srv0);
                ++p.lsPtr->rootDescTableCalls;
                cl->RSSetViewports(1u, &p.vp);
                cl->RSSetScissorRects(1u, &p.scissor);
                cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                cl->SetPipelineState(p.ngPtr->gtaoHorizonPso);
                ++p.lsPtr->psoSwitchCount;
                cl->OMSetRenderTargets(1u, &p.rawRtv, FALSE, nullptr);
                cl->DrawInstanced(3u, 1u, 0u, 0u);
                ++p.lsPtr->drawInstancedCount;
            };

            auto execBlur = [](void* raw, ID3D12GraphicsCommandList* cl) {
                auto& p = *static_cast<GtaoRgPayload*>(raw);
                p.ngPtr->directTransientPool.transitionSlot(
                    cl, RgTransientSlot::GtaoRaw, RgResourceAccess::ShaderReadPS,
                    RgQueueKind::Direct, p.ebActive,
                    &p.lsPtr->resourceBarrierCalls, &p.lsPtr->resourceTransitionsCount);
                p.ngPtr->directTransientPool.activateForPass(
                    cl, RgTransientSlot::GtaoOcclusion, RgResourceAccess::RenderTarget,
                    RgQueueKind::Direct, p.ebActive,
                    &p.lsPtr->resourceBarrierCalls, &p.lsPtr->resourceTransitionsCount);
                cl->SetPipelineState(p.ngPtr->gtaoBlurPso);
                ++p.lsPtr->psoSwitchCount;
                cl->OMSetRenderTargets(1u, &p.occRtv, FALSE, nullptr);
                cl->SetGraphicsRootDescriptorTable(2u, p.srv2);
                ++p.lsPtr->rootDescTableCalls;
                cl->DrawInstanced(3u, 1u, 0u, 0u);
                ++p.lsPtr->drawInstancedCount;
            };

            auto execFinalize = [](void* raw, ID3D12GraphicsCommandList* cl) {
                auto& p = *static_cast<GtaoRgPayload*>(raw);
                p.ngPtr->directTransientPool.transitionSlot(
                    cl, RgTransientSlot::GtaoRaw, RgResourceAccess::Common,
                    RgQueueKind::Direct, p.ebActive,
                    &p.lsPtr->resourceBarrierCalls, &p.lsPtr->resourceTransitionsCount);
                p.ngPtr->directTransientPool.transitionSlot(
                    cl, RgTransientSlot::GtaoOcclusion, RgResourceAccess::ShaderReadPS,
                    RgQueueKind::Direct, p.ebActive,
                    &p.lsPtr->resourceBarrierCalls, &p.lsPtr->resourceTransitionsCount);
            };

            const RgPassAccess readDepthAcc[1] = {{rDepth, RgResourceAccess::ShaderReadPS}};
            const RgPassAccess finDepthAcc[1] = {{rDepth, RgResourceAccess::DepthWrite}};
            const std::uint32_t pHorizon = sGtaoRg.addPass(
                "Main_WaveCGtaoHorizon", RgQueueKind::Direct, readDepthAcc, 1u, execHorizon, &payload);
            const std::uint32_t pBlur = sGtaoRg.addPass(
                "Main_WaveCGtaoBlur", RgQueueKind::Direct, readDepthAcc, 1u, execBlur, &payload);
            const std::uint32_t pFin = sGtaoRg.addPass(
                "Main_WaveCGtaoFinalize", RgQueueKind::Direct, finDepthAcc, 1u, execFinalize, &payload);
            sGtaoRg.addDependency(pHorizon, pBlur);
            sGtaoRg.addDependency(pBlur, pFin);
            if (sGtaoRg.compile(false))
            {
                sGtaoRg.execute(
                    recList, false,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgGtaoExec.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(3u, std::memory_order_relaxed);
            }
        }
        else
        {
            D3D12_RESOURCE_BARRIER depthInBar = {};
            depthInBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            depthInBar.Transition.pResource = st.directPresentDepthD3D12;
            depthInBar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            depthInBar.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            depthInBar.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            recList->ResourceBarrier(1u, &depthInBar);
            ++ls.resourceBarrierCalls;
            ++ls.resourceTransitionsCount;
            ng.directTransientPool.activateForPass(
                recList,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoRaw,
                firedodo_d3d12_render_graph::RgResourceAccess::RenderTarget,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &ls.resourceBarrierCalls,
                &ls.resourceTransitionsCount);

            recList->SetGraphicsRootSignature(ng.gtaoRootSig);
            recList->SetGraphicsRoot32BitConstants(0u, sizeof(WaveCGtaoConstants) / 4u, &gtaoCb, 0u);
            recList->SetGraphicsRootDescriptorTable(1u, gtaoGpuSrv(0u));
            ++ls.rootDescTableCalls;
            recList->RSSetViewports(1u, &vpDesc);
            recList->RSSetScissorRects(1u, &fullScissor);
            recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            recList->SetPipelineState(ng.gtaoHorizonPso);
            ++ls.psoSwitchCount;
            recList->OMSetRenderTargets(1u, &rawRtv, FALSE, nullptr);
            recList->DrawInstanced(3u, 1u, 0u, 0u);
            ++ls.drawInstancedCount;

            ng.directTransientPool.transitionSlot(
                recList,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoRaw,
                firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadPS,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &ls.resourceBarrierCalls,
                &ls.resourceTransitionsCount);
            ng.directTransientPool.activateForPass(
                recList,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoOcclusion,
                firedodo_d3d12_render_graph::RgResourceAccess::RenderTarget,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &ls.resourceBarrierCalls,
                &ls.resourceTransitionsCount);

            recList->SetPipelineState(ng.gtaoBlurPso);
            ++ls.psoSwitchCount;
            recList->OMSetRenderTargets(1u, &occRtv, FALSE, nullptr);
            recList->SetGraphicsRootDescriptorTable(2u, gtaoGpuSrv(2u));
            ++ls.rootDescTableCalls;
            recList->DrawInstanced(3u, 1u, 0u, 0u);
            ++ls.drawInstancedCount;

            D3D12_RESOURCE_BARRIER depthOutBar = {};
            depthOutBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            depthOutBar.Transition.pResource = st.directPresentDepthD3D12;
            depthOutBar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            depthOutBar.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            depthOutBar.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            recList->ResourceBarrier(1u, &depthOutBar);
            ++ls.resourceBarrierCalls;
            ++ls.resourceTransitionsCount;
            ng.directTransientPool.transitionSlot(
                recList,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoRaw,
                firedodo_d3d12_render_graph::RgResourceAccess::Common,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &ls.resourceBarrierCalls,
                &ls.resourceTransitionsCount);
            ng.directTransientPool.transitionSlot(
                recList,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoOcclusion,
                firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadPS,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &ls.resourceBarrierCalls,
                &ls.resourceTransitionsCount);
        }
        ng.gtaoOcclusionInCommon = false;

        ls.gtaoExecuted = 1u;
        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 10u);
            noteDirectNativeTimestampMask(st, slot, 1u << 10u);
        }
    }

    void recordDirectNativeScreenShadowMaskLocked(
        const DirectNativeScreenShadowContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        if (!ctx.screenShadowPassReadyThisFrame ||
            !st.directPresentDepthD3D12 ||
            !st.directPresentShadowDepthD3D12 ||
            !ng.directPresentThinGBufferD3D12 ||
            !ng.directPresentVelocityD3D12 ||
            !ng.screenShadowMaskTex ||
            !ng.screenShadowRootSig ||
            !ng.screenShadowPso ||
            !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u ||
            ctx.renderW == 0u || ctx.renderH == 0u)
        {
            return;
        }

        D3D12ScopedPixEvent pixSsShadow(recList, L"Pass_ScreenSpaceSunShadowMask");

        D3D12_RESOURCE_BARRIER preBars[5] = {};
        UINT barCount = 3u;
        preBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        preBars[0].Transition = {
            st.directPresentDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
        preBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        preBars[1].Transition = {
            st.directPresentShadowDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
        preBars[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        preBars[2].Transition = {
            ng.screenShadowMaskTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
        if (ctx.prevDxrShadowTex != nullptr)
        {
            preBars[barCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preBars[barCount].Transition = {
                ctx.prevDxrShadowTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
            ++barCount;
        }
        if (ctx.curLinDepthTex != nullptr)
        {
            preBars[barCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preBars[barCount].Transition = {
                ctx.curLinDepthTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
            ++barCount;
        }
        recList->ResourceBarrier(barCount, preBars);
        ++ls.resourceBarrierCalls;
        ls.resourceTransitionsCount += barCount;

        struct ScreenShadowRootConsts8
        {
            U32 width;
            U32 height;
            U32 reverseZ;
            U32 flags;
            float shadowDim;
            float motionScaleX;
            float motionScaleY;
            U32 frameIndex;
        };
        static_assert(sizeof(ScreenShadowRootConsts8) == 32u, "ScreenShadowRootConsts8 must be 8 DWORDs");
        const U32 ssFlags =
            1u |
            (ctx.rtxReplaceShadowsActive ? 2u : 0u) |
            (ctx.prevDxrShadowTex != nullptr ? 4u : 0u) |
            (ctx.allowPcss ? 8u : 0u) |
            (ctx.prevLinDepthValid ? 16u : 0u) |
            (ctx.curLinDepthTex != nullptr ? 32u : 0u) |
            (ctx.isCurrentFrameDxr ? 64u : 0u);
        const ScreenShadowRootConsts8 rootConsts = {
            ctx.renderW,
            ctx.renderH,
            ctx.reverseMainDepthPrepass ? 1u : 0u,
            ssFlags,
            static_cast<float>(std::max<U32>(256u, ctx.activeShadowDim)),
            ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, ctx.renderW)),
            ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, ctx.renderH)),
            static_cast<U32>(ctx.pktFrameIndex & 0xFFFFu)};

        const D3D12_GPU_DESCRIPTOR_HANDLE tableGpu = unifiedSvGpuHandle(
            st.directPresentSrvHeap,
            st.directPresentSrvDescriptorSize,
            ctx.slot,
            kUnifiedPostPassesBase + kUnifiedScreenShadowOffset,
            0u);
        recList->SetComputeRootSignature(ng.screenShadowRootSig);
        recList->SetPipelineState(ng.screenShadowPso);
        ++ls.psoSwitchCount;
        recList->SetComputeRoot32BitConstants(0u, 8u, &rootConsts, 0u);
        recList->SetComputeRootDescriptorTable(1u, tableGpu);
        ++ls.rootDescTableCalls;
        recList->Dispatch((ctx.renderW + 7u) / 8u, (ctx.renderH + 7u) / 8u, 1u);

        D3D12_RESOURCE_BARRIER postBars[5] = {};
        for (UINT bi = 0u; bi < barCount; ++bi)
        {
            postBars[bi] = preBars[bi];
            postBars[bi].Transition.StateBefore = preBars[bi].Transition.StateAfter;
            postBars[bi].Transition.StateAfter = preBars[bi].Transition.StateBefore;
        }
        recList->ResourceBarrier(barCount, postBars);
        ++ls.resourceBarrierCalls;
        ls.resourceTransitionsCount += barCount;

        if (ctx.curLinDepthTex != nullptr)
        {
            ng.screenShadowLinDepthPingPongIdx ^= 1u;
            ng.screenShadowLinDepthValid = true;
        }

        ng.r85ScreenShadowActiveLastFrame.store(1u, std::memory_order_relaxed);
        ng.r85ScreenShadowDxrFusedLastFrame.store(
            ctx.prevDxrShadowTex != nullptr ? 1u : 0u, std::memory_order_relaxed);
    }

    void recordDirectNativeHiZOrFallbackLocked(
        const DirectNativeHiZContext& ctx,
        const DirectNativeGtaoContext& gtaoCtx,
        const DirectNativeScreenShadowContext& screenShadowCtx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        bool runScreenShadowMask) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        const std::array<float, 16>& rasterViewProj = ctx.rasterViewProj;
        const U32 slot = ctx.slot;
        const U32 renderW = ctx.renderW;
        const U32 renderH = ctx.renderH;
        const std::size_t pureOpaqueDrawCount = ctx.pureOpaqueDrawCount;
        const bool hiZPredicationReady = ctx.hiZPredicationReady;
        const bool reverseMainDepthPrepass = ctx.reverseMainDepthPrepass;

        constexpr D3D12_RESOURCE_STATES kReadBoth =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        if (hiZPredicationReady)
        {
            D3D12ScopedPixEvent pixHiZ(recList, L"Pass_HiZPyramidAndCullCompute");
            D3D12_RESOURCE_BARRIER preToHiZ[6] = {};
            preToHiZ[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preToHiZ[0].Transition.pResource = ng.directPresentVelocityD3D12;
            preToHiZ[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preToHiZ[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            preToHiZ[0].Transition.StateAfter = kReadBoth;

            preToHiZ[1] = preToHiZ[0];
            preToHiZ[1].Transition.pResource = ng.directPresentThinGBufferD3D12;

            preToHiZ[2] = preToHiZ[0];
            preToHiZ[2].Transition.pResource = st.directPresentDepthD3D12;
            preToHiZ[2].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            preToHiZ[2].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

            preToHiZ[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preToHiZ[3].Transition.pResource = ng.directPresentHiZPyramidD3D12;
            preToHiZ[3].Transition.Subresource = 0u;
            preToHiZ[3].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            preToHiZ[3].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

            preToHiZ[4].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preToHiZ[4].Transition.pResource = ng.directPresentHiZPredicationDefault;
            preToHiZ[4].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preToHiZ[4].Transition.StateBefore = masterSrvCacheState().nextGenPredicationInPredState
                ? D3D12_RESOURCE_STATE_PREDICATION
                : D3D12_RESOURCE_STATE_COMMON;
            preToHiZ[4].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

            UINT preToHiZCount = 5u;
            if (ng.directPresentPrimaryAlbedoD3D12)
            {
                preToHiZ[5] = preToHiZ[0];
                preToHiZ[5].Transition.pResource = ng.directPresentPrimaryAlbedoD3D12;
                preToHiZ[5].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                preToHiZCount = 6u;
            }

            recList->ResourceBarrier(preToHiZCount, preToHiZ);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += preToHiZCount;

            recList->SetComputeRootSignature(ng.hiZCsRootSig);

            recList->SetComputeRootDescriptorTable(2u, nextGenSvGpuHandle(ng, slot, 5u));
            ++ls.rootDescTableCalls;

            recList->SetPipelineState(ng.hiZMip0CsPso);
            ++ls.psoSwitchCount;
            const U32 mip0Consts[8] = {
                renderW, renderH, renderW, renderH, reverseMainDepthPrepass ? 1u : 0u, 0u, 0u, 0u};
            recList->SetComputeRoot32BitConstants(0u, 8u, mip0Consts, 0u);
            recList->SetComputeRootDescriptorTable(1u, nextGenSvGpuHandle(ng, slot, 5u));
            recList->SetComputeRootDescriptorTable(3u, nextGenSvGpuHandle(ng, slot, 23u));
            ls.rootDescTableCalls += 2u;
            recList->Dispatch((renderW + 7u) / 8u, (renderH + 7u) / 8u, 1u);

            if (ng.hiZMipCount > 1u)
            {
                recList->SetPipelineState(ng.hiZDownCsPso);
                ++ls.psoSwitchCount;
                U32 srcW = renderW;
                U32 srcH = renderH;
                for (U32 m = 1u; m < ng.hiZMipCount; ++m)
                {
                    const U32 dstW = std::max<U32>(1u, srcW >> 1u);
                    const U32 dstH = std::max<U32>(1u, srcH >> 1u);

                    D3D12_RESOURCE_BARRIER mipStep[2] = {};
                    mipStep[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    mipStep[0].Transition.pResource = ng.directPresentHiZPyramidD3D12;
                    mipStep[0].Transition.Subresource = m - 1u;
                    mipStep[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    mipStep[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

                    mipStep[1] = mipStep[0];
                    mipStep[1].Transition.Subresource = m;
                    mipStep[1].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    mipStep[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    recList->ResourceBarrier(2u, mipStep);
                    ++ls.resourceBarrierCalls;
                    ls.resourceTransitionsCount += 2u;

                    const U32 downConsts[8] = {
                        srcW, srcH, dstW, dstH, reverseMainDepthPrepass ? 1u : 0u, 0u, 0u, 0u};
                    recList->SetComputeRoot32BitConstants(0u, 8u, downConsts, 0u);
                    recList->SetComputeRootDescriptorTable(1u, nextGenSvGpuHandle(ng, slot, 9u + m - 1u));
                    recList->SetComputeRootDescriptorTable(3u, nextGenSvGpuHandle(ng, slot, 23u + m));
                    ls.rootDescTableCalls += 2u;
                    recList->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);

                    srcW = dstW;
                    srcH = dstH;
                }
            }

            D3D12_RESOURCE_BARRIER lastMipToSrv = {};
            lastMipToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            lastMipToSrv.Transition.pResource = ng.directPresentHiZPyramidD3D12;
            lastMipToSrv.Transition.Subresource = ng.hiZMipCount - 1u;
            lastMipToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            lastMipToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            recList->ResourceBarrier(1u, &lastMipToSrv);
            ++ls.resourceBarrierCalls;
            ++ls.resourceTransitionsCount;

            recList->SetPipelineState(ng.hiZCullCsPso);
            ++ls.psoSwitchCount;
            struct HiZCullConsts24
            {
                float vp[16];
                U32 mip0W;
                U32 mip0H;
                U32 mipCount;
                U32 drawCount;
                U32 reverseZ;
                float nearZ;
                U32 pad0;
                U32 pad1;
            };
            static_assert(sizeof(HiZCullConsts24) == 96u, "HiZCullConsts24 must be 24 DWORDs");
            HiZCullConsts24 cullConsts = {};
            std::memcpy(cullConsts.vp, rasterViewProj.data(), sizeof(cullConsts.vp));
            cullConsts.mip0W = renderW;
            cullConsts.mip0H = renderH;
            cullConsts.mipCount = ng.hiZMipCount;
            cullConsts.drawCount = static_cast<U32>(pureOpaqueDrawCount);
            cullConsts.reverseZ = reverseMainDepthPrepass ? 1u : 0u;
            cullConsts.nearZ = 0.05f;
            recList->SetComputeRoot32BitConstants(0u, 24u, &cullConsts, 0u);
            recList->SetComputeRootDescriptorTable(1u, nextGenSvGpuHandle(ng, slot, 7u));
            recList->SetComputeRootDescriptorTable(2u, nextGenSvGpuHandle(ng, slot, 6u));
            recList->SetComputeRootDescriptorTable(3u, nextGenSvGpuHandle(ng, slot, 8u));
            ls.rootDescTableCalls += 3u;
            recList->Dispatch(static_cast<UINT>((pureOpaqueDrawCount + 63u) / 64u), 1u, 1u);

            D3D12_RESOURCE_BARRIER hiZToMain[2] = {};
            hiZToMain[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            hiZToMain[0].Transition.pResource = st.directPresentDepthD3D12;
            hiZToMain[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            hiZToMain[0].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            hiZToMain[0].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;

            hiZToMain[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            hiZToMain[1].Transition.pResource = ng.directPresentHiZPredicationDefault;
            hiZToMain[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            hiZToMain[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            hiZToMain[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PREDICATION;
            recList->ResourceBarrier(2u, hiZToMain);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += 2u;
        }
        else
        {
            if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
            {
                using namespace firedodo_d3d12_render_graph;
                static thread_local FiredodoRenderGraph sHiZFallbackRg{};
                sHiZFallbackRg.reset();

                RgResourceDesc velDesc{};
                velDesc.name = "PrepassVelocityFallback";
                velDesc.resource = ng.directPresentVelocityD3D12;
                velDesc.initialAccess = RgResourceAccess::RenderTarget;
                velDesc.finalAccess = RgResourceAccess::ShaderReadAll;
                velDesc.isPersistentHistory = true;
                velDesc.isAliasEligible = false;
                const std::uint32_t rVel = sHiZFallbackRg.declareResource(velDesc);

                RgResourceDesc thinDesc{};
                thinDesc.name = "PrepassThinGBufFallback";
                thinDesc.resource = ng.directPresentThinGBufferD3D12;
                thinDesc.initialAccess = RgResourceAccess::RenderTarget;
                thinDesc.finalAccess = RgResourceAccess::ShaderReadAll;
                thinDesc.isPersistentHistory = true;
                thinDesc.isAliasEligible = false;
                const std::uint32_t rThin = sHiZFallbackRg.declareResource(thinDesc);

                RgPassAccess srvAcc[3] = {
                    {rVel, RgResourceAccess::ShaderReadAll},
                    {rThin, RgResourceAccess::ShaderReadAll},
                    {}};
                std::uint32_t srvAccCount = 2u;
                if (ng.directPresentPrimaryAlbedoD3D12)
                {
                    RgResourceDesc albDesc{};
                    albDesc.name = "PrepassPrimaryAlbedoFallback";
                    albDesc.resource = ng.directPresentPrimaryAlbedoD3D12;
                    albDesc.initialAccess = RgResourceAccess::RenderTarget;
                    albDesc.finalAccess = RgResourceAccess::ShaderReadNonPS;
                    albDesc.isPersistentHistory = true;
                    albDesc.isAliasEligible = false;
                    const std::uint32_t rAlb = sHiZFallbackRg.declareResource(albDesc);
                    srvAcc[2] = {rAlb, RgResourceAccess::ShaderReadNonPS};
                    srvAccCount = 3u;
                }
                (void)sHiZFallbackRg.addPass(
                    "Main_HiZPrepassToSrvFallback", RgQueueKind::Direct, srvAcc, srvAccCount, nullptr, nullptr);
                if (sHiZFallbackRg.compile(false))
                {
                    sHiZFallbackRg.execute(
                        recList, false,
                        &ls.resourceBarrierCalls,
                        &ls.resourceTransitionsCount);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgHiZFallbackExec.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(1u, std::memory_order_relaxed);
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER preToSrv[3] = {};
                preToSrv[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preToSrv[0].Transition.pResource = ng.directPresentVelocityD3D12;
                preToSrv[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preToSrv[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                preToSrv[0].Transition.StateAfter = kReadBoth;

                preToSrv[1] = preToSrv[0];
                preToSrv[1].Transition.pResource = ng.directPresentThinGBufferD3D12;
                UINT preToSrvCount = 2u;
                if (ng.directPresentPrimaryAlbedoD3D12)
                {
                    preToSrv[2] = preToSrv[0];
                    preToSrv[2].Transition.pResource = ng.directPresentPrimaryAlbedoD3D12;
                    preToSrv[2].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    preToSrvCount = 3u;
                }
                recList->ResourceBarrier(preToSrvCount, preToSrv);
                ++ls.resourceBarrierCalls;
                ls.resourceTransitionsCount += preToSrvCount;
            }
        }
        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 9u);
            noteDirectNativeTimestampMask(st, slot, 1u << 9u);
        }
        recordDirectNativeWaveCGtaoLocked(gtaoCtx, recList, ls);
        if (runScreenShadowMask)
        {
            recordDirectNativeScreenShadowMaskLocked(screenShadowCtx, recList, ls);
        }
    }
} // namespace firedodo_d3d12_cutover
