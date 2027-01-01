// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_water_prep.cpp
 * @brief Pre-alpha HDR snapshot, Wave B water prepass/exclusion mask, and opaque shore depth copy (M3c).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_pass_water_prep_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"

#include <utility>

namespace firedodo_d3d12_cutover
{
    void recordDirectNativePreAlphaHdrSnapshotLocked(
        const DirectNativePreAlphaHdrSnapshotContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        std::atomic<bool>& preAlphaHdrSnapshotRecorded = ctx.preAlphaHdrSnapshotRecorded;
        const D3D12_CPU_DESCRIPTOR_HANDLE worldRtv = ctx.worldRtv;
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv = ctx.dsv;
        const bool wantDlssReactiveMask = ctx.wantDlssReactiveMask;
        const bool hasSortedAlphaForReactive = ctx.hasSortedAlphaForReactive;

        if (!wantDlssReactiveMask ||
            !hasSortedAlphaForReactive ||
            !st.directPresentWorldHdrD3D12 ||
            !ng.directPresentPreAlphaHdrD3D12)
        {
            return;
        }
        D3D12ScopedPixEvent pixSnap(recList, L"Pass_SnapshotPreAlphaHdr");
        auto runSnapCopy = [&](ID3D12GraphicsCommandList* cl) noexcept {
            cl->CopyResource(ng.directPresentPreAlphaHdrD3D12, st.directPresentWorldHdrD3D12);
        };
        if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
        {
            using namespace firedodo_d3d12_render_graph;
            static thread_local FiredodoRenderGraph sPreAlphaSnapRg{};
            sPreAlphaSnapRg.reset();

            RgResourceDesc hdrDesc{};
            hdrDesc.name = "PreAlphaSnapWorldHdr";
            hdrDesc.resource = st.directPresentWorldHdrD3D12;
            hdrDesc.initialAccess = RgResourceAccess::RenderTarget;
            hdrDesc.finalAccess = RgResourceAccess::RenderTarget;
            hdrDesc.isPersistentHistory = true;
            hdrDesc.isAliasEligible = false;
            const std::uint32_t rHdr = sPreAlphaSnapRg.declareResource(hdrDesc);

            RgResourceDesc snapDesc{};
            snapDesc.name = "PreAlphaSnapDst";
            snapDesc.resource = ng.directPresentPreAlphaHdrD3D12;
            snapDesc.initialAccess = RgResourceAccess::ShaderReadNonPS;
            snapDesc.finalAccess = RgResourceAccess::ShaderReadNonPS;
            snapDesc.isPersistentHistory = true;
            snapDesc.isAliasEligible = false;
            const std::uint32_t rSnap = sPreAlphaSnapRg.declareResource(snapDesc);

            const RgPassAccess copyAcc[2] = {
                {rHdr, RgResourceAccess::CopySrc},
                {rSnap, RgResourceAccess::CopyDst}};
            const RgPassAccess finAcc[2] = {
                {rHdr, RgResourceAccess::RenderTarget},
                {rSnap, RgResourceAccess::ShaderReadNonPS}};
            auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runSnapCopy)>(raw))(cl);
            };
            const std::uint32_t pCopy = sPreAlphaSnapRg.addPass(
                "Main_SnapshotPreAlphaHdr", RgQueueKind::Direct, copyAcc, 2u, tramp, &runSnapCopy);
            const std::uint32_t pFin = sPreAlphaSnapRg.addPass(
                "Main_SnapshotPreAlphaHdrFinalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
            sPreAlphaSnapRg.addDependency(pCopy, pFin);
            if (sPreAlphaSnapRg.compile(false))
            {
                sPreAlphaSnapRg.execute(
                    recList, false,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgAlphaWaterExec.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
            }
        }
        else
        {
            D3D12_RESOURCE_BARRIER preSnapBars[2] = {};
            preSnapBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preSnapBars[0].Transition.pResource = st.directPresentWorldHdrD3D12;
            preSnapBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preSnapBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            preSnapBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

            preSnapBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preSnapBars[1].Transition.pResource = ng.directPresentPreAlphaHdrD3D12;
            preSnapBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preSnapBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            preSnapBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
            recList->ResourceBarrier(2u, preSnapBars);

            runSnapCopy(recList);

            D3D12_RESOURCE_BARRIER postSnapBars[2] = {};
            postSnapBars[0] = preSnapBars[0];
            postSnapBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            postSnapBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

            postSnapBars[1] = preSnapBars[1];
            postSnapBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            postSnapBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            recList->ResourceBarrier(2u, postSnapBars);

            ls.resourceBarrierCalls += 2u;
            ls.resourceTransitionsCount += 4u;
        }

        recList->OMSetRenderTargets(1u, &worldRtv, FALSE, &dsv);
        preAlphaHdrSnapshotRecorded.store(true, std::memory_order_relaxed);
    }

    void recordDirectNativeWaterPreAlphaAndExclusionLocked(
        const DirectNativeWaterPreAlphaContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        D3D12_CPU_DESCRIPTOR_HANDLE& outReadOnlyDsv) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        std::atomic<bool>& waterExclInCommon = ctx.waterExclInCommon;
        const D3D12_VIEWPORT& vpDesc = ctx.vpDesc;
        const D3D12_RECT& fullScissor = ctx.fullScissor;
        const std::array<float, 16>& rasterViewProj = ctx.rasterViewProj;
        const D3D12_VERTEX_BUFFER_VIEW& dedicatedWaterExclVbv = ctx.dedicatedWaterExclVbv;
        const D3D12_INDEX_BUFFER_VIEW& dedicatedWaterExclIbv = ctx.dedicatedWaterExclIbv;
        const D3D12_VERTEX_BUFFER_VIEW& gpuSkinnedVbv = ctx.gpuSkinnedVbv;
        const D3D12_INDEX_BUFFER_VIEW& gpuRiggedIbv = ctx.gpuRiggedIbv;
        const D3D12_VERTEX_BUFFER_VIEW& staticVbv = ctx.staticVbv;
        const D3D12_INDEX_BUFFER_VIEW& staticIbv = ctx.staticIbv;
        const D3D12_VERTEX_BUFFER_VIEW& dynamicVbv = ctx.dynamicVbv;
        const D3D12_INDEX_BUFFER_VIEW& dynamicIbv = ctx.dynamicIbv;
        const std::vector<D3D12NativeMeshDrawItem>& pktWaterExclDraws = ctx.pktWaterExclDraws;
        const std::vector<D3D12NativeMeshDrawItem>& activeDrawsRef = ctx.activeDrawsRef;
        const std::size_t activeDrawsTotalCount = ctx.activeDrawsTotalCount;
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv = ctx.dsv;
        const bool ebActiveThisFrame = ctx.ebActiveThisFrame;
        const bool needWaterExclusionMaskPass = ctx.needWaterExclusionMaskPass;
        const bool hasWaterExclDrawsThisFrame = ctx.hasWaterExclDrawsThisFrame;
        const bool dedicatedWaterExclBuffersReady = ctx.dedicatedWaterExclBuffersReady;
        const bool gpuSkinnedBuffersReady = ctx.gpuSkinnedBuffersReady;
        const bool staticBuffersReady = ctx.staticBuffersReady;
        const bool dynamicBuffersReady = ctx.dynamicBuffersReady;

        outReadOnlyDsv = dsv;
        outReadOnlyDsv.ptr += static_cast<SIZE_T>(6u) * st.directPresentDsvDescriptorSize;

        D3D12ScopedPixEvent pixWaterPre(recList, L"Pass_WaterPreAlphaAndExclusion");
        auto runWaterPreCopy = [&](ID3D12GraphicsCommandList* cl) noexcept {
            if (needWaterExclusionMaskPass)
            {
                ng.directTransientPool.activateForPass(
                    cl,
                    firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion,
                    firedodo_d3d12_render_graph::RgResourceAccess::RenderTarget,
                    firedodo_d3d12_render_graph::RgQueueKind::Direct,
                    ebActiveThisFrame,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                waterExclInCommon.store(false, std::memory_order_relaxed);
            }
            cl->CopyResource(ng.waterPreAlphaHdrD3D12, st.directPresentWorldHdrD3D12);
            ++ls.waterPreAlphaCopies;
        };
        if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
        {
            using namespace firedodo_d3d12_render_graph;
            static thread_local FiredodoRenderGraph sWaterPreRg{};
            sWaterPreRg.reset();

            RgResourceDesc hdrDesc{};
            hdrDesc.name = "WaterPreWorldHdr";
            hdrDesc.resource = st.directPresentWorldHdrD3D12;
            hdrDesc.initialAccess = RgResourceAccess::RenderTarget;
            hdrDesc.finalAccess = RgResourceAccess::RenderTarget;
            hdrDesc.isPersistentHistory = true;
            hdrDesc.isAliasEligible = false;
            const std::uint32_t rHdr = sWaterPreRg.declareResource(hdrDesc);

            RgResourceDesc watDesc{};
            watDesc.name = "WaterPreAlphaHdrDst";
            watDesc.resource = ng.waterPreAlphaHdrD3D12;
            watDesc.initialAccess = RgResourceAccess::ShaderReadPS;
            watDesc.finalAccess = RgResourceAccess::ShaderReadPS;
            watDesc.isPersistentHistory = true;
            watDesc.isAliasEligible = false;
            const std::uint32_t rWat = sWaterPreRg.declareResource(watDesc);

            RgResourceDesc depthDesc{};
            depthDesc.name = "WaterPreWorldDepth";
            depthDesc.resource = st.directPresentDepthD3D12;
            depthDesc.initialAccess = RgResourceAccess::DepthWrite;
            depthDesc.finalAccess = RgResourceAccess::DepthRead;
            depthDesc.isPersistentHistory = true;
            depthDesc.isAliasEligible = false;
            const std::uint32_t rDepth = sWaterPreRg.declareResource(depthDesc);

            const RgPassAccess copyAcc[3] = {
                {rHdr, RgResourceAccess::CopySrc},
                {rWat, RgResourceAccess::CopyDst},
                {rDepth, RgResourceAccess::DepthRead}};
            const RgPassAccess finAcc[2] = {
                {rHdr, RgResourceAccess::RenderTarget},
                {rWat, RgResourceAccess::ShaderReadPS}};
            auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runWaterPreCopy)>(raw))(cl);
            };
            const std::uint32_t pCopy = sWaterPreRg.addPass(
                "Main_WaterPreAlphaCopy", RgQueueKind::Direct, copyAcc, 3u, tramp, &runWaterPreCopy);
            const std::uint32_t pFin = sWaterPreRg.addPass(
                "Main_WaterPreAlphaCopyFinalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
            sWaterPreRg.addDependency(pCopy, pFin);
            if (sWaterPreRg.compile(false))
            {
                sWaterPreRg.execute(
                    recList, false,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgAlphaWaterExec.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
            }
        }
        else
        {
            D3D12_RESOURCE_BARRIER preBars[3] = {};
            U32 numPreBars = 0u;

            preBars[numPreBars].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preBars[numPreBars].Transition.pResource = st.directPresentWorldHdrD3D12;
            preBars[numPreBars].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preBars[numPreBars].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            preBars[numPreBars].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            ++numPreBars;

            preBars[numPreBars].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preBars[numPreBars].Transition.pResource = ng.waterPreAlphaHdrD3D12;
            preBars[numPreBars].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preBars[numPreBars].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            preBars[numPreBars].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
            ++numPreBars;

            preBars[numPreBars].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preBars[numPreBars].Transition.pResource = st.directPresentDepthD3D12;
            preBars[numPreBars].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preBars[numPreBars].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            preBars[numPreBars].Transition.StateAfter =
                D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            ++numPreBars;

            recList->ResourceBarrier(numPreBars, preBars);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += numPreBars;

            runWaterPreCopy(recList);

            D3D12_RESOURCE_BARRIER postCopyBars[2] = {};
            postCopyBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postCopyBars[0].Transition.pResource = st.directPresentWorldHdrD3D12;
            postCopyBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            postCopyBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            postCopyBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

            postCopyBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postCopyBars[1].Transition.pResource = ng.waterPreAlphaHdrD3D12;
            postCopyBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            postCopyBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            postCopyBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            recList->ResourceBarrier(2u, postCopyBars);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += 2u;
        }

        if (needWaterExclusionMaskPass)
        {
            const D3D12_CPU_DESCRIPTOR_HANDLE exclRtv =
                ng.waterExclusionRtvHeap->GetCPUDescriptorHandleForHeapStart();
            static constexpr float kZeroExclClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            recList->ClearRenderTargetView(exclRtv, kZeroExclClear, 0u, nullptr);

            if (hasWaterExclDrawsThisFrame && ng.waterExclusionPso != nullptr)
            {
                D3D12ScopedPixEvent pixExcl(recList, L"Pass_WaterExclusionMask");
                recList->SetGraphicsRootSignature(st.directPresentRootSig);
                recList->SetPipelineState(ng.waterExclusionPso);
                ++ls.psoSwitchCount;
                recList->OMSetRenderTargets(1u, &exclRtv, FALSE, &outReadOnlyDsv);
                recList->RSSetViewports(1u, &vpDesc);
                recList->RSSetScissorRects(1u, &fullScissor);
                recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

                int curExclArena = -1;
                auto emitOneExclDraw = [&](const D3D12NativeMeshDrawItem& exclDraw, bool allowDedicatedArena) noexcept
                {
                    if (exclDraw.indexCount == 0u) return;
                    const bool isGpuSkinned = (exclDraw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                    int wantArena = 0;
                    if (allowDedicatedArena && dedicatedWaterExclBuffersReady &&
                        !exclDraw.useStaticArena && !isGpuSkinned)
                    {
                        wantArena = 3;
                    }
                    else if (isGpuSkinned)
                    {
                        wantArena = 2;
                    }
                    else if (exclDraw.useStaticArena)
                    {
                        wantArena = 1;
                    }
                    if (wantArena == 2 && !gpuSkinnedBuffersReady) return;
                    if (wantArena == 1 && !staticBuffersReady) return;
                    if (wantArena == 0 && !dynamicBuffersReady) return;

                    if (curExclArena != wantArena)
                    {
                        const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 3)
                            ? &dedicatedWaterExclVbv
                            : (wantArena == 2 ? &gpuSkinnedVbv : (wantArena == 1 ? &staticVbv : &dynamicVbv));
                        const D3D12_INDEX_BUFFER_VIEW* ibv = (wantArena == 3)
                            ? &dedicatedWaterExclIbv
                            : (wantArena == 2 ? &gpuRiggedIbv : (wantArena == 1 ? &staticIbv : &dynamicIbv));
                        recList->IASetVertexBuffers(0u, 1u, vbv);
                        recList->IASetIndexBuffer(ibv);
                        curExclArena = wantArena;
                    }
                    const auto exclMvp =
                        multiplyViewProjByAffineWorld4x4(rasterViewProj, exclDraw.worldMatrixCamRel);
                    recList->SetGraphicsRoot32BitConstants(0u, 16u, exclMvp.data(), 0u);
                    recList->DrawIndexedInstanced(
                        exclDraw.indexCount, 1u, exclDraw.firstIndex, exclDraw.baseVertex, 0u);
                    ++ls.drawIndexedCount;
                    ++ls.waterExclusionDraws;
                };

                for (const auto& exclDraw : pktWaterExclDraws)
                {
                    emitOneExclDraw(exclDraw, true);
                }
                for (std::size_t ei = 0u; ei < ctx.waterExclusionDrawIndicesCount; ++ei)
                {
                    const U32 di = ctx.waterExclusionDrawIndicesPtr[ei];
                    if (di < activeDrawsTotalCount)
                    {
                        emitOneExclDraw(activeDrawsRef[di], false);
                    }
                }
            }

            ng.directTransientPool.transitionSlot(
                recList,
                firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion,
                firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadPS,
                firedodo_d3d12_render_graph::RgQueueKind::Direct,
                ebActiveThisFrame,
                &ls.resourceBarrierCalls,
                &ls.resourceTransitionsCount);
        }
    }

    void recordDirectNativeCopyOpaqueShoreDepthLocked(
        const DirectNativeCopyShoreDepthContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = ctx.rtv;
        const D3D12_CPU_DESCRIPTOR_HANDLE worldRtv = ctx.worldRtv;
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv = ctx.dsv;
        const bool zeroGlStartupOrDisconnected = ctx.zeroGlStartupOrDisconnected;
        ID3D12Resource* const glassPreAlphaHdrTex =
            (!zeroGlStartupOrDisconnected && st.directPresentWorldHdrD3D12 != nullptr)
                ? ctx.glassPreAlphaHdrTex
                : nullptr;

        if (!st.waterOpaqueShoreDepthD3D12 || !st.directPresentDepthD3D12)
        {
            return;
        }
        D3D12ScopedPixEvent pixShoreCopy(recList, L"Pass_CopyOpaqueShoreDepth");
        auto runShoreCopy = [&](ID3D12GraphicsCommandList* cl) noexcept {
            cl->CopyResource(st.waterOpaqueShoreDepthD3D12, st.directPresentDepthD3D12);
            if (glassPreAlphaHdrTex != nullptr)
            {
                cl->CopyResource(glassPreAlphaHdrTex, st.directPresentWorldHdrD3D12);
                ++ls.waterPreAlphaCopies;
            }
        };
        if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
        {
            using namespace firedodo_d3d12_render_graph;
            static thread_local FiredodoRenderGraph sShoreCopyRg{};
            sShoreCopyRg.reset();

            RgResourceDesc depthDesc{};
            depthDesc.name = "ShoreCopyWorldDepth";
            depthDesc.resource = st.directPresentDepthD3D12;
            depthDesc.initialAccess = RgResourceAccess::DepthWrite;
            depthDesc.finalAccess = RgResourceAccess::DepthWrite;
            depthDesc.isPersistentHistory = true;
            depthDesc.isAliasEligible = false;
            const std::uint32_t rDepth = sShoreCopyRg.declareResource(depthDesc);

            RgResourceDesc shoreDesc{};
            shoreDesc.name = "WaterOpaqueShoreDepth";
            shoreDesc.resource = st.waterOpaqueShoreDepthD3D12;
            shoreDesc.initialAccess = RgResourceAccess::ShaderReadPS;
            shoreDesc.finalAccess = RgResourceAccess::ShaderReadPS;
            shoreDesc.isPersistentHistory = true;
            shoreDesc.isAliasEligible = false;
            const std::uint32_t rShore = sShoreCopyRg.declareResource(shoreDesc);

            RgPassAccess copyAcc[4] = {
                {rDepth, RgResourceAccess::CopySrc},
                {rShore, RgResourceAccess::CopyDst},
                {},
                {}};
            RgPassAccess finAcc[4] = {
                {rDepth, RgResourceAccess::DepthWrite},
                {rShore, RgResourceAccess::ShaderReadPS},
                {},
                {}};
            std::uint32_t accCount = 2u;
            if (glassPreAlphaHdrTex != nullptr)
            {
                RgResourceDesc hdrDesc{};
                hdrDesc.name = "GlassPreAlphaWorldHdr";
                hdrDesc.resource = st.directPresentWorldHdrD3D12;
                hdrDesc.initialAccess = RgResourceAccess::RenderTarget;
                hdrDesc.finalAccess = RgResourceAccess::RenderTarget;
                hdrDesc.isPersistentHistory = true;
                hdrDesc.isAliasEligible = false;
                const std::uint32_t rHdr = sShoreCopyRg.declareResource(hdrDesc);

                RgResourceDesc glassDstDesc{};
                glassDstDesc.name = "GlassPreAlphaHdrDst";
                glassDstDesc.resource = glassPreAlphaHdrTex;
                glassDstDesc.initialAccess = RgResourceAccess::ShaderReadPS;
                glassDstDesc.finalAccess = RgResourceAccess::ShaderReadPS;
                glassDstDesc.isPersistentHistory = true;
                glassDstDesc.isAliasEligible = false;
                const std::uint32_t rGlass = sShoreCopyRg.declareResource(glassDstDesc);

                copyAcc[2] = {rHdr, RgResourceAccess::CopySrc};
                copyAcc[3] = {rGlass, RgResourceAccess::CopyDst};
                finAcc[2] = {rHdr, RgResourceAccess::RenderTarget};
                finAcc[3] = {rGlass, RgResourceAccess::ShaderReadPS};
                accCount = 4u;
            }
            auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runShoreCopy)>(raw))(cl);
            };
            const std::uint32_t pCopy = sShoreCopyRg.addPass(
                "Main_CopyOpaqueShoreDepth", RgQueueKind::Direct, copyAcc, accCount, tramp, &runShoreCopy);
            const std::uint32_t pFin = sShoreCopyRg.addPass(
                "Main_CopyOpaqueShoreDepthFinalize", RgQueueKind::Direct, finAcc, accCount, nullptr, nullptr);
            sShoreCopyRg.addDependency(pCopy, pFin);
            if (sShoreCopyRg.compile(false))
            {
                sShoreCopyRg.execute(
                    recList, false,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgAlphaWaterExec.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
            }
        }
        else
        {
            D3D12_RESOURCE_BARRIER preShoreBars[4] = {};
            U32 barCount = 2u;
            preShoreBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preShoreBars[0].Transition.pResource = st.directPresentDepthD3D12;
            preShoreBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preShoreBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            preShoreBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

            preShoreBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preShoreBars[1].Transition.pResource = st.waterOpaqueShoreDepthD3D12;
            preShoreBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preShoreBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            preShoreBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
            if (glassPreAlphaHdrTex != nullptr)
            {
                preShoreBars[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preShoreBars[2].Transition.pResource = st.directPresentWorldHdrD3D12;
                preShoreBars[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preShoreBars[2].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                preShoreBars[2].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

                preShoreBars[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preShoreBars[3].Transition.pResource = glassPreAlphaHdrTex;
                preShoreBars[3].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preShoreBars[3].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                preShoreBars[3].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                barCount = 4u;
            }
            recList->ResourceBarrier(barCount, preShoreBars);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += barCount;

            runShoreCopy(recList);

            D3D12_RESOURCE_BARRIER postShoreBars[4] = {};
            postShoreBars[0] = preShoreBars[0];
            postShoreBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            postShoreBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;

            postShoreBars[1] = preShoreBars[1];
            postShoreBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            postShoreBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            if (glassPreAlphaHdrTex != nullptr)
            {
                postShoreBars[2] = preShoreBars[2];
                postShoreBars[2].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                postShoreBars[2].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

                postShoreBars[3] = preShoreBars[3];
                postShoreBars[3].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                postShoreBars[3].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            }
            recList->ResourceBarrier(barCount, postShoreBars);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += barCount;
        }

        recList->OMSetRenderTargets(
            1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &dsv);
        st.waterOpaqueShoreDepthValidThisFrame = true;
        ls.shoreDepthSaved = true;
    }

    void recordDirectNativeGlassBackdropLocked(
        const DirectNativeGlassBackdropContext& ctx,
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        ID3D12Resource* const picture = ctx.st.directPresentWorldHdrD3D12;
        if (!picture || !ctx.backdrop)
        {
            return;
        }
        D3D12ScopedPixEvent pixGlass(recList, L"Pass_GlassBackdropAfterWater");
        D3D12_RESOURCE_BARRIER bars[2] = {};
        for (D3D12_RESOURCE_BARRIER& bar : bars)
        {
            bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        }
        bars[0].Transition.pResource = picture;
        bars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        bars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        bars[1].Transition.pResource = ctx.backdrop;
        bars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        bars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        recList->ResourceBarrier(2u, bars);
        recList->CopyResource(ctx.backdrop, picture);
        for (D3D12_RESOURCE_BARRIER& bar : bars)
        {
            std::swap(bar.Transition.StateBefore, bar.Transition.StateAfter);
        }
        recList->ResourceBarrier(2u, bars);
        recList->OMSetRenderTargets(1u, &ctx.worldRtv, FALSE, &ctx.dsv);
        ++ls.waterPreAlphaCopies;
        ls.resourceBarrierCalls += 2u;
        ls.resourceTransitionsCount += 4u;
    }
} // namespace firedodo_d3d12_cutover
