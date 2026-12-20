// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_vrs_and_depth_resolve.cpp
 * @brief Native VRS build, MipFeedback clear, DLSS Reactive Mask, and World-Depth-to-UI DSV resolve passes (M3c).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_pass_vrs_and_depth_resolve_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_arenas_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"

namespace firedodo_d3d12_cutover
{
    void recordDirectNativeVrsBuildAndMipFeedbackClearLocked(
        DirectNativeVrsAndMipFeedbackContext& ctx) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        D3D12FramePerfStats& perf = ctx.perf;
        ID3D12GraphicsCommandList* const cmdList = ctx.cmdList;
        const U32 slot = ctx.slot;
        const U32 renderW = ctx.renderW;
        const U32 renderH = ctx.renderH;
        const U32 srvFrameDescriptorBase = ctx.srvFrameDescriptorBase;
        const U32 mainImpostorBillboardCount = ctx.mainImpostorBillboardCount;
        const U64 pktFrameIndex = ctx.pktFrameIndex;
        const bool wantNativeVrsThisFrame = ctx.wantNativeVrsThisFrame;
        const bool sceneBuffersReady = ctx.sceneBuffersReady;
        const bool hasValidPrevCamRelHistory = ctx.hasValidPrevCamRelHistory;
        const bool bindlessActiveThisFrame = ctx.bindlessActiveThisFrame;
        const bool zeroGlStartupOrDisconnected = ctx.zeroGlStartupOrDisconnected;
        const bool frameSnapshotFlag = ctx.frameSnapshotFlag;
        const bool frameCubeSnapshotFlag = ctx.frameCubeSnapshotFlag;
        bool& vrsReadyForOpaqueDraws = ctx.vrsReadyForOpaqueDraws;
        bool& mipFeedbackRecordedThisFrame = ctx.mipFeedbackRecordedThisFrame;

        if (!wantNativeVrsThisFrame)
        {
            ng.vrsPrevLumaValid = false;
        }
        else if ((sceneBuffersReady || mainImpostorBillboardCount > 0u) &&
                 ensureDirectNativeVrsTargetsLocked(st, renderW, renderH) &&
                 ng.vrsCsRootSig && ng.vrsBuildSriPso && st.directPresentSrvHeap &&
                 st.directPresentSrvDescriptorSize != 0u && ng.vrsShadingRateD3D12)
        {
            D3D12ScopedPixEvent pixVrsBuild(cmdList, L"Pass_NativeVrsBuildShadingRateImage");
            auto vrsCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedVrsOffset,
                    localIdx);
            };
            D3D12_SHADER_RESOURCE_VIEW_DESC nullHdrSrv = {};
            nullHdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            nullHdrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            nullHdrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullHdrSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(nullptr, &nullHdrSrv, vrsCpu(0u));

            D3D12_SHADER_RESOURCE_VIEW_DESC lumaSrv = {};
            lumaSrv.Format = DXGI_FORMAT_R8_UNORM;
            lumaSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            lumaSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            lumaSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(ng.vrsPrevLumaD3D12, &lumaSrv, vrsCpu(1u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC nullLumaUav = {};
            nullLumaUav.Format = DXGI_FORMAT_R8_UNORM;
            nullLumaUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &nullLumaUav, vrsCpu(2u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC sriUav = {};
            sriUav.Format = DXGI_FORMAT_R8_UINT;
            sriUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(ng.vrsShadingRateD3D12, nullptr, &sriUav, vrsCpu(3u));

            D3D12_RESOURCE_BARRIER sriToUav = {};
            sriToUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            sriToUav.Transition = {
                ng.vrsShadingRateD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
            cmdList->ResourceBarrier(1u, &sriToUav);

            cmdList->SetComputeRootSignature(ng.vrsCsRootSig);
            cmdList->SetPipelineState(ng.vrsBuildSriPso);
            const U32 vrsConsts[4] = {
                renderW, renderH, ng.vrsTileSize,
                (ng.vrsPrevLumaValid && hasValidPrevCamRelHistory) ? 1u : 0u};
            cmdList->SetComputeRoot32BitConstants(0u, 4u, vrsConsts, 0u);
            const D3D12_GPU_DESCRIPTOR_HANDLE vrsGpu = unifiedSvGpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                slot,
                kUnifiedPostPassesBase + kUnifiedVrsOffset,
                0u);
            cmdList->SetComputeRootDescriptorTable(1u, vrsGpu);
            cmdList->Dispatch((ng.vrsSriWidth + 7u) / 8u, (ng.vrsSriHeight + 7u) / 8u, 1u);

            D3D12_RESOURCE_BARRIER postBuild[2] = {};
            postBuild[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            postBuild[0].UAV.pResource = ng.vrsShadingRateD3D12;
            postBuild[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postBuild[1].Transition = {
                ng.vrsShadingRateD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE};
            cmdList->ResourceBarrier(2u, postBuild);
            vrsReadyForOpaqueDraws = true;
        }

        const bool wantMipFeedbackThisFrame =
            bindlessActiveThisFrame &&
            firedodoCoreGpuMipFeedbackEnabled() &&
            !zeroGlStartupOrDisconnected &&
            !frameSnapshotFlag &&
            !frameCubeSnapshotFlag &&
            ((pktFrameIndex & 3u) == 0u) &&
            st.directPresentDevice != nullptr &&
            st.directPresentSrvHeap != nullptr &&
            st.directPresentSrvDescriptorSize != 0u &&
            st.directPresentFrameCbvMapped[slot] != nullptr;
        if (wantMipFeedbackThisFrame &&
            ensureDirectNativeGpuMipFeedbackResourcesLocked(st, slot))
        {
            auto& ngFb = nextGenState();
            if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
            {
                using namespace firedodo_d3d12_render_graph;
                static thread_local FiredodoRenderGraph sMipFbRg{};
                sMipFbRg.reset();

                RgResourceDesc fbDesc{};
                fbDesc.name = "GpuMipFeedbackBuffer";
                fbDesc.kind = RgResourceKind::Buffer;
                fbDesc.resource = ngFb.mipFeedbackBuf;
                fbDesc.initialAccess = RgResourceAccess::Common;
                fbDesc.finalAccess = RgResourceAccess::UnorderedAccess;
                fbDesc.isPersistentHistory = true;
                fbDesc.isAliasEligible = false;
                const std::uint32_t rFb = sMipFbRg.declareResource(fbDesc);

                struct MipFbClearPayload
                {
                    ID3D12Resource* dstBuf = nullptr;
                    ID3D12Resource* clearUpload = nullptr;
                } payload{ngFb.mipFeedbackBuf, ngFb.mipFeedbackClearUpload};

                auto execClear = [](void* raw, ID3D12GraphicsCommandList* cl) {
                    const auto& p = *static_cast<const MipFbClearPayload*>(raw);
                    cl->CopyBufferRegion(
                        p.dstBuf, 0ull,
                        p.clearUpload, 0ull,
                        static_cast<UINT64>(kDirectNativeWorldTexSlotCount) * sizeof(U32));
                };
                const RgPassAccess clearAcc[1] = {{rFb, RgResourceAccess::CopyDst}};
                const RgPassAccess uavAcc[1] = {{rFb, RgResourceAccess::UnorderedAccess}};
                const std::uint32_t pClear = sMipFbRg.addPass(
                    "Main_MipFeedbackClear", RgQueueKind::Direct, clearAcc, 1u, execClear, &payload);
                const std::uint32_t pUav = sMipFbRg.addPass(
                    "Main_MipFeedbackToUav", RgQueueKind::Direct, uavAcc, 1u, nullptr, nullptr);
                sMipFbRg.addDependency(pClear, pUav);
                if (sMipFbRg.compile(false))
                {
                    sMipFbRg.execute(
                        cmdList, false,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgMipFbExec.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER fbPreBar{};
                fbPreBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                fbPreBar.Transition.pResource = ngFb.mipFeedbackBuf;
                fbPreBar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                fbPreBar.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                fbPreBar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                cmdList->ResourceBarrier(1u, &fbPreBar);

                cmdList->CopyBufferRegion(
                    ngFb.mipFeedbackBuf, 0ull,
                    ngFb.mipFeedbackClearUpload, 0ull,
                    static_cast<UINT64>(kDirectNativeWorldTexSlotCount) * sizeof(U32));

                D3D12_RESOURCE_BARRIER fbToUav{};
                fbToUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                fbToUav.Transition.pResource = ngFb.mipFeedbackBuf;
                fbToUav.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                fbToUav.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                fbToUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                cmdList->ResourceBarrier(1u, &fbToUav);
                perf.resourceBarrierCalls += 2u;
                perf.resourceTransitionsCount += 2u;
            }

            auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
            mappedCb->mipFeedbackParams[0] =
                srvFrameDescriptorBase + kUnifiedPostPassesBase + kUnifiedMipFeedbackOffset;
            mipFeedbackRecordedThisFrame = true;
        }
    }

    void recordDirectNativeDlssReactiveMaskLocked(
        DirectNativeDlssReactiveMaskContext& ctx) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        D3D12FramePerfStats& perf = ctx.perf;
        ID3D12GraphicsCommandList* const epilogueCmdList = ctx.epilogueCmdList;
        const std::atomic<bool>& preAlphaHdrSnapshotRecorded = ctx.preAlphaHdrSnapshotRecorded;
        ID3D12Resource*& reactiveMaskForDlss = ctx.reactiveMaskForDlss;
        D3D12_RESOURCE_STATES& reactiveMaskStateForDlss = ctx.reactiveMaskStateForDlss;
        const U32 slot = ctx.slot;
        const U32 renderW = ctx.renderW;
        const U32 renderH = ctx.renderH;
        const bool canRunDlssHdrThisFrame = ctx.canRunDlssHdrThisFrame;
        (void)canRunDlssHdrThisFrame;
        const bool hasSortedAlphaForReactive = ctx.hasSortedAlphaForReactive;
        const bool wantDlssReactiveMask = ctx.wantDlssReactiveMask;
        const bool ebActiveThisFrame = ctx.ebActiveThisFrame;

        // R81 (B6 / DXR 6.3 / B16): Build the alpha/water/particle overlay reactive mask whenever
        // requested (DLSS, Native TAA, DXR, SSR, SSGI, or Contact Shadows), not only when DLSS runs.
        if (wantDlssReactiveMask)
        {
            const bool hasAlphaDiffSnapshot =
                hasSortedAlphaForReactive &&
                preAlphaHdrSnapshotRecorded.load(std::memory_order_relaxed) &&
                ng.directPresentPreAlphaHdrD3D12 != nullptr;
            if (ng.directPresentDlssReactiveMaskD3D12 != nullptr &&
                ng.dlssReactiveCsRootSig != nullptr &&
                ng.dlssReactiveCsPso != nullptr &&
                st.directPresentSrvHeap != nullptr &&
                st.directPresentSrvDescriptorSize != 0u)
            {
                D3D12ScopedPixEvent pixReactive(epilogueCmdList, L"Pass_BuildDlssReactiveMask");
                auto svCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                    return unifiedSvCpuHandle(
                        st.directPresentSrvHeap,
                        st.directPresentSrvDescriptorSize,
                        slot,
                        kUnifiedPostPassesBase + kUnifiedDlssReactiveOffset,
                        localIdx);
                };
                auto svGpuBase = [&]() noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
                    return unifiedSvGpuHandle(
                        st.directPresentSrvHeap,
                        st.directPresentSrvDescriptorSize,
                        slot,
                        kUnifiedPostPassesBase + kUnifiedDlssReactiveOffset,
                        0u);
                };

                D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv = {};
                hdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                hdrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                hdrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                hdrSrv.Texture2D.MostDetailedMip = 0u;
                hdrSrv.Texture2D.MipLevels = 1u;
                st.directPresentDevice->CreateShaderResourceView(
                    hasAlphaDiffSnapshot ? ng.directPresentPreAlphaHdrD3D12 : st.directPresentWorldHdrD3D12,
                    &hdrSrv,
                    svCpu(0u));
                st.directPresentDevice->CreateShaderResourceView(
                    st.directPresentWorldHdrD3D12, &hdrSrv, svCpu(1u));

                D3D12_SHADER_RESOURCE_VIEW_DESC optDepthSrv = {};
                optDepthSrv.Format = DXGI_FORMAT_R32_UINT;
                optDepthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                optDepthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                optDepthSrv.Texture2D.MostDetailedMip = 0u;
                optDepthSrv.Texture2D.MipLevels = 1u;
                ID3D12Resource* const optDepthRes =
                    (ng.alphaOpticalDepthValidThisFrame && ng.alphaOpticalDepthD3D12 != nullptr)
                        ? ng.alphaOpticalDepthD3D12
                        : nullptr;
                ID3D12Resource* const transHintRes =
                    (ng.directPresentDlssTransparencyHintD3D12 != nullptr &&
                     ng.dlssReactiveTargetsWidth == renderW &&
                     ng.dlssReactiveTargetsHeight == renderH)
                        ? ng.directPresentDlssTransparencyHintD3D12
                        : nullptr;
                const bool useOptDepth = (optDepthRes != nullptr);
                const bool writeTransHint = (transHintRes != nullptr);
                st.directPresentDevice->CreateShaderResourceView(
                    optDepthRes, &optDepthSrv, svCpu(2u));

                D3D12_UNORDERED_ACCESS_VIEW_DESC maskUav = {};
                maskUav.Format = DXGI_FORMAT_R8_UNORM;
                maskUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                maskUav.Texture2D.MipSlice = 0u;
                st.directPresentDevice->CreateUnorderedAccessView(
                    ng.directPresentDlssReactiveMaskD3D12, nullptr, &maskUav, svCpu(3u));
                st.directPresentDevice->CreateUnorderedAccessView(
                    transHintRes, nullptr, &maskUav, svCpu(4u));

                struct ReactiveCbConsts
                {
                    U32 width;
                    U32 height;
                    float scale;
                    U32 flags;
                };
                const U32 reactiveFlags = (useOptDepth ? 1u : 0u) | (writeTransHint ? 2u : 0u);
                const ReactiveCbConsts reactiveCb = {renderW, renderH, hasAlphaDiffSnapshot ? 1.75f : 0.0f, reactiveFlags};
                const D3D12_GPU_DESCRIPTOR_HANDLE reactiveGpuBase = svGpuBase();
                auto transitionTransHintAndOpt = [](
                    ID3D12GraphicsCommandList* cl,
                    ID3D12Resource* optTex,
                    ID3D12Resource* hintTex,
                    bool toDispatch,
                    D3D12FramePerfStats* pStats) noexcept
                {
                    D3D12_RESOURCE_BARRIER bars[2] = {};
                    UINT barCount = 0u;
                    if (optTex)
                    {
                        bars[barCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        bars[barCount].Transition = {
                            optTex,
                            D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            toDispatch ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            toDispatch ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                        ++barCount;
                    }
                    if (hintTex)
                    {
                        bars[barCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        bars[barCount].Transition = {
                            hintTex,
                            D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            toDispatch ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            toDispatch ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                        ++barCount;
                    }
                    if (barCount > 0u)
                    {
                        cl->ResourceBarrier(barCount, bars);
                        if (pStats)
                        {
                            ++pStats->resourceBarrierCalls;
                            pStats->resourceTransitionsCount += barCount;
                        }
                    }
                };

                if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
                {
                    using namespace firedodo_d3d12_render_graph;
                    static thread_local FiredodoRenderGraph sReactiveRg{};
                    sReactiveRg.reset();

                    RgResourceDesc hdrDesc{};
                    hdrDesc.name = "DlssReactiveWorldHdr";
                    hdrDesc.resource = st.directPresentWorldHdrD3D12;
                    hdrDesc.initialAccess = RgResourceAccess::RenderTarget;
                    hdrDesc.finalAccess = RgResourceAccess::RenderTarget;
                    hdrDesc.isPersistentHistory = true;
                    hdrDesc.isAliasEligible = false;
                    const std::uint32_t rHdr = sReactiveRg.declareResource(hdrDesc);

                    struct ReactivePayload
                    {
                        DirectNativeNextGenState* ngPtr = nullptr;
                        D3D12FramePerfStats* perfPtr = nullptr;
                        ID3D12Resource* optDepthTex = nullptr;
                        ID3D12Resource* transHintTex = nullptr;
                        decltype(transitionTransHintAndOpt) transFn;
                        ReactiveCbConsts cb{};
                        D3D12_GPU_DESCRIPTOR_HANDLE gpuBase{};
                        U32 w = 0u;
                        U32 h = 0u;
                        bool ebActive = false;
                    } payload{&ng, &perf, optDepthRes, transHintRes, transitionTransHintAndOpt, reactiveCb, reactiveGpuBase, renderW, renderH, ebActiveThisFrame};

                    auto execReactive = [](void* raw, ID3D12GraphicsCommandList* cl) {
                        auto& p = *static_cast<ReactivePayload*>(raw);
                        p.ngPtr->directTransientPool.activateForPass(
                            cl,
                            RgTransientSlot::DlssReactiveMask,
                            RgResourceAccess::UnorderedAccess,
                            RgQueueKind::Direct,
                            p.ebActive,
                            &p.perfPtr->resourceBarrierCalls,
                            &p.perfPtr->resourceTransitionsCount);
                        p.transFn(cl, p.optDepthTex, p.transHintTex, true, p.perfPtr);
                        cl->SetComputeRootSignature(p.ngPtr->dlssReactiveCsRootSig);
                        cl->SetPipelineState(p.ngPtr->dlssReactiveCsPso);
                        cl->SetComputeRoot32BitConstants(0u, 4u, &p.cb, 0u);
                        cl->SetComputeRootDescriptorTable(1u, p.gpuBase);
                        cl->Dispatch((p.w + 7u) / 8u, (p.h + 7u) / 8u, 1u);
                        p.transFn(cl, p.optDepthTex, p.transHintTex, false, p.perfPtr);
                        p.ngPtr->directTransientPool.transitionSlot(
                            cl,
                            RgTransientSlot::DlssReactiveMask,
                            RgResourceAccess::Common,
                            RgQueueKind::Direct,
                            p.ebActive,
                            &p.perfPtr->resourceBarrierCalls,
                            &p.perfPtr->resourceTransitionsCount);
                    };

                    const RgPassAccess buildAcc[1] = {{rHdr, RgResourceAccess::ShaderReadCS}};
                    const RgPassAccess finAcc[1] = {{rHdr, RgResourceAccess::RenderTarget}};
                    const std::uint32_t pBuild = sReactiveRg.addPass(
                        "Main_DlssReactiveMaskBuild", RgQueueKind::Direct, buildAcc, 1u, execReactive, &payload);
                    const std::uint32_t pFin = sReactiveRg.addPass(
                        "Main_DlssReactiveMaskFinalize", RgQueueKind::Direct, finAcc, 1u, nullptr, nullptr);
                    sReactiveRg.addDependency(pBuild, pFin);
                    if (sReactiveRg.compile(false))
                    {
                        sReactiveRg.execute(
                            epilogueCmdList, false,
                            &perf.resourceBarrierCalls,
                            &perf.resourceTransitionsCount);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgReactiveExec.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                    }
                    ++perf.psoSwitchCount;
                    ++perf.rootDescTableCalls;
                }
                else
                {
                    D3D12_RESOURCE_BARRIER hdrToCs = {};
                    hdrToCs.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    hdrToCs.Transition.pResource = st.directPresentWorldHdrD3D12;
                    hdrToCs.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    hdrToCs.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                    hdrToCs.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    epilogueCmdList->ResourceBarrier(1u, &hdrToCs);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;

                    ng.directTransientPool.activateForPass(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DlssReactiveMask,
                        firedodo_d3d12_render_graph::RgResourceAccess::UnorderedAccess,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);

                    transitionTransHintAndOpt(epilogueCmdList, optDepthRes, transHintRes, true, &perf);
                    epilogueCmdList->SetComputeRootSignature(ng.dlssReactiveCsRootSig);
                    epilogueCmdList->SetPipelineState(ng.dlssReactiveCsPso);
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 4u, &reactiveCb, 0u);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, reactiveGpuBase);
                    epilogueCmdList->Dispatch((renderW + 7u) / 8u, (renderH + 7u) / 8u, 1u);
                    transitionTransHintAndOpt(epilogueCmdList, optDepthRes, transHintRes, false, &perf);

                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DlssReactiveMask,
                        firedodo_d3d12_render_graph::RgResourceAccess::Common,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);

                    D3D12_RESOURCE_BARRIER hdrToRt = {};
                    hdrToRt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    hdrToRt.Transition.pResource = st.directPresentWorldHdrD3D12;
                    hdrToRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    hdrToRt.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    hdrToRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
                    epilogueCmdList->ResourceBarrier(1u, &hdrToRt);

                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                    ++perf.psoSwitchCount;
                    ++perf.rootDescTableCalls;
                }

                reactiveMaskForDlss = ng.directPresentDlssReactiveMaskD3D12;
                reactiveMaskStateForDlss = D3D12_RESOURCE_STATE_COMMON;
            }
        }
    }

    void recordDirectNativeResolveWorldDepthToUiDsvLocked(
        DirectNativeResolveDepthToUiContext& ctx) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        D3D12FramePerfStats& perf = ctx.perf;
        ID3D12GraphicsCommandList* const epilogueCmdList = ctx.epilogueCmdList;
        const D3D12_VIEWPORT& outputVpDesc = ctx.outputVpDesc;
        const D3D12_RECT& outputScissor = ctx.outputScissor;
        const D3D12_CPU_DESCRIPTOR_HANDLE uiDsv = ctx.uiDsv;
        const U32 slot = ctx.slot;
        const U32 renderW = ctx.renderW;
        const U32 renderH = ctx.renderH;
        const U32 width = ctx.width;
        const U32 height = ctx.height;
        const bool zeroGlStartupOrDisconnected = ctx.zeroGlStartupOrDisconnected;
        const bool scaledWorldRender = ctx.scaledWorldRender;
        const bool reverseMainDepthPrepass = ctx.reverseMainDepthPrepass;
        bool& uiDepthResolvedThisFrame = ctx.uiDepthResolvedThisFrame;

        if (!zeroGlStartupOrDisconnected &&
            st.directPresentWorldStarted &&
            st.directPresentDepthD3D12 != nullptr &&
            st.directPresentUiDepthD3D12 != nullptr &&
            st.directPresentUiDepthD3D12 != st.directPresentDepthD3D12)
        {
            if (!scaledWorldRender && renderW == width && renderH == height)
            {
                D3D12ScopedPixEvent pixCopyDepth(epilogueCmdList, L"Pass_ResolveWorldDepthToUiDsvCopy");
                if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
                {
                    using namespace firedodo_d3d12_render_graph;
                    static thread_local FiredodoRenderGraph sDepthCopyRg{};
                    sDepthCopyRg.reset();

                    RgResourceDesc worldDepthDesc{};
                    worldDepthDesc.name = "ResolveWorldDepthSrc";
                    worldDepthDesc.resource = st.directPresentDepthD3D12;
                    worldDepthDesc.initialAccess = RgResourceAccess::DepthWrite;
                    worldDepthDesc.finalAccess = RgResourceAccess::DepthWrite;
                    worldDepthDesc.isPersistentHistory = true;
                    worldDepthDesc.isAliasEligible = false;
                    const std::uint32_t rWorldDepth = sDepthCopyRg.declareResource(worldDepthDesc);

                    RgResourceDesc uiDepthDesc{};
                    uiDepthDesc.name = "ResolveUiDepthDst";
                    uiDepthDesc.resource = st.directPresentUiDepthD3D12;
                    uiDepthDesc.initialAccess = RgResourceAccess::DepthWrite;
                    uiDepthDesc.finalAccess = RgResourceAccess::DepthWrite;
                    uiDepthDesc.isPersistentHistory = true;
                    uiDepthDesc.isAliasEligible = false;
                    const std::uint32_t rUiDepth = sDepthCopyRg.declareResource(uiDepthDesc);

                    struct DepthCopyPayload
                    {
                        ID3D12Resource* dst = nullptr;
                        ID3D12Resource* src = nullptr;
                    } payload{st.directPresentUiDepthD3D12, st.directPresentDepthD3D12};

                    auto execCopy = [](void* raw, ID3D12GraphicsCommandList* cl) {
                        const auto& p = *static_cast<const DepthCopyPayload*>(raw);
                        cl->CopyResource(p.dst, p.src);
                    };
                    const RgPassAccess copyAcc[2] = {
                        {rWorldDepth, RgResourceAccess::CopySrc},
                        {rUiDepth, RgResourceAccess::CopyDst}};
                    const RgPassAccess finAcc[2] = {
                        {rWorldDepth, RgResourceAccess::DepthWrite},
                        {rUiDepth, RgResourceAccess::DepthWrite}};
                    const std::uint32_t pCopy = sDepthCopyRg.addPass(
                        "Main_ResolveWorldDepthCopy", RgQueueKind::Direct, copyAcc, 2u, execCopy, &payload);
                    const std::uint32_t pFin = sDepthCopyRg.addPass(
                        "Main_ResolveWorldDepthCopyFinalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
                    sDepthCopyRg.addDependency(pCopy, pFin);
                    if (sDepthCopyRg.compile(false))
                    {
                        sDepthCopyRg.execute(
                            epilogueCmdList, false,
                            &perf.resourceBarrierCalls,
                            &perf.resourceTransitionsCount);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgDepthResolveExec.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                    }
                }
                else
                {
                    D3D12_RESOURCE_BARRIER toCopy[2] = {};
                    toCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toCopy[0].Transition.pResource = st.directPresentDepthD3D12;
                    toCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    toCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

                    toCopy[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toCopy[1].Transition.pResource = st.directPresentUiDepthD3D12;
                    toCopy[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toCopy[1].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    toCopy[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;

                    epilogueCmdList->ResourceBarrier(2u, toCopy);
                    epilogueCmdList->CopyResource(st.directPresentUiDepthD3D12, st.directPresentDepthD3D12);

                    D3D12_RESOURCE_BARRIER fromCopy[2] = {};
                    fromCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    fromCopy[0].Transition.pResource = st.directPresentDepthD3D12;
                    fromCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    fromCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                    fromCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;

                    fromCopy[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    fromCopy[1].Transition.pResource = st.directPresentUiDepthD3D12;
                    fromCopy[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    fromCopy[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                    fromCopy[1].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;

                    epilogueCmdList->ResourceBarrier(2u, fromCopy);
                    perf.resourceBarrierCalls += 2u;
                    perf.resourceTransitionsCount += 4u;
                }
                uiDepthResolvedThisFrame = true;
            }
            else if (ensureDirectNativeWaveCResolveDepthPsoLocked(st.directPresentDevice))
            {
                D3D12ScopedPixEvent pixResDepth(epilogueCmdList, L"Pass_ResolveWorldDepthToUiDsv");
                const U32 rSlot = slot % 3u;
                if (ng.boundResolveWorldDepthTex[rSlot] != st.directPresentDepthD3D12)
                {
                    D3D12_SHADER_RESOURCE_VIEW_DESC dSrv = {};
                    dSrv.Format = DXGI_FORMAT_R32_FLOAT;
                    dSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    dSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    dSrv.Texture2D.MipLevels = 1u;
                    const D3D12_CPU_DESCRIPTOR_HANDLE cpuH = unifiedSvCpuHandle(
                        st.directPresentSrvHeap,
                        st.directPresentSrvDescriptorSize,
                        rSlot,
                        kUnifiedPostPassesBase + kUnifiedResolveDepthOffset,
                        0u);
                    st.directPresentDevice->CreateShaderResourceView(st.directPresentDepthD3D12, &dSrv, cpuH);
                    ng.boundResolveWorldDepthTex[rSlot] = st.directPresentDepthD3D12;
                }

                const D3D12_GPU_DESCRIPTOR_HANDLE gpuH = unifiedSvGpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    rSlot,
                    kUnifiedPostPassesBase + kUnifiedResolveDepthOffset,
                    0u);

                if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
                {
                    using namespace firedodo_d3d12_render_graph;
                    static thread_local FiredodoRenderGraph sDepthResRg{};
                    sDepthResRg.reset();

                    RgResourceDesc worldDepthDesc{};
                    worldDepthDesc.name = "ResolveWorldDepthSrv";
                    worldDepthDesc.resource = st.directPresentDepthD3D12;
                    worldDepthDesc.initialAccess = RgResourceAccess::DepthWrite;
                    worldDepthDesc.finalAccess = RgResourceAccess::DepthWrite;
                    worldDepthDesc.isPersistentHistory = true;
                    worldDepthDesc.isAliasEligible = false;
                    const std::uint32_t rWorldDepth = sDepthResRg.declareResource(worldDepthDesc);

                    RgResourceDesc uiDepthDesc{};
                    uiDepthDesc.name = "ResolveUiDepthDsv";
                    uiDepthDesc.resource = st.directPresentUiDepthD3D12;
                    uiDepthDesc.initialAccess = RgResourceAccess::DepthWrite;
                    uiDepthDesc.finalAccess = RgResourceAccess::DepthWrite;
                    uiDepthDesc.isPersistentHistory = true;
                    uiDepthDesc.isAliasEligible = false;
                    const std::uint32_t rUiDepth = sDepthResRg.declareResource(uiDepthDesc);

                    struct DepthResPayload
                    {
                        ID3D12RootSignature* rootSig = nullptr;
                        ID3D12PipelineState* pso = nullptr;
                        D3D12_VIEWPORT vp{};
                        D3D12_RECT scissor{};
                        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
                        D3D12_GPU_DESCRIPTOR_HANDLE srvGpu{};
                        U32 dims[4]{};
                    } payload{
                        ng.resolveWorldDepthRootSig,
                        reverseMainDepthPrepass ? ng.resolveWorldDepthRevPso : ng.resolveWorldDepthStdPso,
                        outputVpDesc,
                        outputScissor,
                        uiDsv,
                        gpuH,
                        {renderW, renderH, width, height}};

                    auto execResolve = [](void* raw, ID3D12GraphicsCommandList* cl) {
                        const auto& p = *static_cast<const DepthResPayload*>(raw);
                        cl->SetGraphicsRootSignature(p.rootSig);
                        cl->SetPipelineState(p.pso);
                        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        cl->RSSetViewports(1u, &p.vp);
                        cl->RSSetScissorRects(1u, &p.scissor);
                        cl->OMSetRenderTargets(0u, nullptr, FALSE, &p.dsv);
                        cl->SetGraphicsRoot32BitConstants(0u, 4u, p.dims, 0u);
                        cl->SetGraphicsRootDescriptorTable(1u, p.srvGpu);
                        cl->DrawInstanced(3u, 1u, 0u, 0u);
                    };

                    const RgPassAccess resAcc[2] = {
                        {rWorldDepth, RgResourceAccess::ShaderReadPS},
                        {rUiDepth, RgResourceAccess::DepthWrite}};
                    const RgPassAccess finAcc[2] = {
                        {rWorldDepth, RgResourceAccess::DepthWrite},
                        {rUiDepth, RgResourceAccess::DepthWrite}};
                    const std::uint32_t pRes = sDepthResRg.addPass(
                        "Main_ResolveWorldDepthShader", RgQueueKind::Direct, resAcc, 2u, execResolve, &payload);
                    const std::uint32_t pFin = sDepthResRg.addPass(
                        "Main_ResolveWorldDepthShaderFinalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
                    sDepthResRg.addDependency(pRes, pFin);
                    if (sDepthResRg.compile(false))
                    {
                        sDepthResRg.execute(
                            epilogueCmdList, false,
                            &perf.resourceBarrierCalls,
                            &perf.resourceTransitionsCount);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgDepthResolveExec.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                    }
                    ++perf.psoSwitchCount;
                    ++perf.rootDescTableCalls;
                    ++perf.drawInstancedCount;
                }
                else
                {
                    D3D12_RESOURCE_BARRIER dToSrv = {};
                    dToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    dToSrv.Transition.pResource = st.directPresentDepthD3D12;
                    dToSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    dToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    dToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    epilogueCmdList->ResourceBarrier(1u, &dToSrv);

                    epilogueCmdList->SetGraphicsRootSignature(ng.resolveWorldDepthRootSig);
                    epilogueCmdList->SetPipelineState(
                        reverseMainDepthPrepass ? ng.resolveWorldDepthRevPso : ng.resolveWorldDepthStdPso);
                    epilogueCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    epilogueCmdList->RSSetViewports(1u, &outputVpDesc);
                    epilogueCmdList->RSSetScissorRects(1u, &outputScissor);
                    epilogueCmdList->OMSetRenderTargets(0u, nullptr, FALSE, &uiDsv);
                    const U32 resDims[4] = {renderW, renderH, width, height};
                    epilogueCmdList->SetGraphicsRoot32BitConstants(0u, 4u, resDims, 0u);
                    epilogueCmdList->SetGraphicsRootDescriptorTable(1u, gpuH);
                    epilogueCmdList->DrawInstanced(3u, 1u, 0u, 0u);

                    D3D12_RESOURCE_BARRIER dToWrite = {};
                    dToWrite.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    dToWrite.Transition.pResource = st.directPresentDepthD3D12;
                    dToWrite.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    dToWrite.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    dToWrite.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    epilogueCmdList->ResourceBarrier(1u, &dToWrite);

                    perf.resourceBarrierCalls += 2u;
                    perf.resourceTransitionsCount += 2u;
                    ++perf.psoSwitchCount;
                    ++perf.rootDescTableCalls;
                    ++perf.drawInstancedCount;
                }
                uiDepthResolvedThisFrame = true;
            }
        }
        else if (!zeroGlStartupOrDisconnected &&
                 st.directPresentWorldStarted &&
                 st.directPresentDepthD3D12 != nullptr &&
                 st.directPresentUiDepthD3D12 == st.directPresentDepthD3D12)
        {
            // R116 (Punkt 7): Native resolution shares world depth directly with UI depth (0 copy, -29.6 MiB).
            uiDepthResolvedThisFrame = true;
        }
    }
} // namespace firedodo_d3d12_cutover
