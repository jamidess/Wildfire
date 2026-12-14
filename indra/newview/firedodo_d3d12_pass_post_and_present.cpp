/**
 * @file firedodo_d3d12_pass_post_and_present.cpp
 * @brief DXR Denoise/Composite, VRS Luma Downsample, Native TAA, World Post, and Display Composite / SwapChain Copy (M3b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_pass_post_and_present_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_world_post_engine_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"
#include "firedodo_d3d12_weather_precip.h"
#include <algorithm>
#include <chrono>

extern bool firedodoIsNativeD3D12StreamlineFrameGenActive() noexcept;

namespace firedodo_d3d12_cutover
{
    void recordDirectNativeDxrDenoiseCompositeLocked(
        const DirectNativeDxrDenoiseCompositeContext& ctx) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        D3D12FramePerfStats& perf = ctx.perf;
        ID3D12GraphicsCommandList* const epilogueCmdList = ctx.epilogueCmdList;
        ID3D12Resource* const dxrReflTex = ctx.dxrReflTex;
        const D3D12_CPU_DESCRIPTOR_HANDLE worldRtv = ctx.worldRtv;
        const D3D12_VIEWPORT& vpDesc = ctx.vpDesc;
        const D3D12_RECT& fullScissor = ctx.fullScissor;
        const U32 slot = ctx.slot;
        const U32 renderW = ctx.renderW;
        const U32 renderH = ctx.renderH;
        const bool ebActiveThisFrame = ctx.ebActiveThisFrame;
        const bool prepassTargetsReadyThisFrame = ctx.prepassTargetsReadyThisFrame;
        const bool hdrWorldColor = ctx.hdrWorldColor;
        const bool worldTeleportedThisFrame = ctx.worldTeleportedThisFrame;
        const bool reverseMainDepthPrepass = ctx.reverseMainDepthPrepass;
        const bool hasValidPrevCamRelHistory = ctx.hasValidPrevCamRelHistory;
        const float frameCamNearZ = ctx.frameCamNearZ;
        const float frameCamFarZ = ctx.frameCamFarZ;

        const bool wantDxrHdrComposite =
            firedodoQueryDirectNativeDxrReflectionsEnabled() ||
            firedodoQueryDirectNativeDxrIndirectBounceEnabled() ||
            (ctx.dxrRestirDiTex != nullptr);
        if (!wantDxrHdrComposite || dxrReflTex == nullptr || !hdrWorldColor ||
            worldTeleportedThisFrame)
        {
            ng.dxrDenoiseHistoryValid = false;
        }
        if (wantDxrHdrComposite &&
            dxrReflTex != nullptr &&
            hdrWorldColor &&
            st.directPresentWorldHdrD3D12 != nullptr &&
            ensureDirectNativeDxrCompositePsoLocked(st.directPresentDevice))
        {
            const D3D12_RESOURCE_DESC reflDesc = dxrReflTex->GetDesc();
            if (reflDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                reflDesc.Width == static_cast<UINT64>(renderW) &&
                reflDesc.Height == renderH)
            {
                if (st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 20u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 20u);
                }
                ID3D12Resource* compositeSrcTex = dxrReflTex;
                D3D12_RESOURCE_STATES compositeSrcRestState = D3D12_RESOURCE_STATE_COMMON;
                const DXGI_FORMAT reflFmt = (reflDesc.Format != DXGI_FORMAT_UNKNOWN)
                    ? reflDesc.Format
                    : DXGI_FORMAT_R16G16B16A16_FLOAT;

                ID3D12Resource* thinGBufForComp = nullptr;
                DXGI_FORMAT thinCompFmt = DXGI_FORMAT_R10G10B10A2_UNORM;
                if (ng.directPresentThinGBufferD3D12 != nullptr)
                {
                    const D3D12_RESOURCE_DESC thinDesc = ng.directPresentThinGBufferD3D12->GetDesc();
                    if (thinDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                        thinDesc.Width == static_cast<UINT64>(renderW) &&
                        thinDesc.Height == renderH)
                    {
                        thinGBufForComp = ng.directPresentThinGBufferD3D12;
                        if (thinDesc.Format != DXGI_FORMAT_UNKNOWN &&
                            thinDesc.Format != DXGI_FORMAT_R10G10B10A2_TYPELESS)
                        {
                            thinCompFmt = thinDesc.Format;
                        }
                    }
                }

                // R78 (D10) + R79b: When DLSS-RR is active (ctx.skipHandDenoiseForDlssRr), set pad0 bit 0
                // so glossy/mirror reflections bypass hand-denoising (avoiding double-denoise) while 1-spp
                // checkerboard indirect diffuse bounce is still temporally + spatially denoised so shadows
                // never receive raw 1-spp grain.
                if (prepassTargetsReadyThisFrame &&
                    thinGBufForComp != nullptr &&
                    ng.directPresentVelocityD3D12 != nullptr &&
                    st.directPresentDepthD3D12 != nullptr &&
                    ensureDirectNativeDxrDenoiseReadyLocked(st, renderW, renderH) &&
                    ng.dxrDenoiseRootSig && ng.dxrDenoiseTemporalPso && ng.dxrDenoiseAtrousPso &&
                    st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u &&
                    ng.dxrDenoiseHistoryD3D12[0] && ng.dxrDenoiseHistoryD3D12[1] &&
                    ng.dxrDenoiseLinDepthD3D12[0] && ng.dxrDenoiseLinDepthD3D12[1] &&
                    ng.dxrDenoiseScratchA_D3D12 && ng.dxrDenoiseScratchB_D3D12)
                {
                    D3D12ScopedPixEvent pixDxrDenoise(epilogueCmdList, L"Pass_DenoiseDxrReflectionAndGi");
                    const U32 prevIdx = ng.dxrDenoisePingPongIdx & 1u;
                    const U32 curIdx = prevIdx ^ 1u;
                    ID3D12Resource* const prevHistTex = ng.dxrDenoiseHistoryD3D12[prevIdx];
                    ID3D12Resource* const curHistTex = ng.dxrDenoiseHistoryD3D12[curIdx];
                    ID3D12Resource* const prevLinDepthTex = ng.dxrDenoiseLinDepthD3D12[prevIdx];
                    ID3D12Resource* const curLinDepthTex = ng.dxrDenoiseLinDepthD3D12[curIdx];
                    auto dnCpu = [&](U32 setIdx, U32 descIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                        return unifiedSvCpuHandle(
                            st.directPresentSrvHeap,
                            st.directPresentSrvDescriptorSize,
                            slot,
                            kUnifiedPostPassesBase + kUnifiedDxrDenoiseOffset,
                            setIdx * 9u + descIdx);
                    };
                    auto dnGpu = [&](U32 setIdx) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
                        return unifiedSvGpuHandle(
                            st.directPresentSrvHeap,
                            st.directPresentSrvDescriptorSize,
                            slot,
                            kUnifiedPostPassesBase + kUnifiedDxrDenoiseOffset,
                            setIdx * 9u);
                    };

                    D3D12_SHADER_RESOURCE_VIEW_DESC colorSrv = {};
                    colorSrv.Format = reflFmt;
                    colorSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    colorSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    colorSrv.Texture2D.MipLevels = 1u;

                    D3D12_SHADER_RESOURCE_VIEW_DESC denoiseColorSrv = colorSrv;
                    denoiseColorSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

                    D3D12_SHADER_RESOURCE_VIEW_DESC gbufDnSrv = colorSrv;
                    gbufDnSrv.Format = thinCompFmt;

                    D3D12_SHADER_RESOURCE_VIEW_DESC r32Srv = colorSrv;
                    r32Srv.Format = DXGI_FORMAT_R32_FLOAT;

                    D3D12_SHADER_RESOURCE_VIEW_DESC velSrv = colorSrv;
                    velSrv.Format = DXGI_FORMAT_R16G16_FLOAT;

                    D3D12_SHADER_RESOURCE_VIEW_DESC hitDistSrv = colorSrv;
                    hitDistSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    ID3D12Resource* validHitDistTex = nullptr;
                    if (ctx.dxrHitDistTex != nullptr)
                    {
                        const D3D12_RESOURCE_DESC hdDesc = ctx.dxrHitDistTex->GetDesc();
                        if (hdDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                            hdDesc.Width == static_cast<UINT64>(renderW) &&
                            hdDesc.Height == renderH)
                        {
                            validHitDistTex = ctx.dxrHitDistTex;
                            if (hdDesc.Format != DXGI_FORMAT_UNKNOWN)
                            {
                                hitDistSrv.Format = hdDesc.Format;
                            }
                        }
                    }

                    D3D12_UNORDERED_ACCESS_VIEW_DESC colorUav = {};
                    colorUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    colorUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

                    D3D12_UNORDERED_ACCESS_VIEW_DESC r32Uav = colorUav;
                    r32Uav.Format = DXGI_FORMAT_R32_FLOAT;

                    // Set 0: CSDxrDenoiseTemporalMain (7 SRVs t0..t6 + 2 UAVs u0..u1)
                    st.directPresentDevice->CreateShaderResourceView(dxrReflTex, &colorSrv, dnCpu(0u, 0u));
                    st.directPresentDevice->CreateShaderResourceView(thinGBufForComp, &gbufDnSrv, dnCpu(0u, 1u));
                    st.directPresentDevice->CreateShaderResourceView(st.directPresentDepthD3D12, &r32Srv, dnCpu(0u, 2u));
                    st.directPresentDevice->CreateShaderResourceView(ng.directPresentVelocityD3D12, &velSrv, dnCpu(0u, 3u));
                    st.directPresentDevice->CreateShaderResourceView(prevHistTex, &denoiseColorSrv, dnCpu(0u, 4u));
                    st.directPresentDevice->CreateShaderResourceView(prevLinDepthTex, &r32Srv, dnCpu(0u, 5u));
                    st.directPresentDevice->CreateShaderResourceView(validHitDistTex, &hitDistSrv, dnCpu(0u, 6u));
                    st.directPresentDevice->CreateUnorderedAccessView(curHistTex, nullptr, &colorUav, dnCpu(0u, 7u));
                    st.directPresentDevice->CreateUnorderedAccessView(curLinDepthTex, nullptr, &r32Uav, dnCpu(0u, 8u));

                    // Set 1: CSDxrDenoiseAtrousMain step=2 (curHist -> scratchA)
                    st.directPresentDevice->CreateShaderResourceView(curHistTex, &denoiseColorSrv, dnCpu(1u, 0u));
                    st.directPresentDevice->CreateShaderResourceView(thinGBufForComp, &gbufDnSrv, dnCpu(1u, 1u));
                    st.directPresentDevice->CreateShaderResourceView(curLinDepthTex, &r32Srv, dnCpu(1u, 2u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &velSrv, dnCpu(1u, 3u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &denoiseColorSrv, dnCpu(1u, 4u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &r32Srv, dnCpu(1u, 5u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &hitDistSrv, dnCpu(1u, 6u));
                    st.directPresentDevice->CreateUnorderedAccessView(ng.dxrDenoiseScratchA_D3D12, nullptr, &colorUav, dnCpu(1u, 7u));
                    st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &r32Uav, dnCpu(1u, 8u));

                    // Set 2: CSDxrDenoiseAtrousMain step=4 (scratchA -> scratchB)
                    st.directPresentDevice->CreateShaderResourceView(ng.dxrDenoiseScratchA_D3D12, &denoiseColorSrv, dnCpu(2u, 0u));
                    st.directPresentDevice->CreateShaderResourceView(thinGBufForComp, &gbufDnSrv, dnCpu(2u, 1u));
                    st.directPresentDevice->CreateShaderResourceView(curLinDepthTex, &r32Srv, dnCpu(2u, 2u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &velSrv, dnCpu(2u, 3u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &denoiseColorSrv, dnCpu(2u, 4u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &r32Srv, dnCpu(2u, 5u));
                    st.directPresentDevice->CreateShaderResourceView(nullptr, &hitDistSrv, dnCpu(2u, 6u));
                    st.directPresentDevice->CreateUnorderedAccessView(ng.dxrDenoiseScratchB_D3D12, nullptr, &colorUav, dnCpu(2u, 7u));
                    st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &r32Uav, dnCpu(2u, 8u));

                    D3D12_RESOURCE_BARRIER preTemp[5] = {};
                    UINT preTempCount = 4u;
                    preTemp[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preTemp[0].Transition = {
                        dxrReflTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                    preTemp[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preTemp[1].Transition = {
                        st.directPresentDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                    preTemp[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preTemp[2].Transition = {
                        curHistTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                    preTemp[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preTemp[3].Transition = {
                        curLinDepthTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                    if (validHitDistTex != nullptr)
                    {
                        preTemp[4].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        preTemp[4].Transition = {
                            validHitDistTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                        preTempCount = 5u;
                    }
                    epilogueCmdList->ResourceBarrier(preTempCount, preTemp);

                    struct DxrDenoiseConsts
                    {
                        U32 width;
                        U32 height;
                        U32 reverseZ;
                        U32 historyValid;
                        U32 stepSize;
                        U32 pad0;
                        float nearZ;
                        float farZ;
                        float motionScaleX;
                        float motionScaleY;
                        float invWidth;
                        float invHeight;
                        std::array<float, 16> invViewProj;
                        std::array<float, 16> prevViewProjForCurrCamRel;
                    };
                    static_assert(sizeof(DxrDenoiseConsts) == 44u * 4u, "DxrDenoiseConsts must be 44 DWORDs");
                    const U32 denoiseFlags =
                        (ctx.skipHandDenoiseForDlssRr ? 1u : 0u) |
                        (validHitDistTex != nullptr ? 2u : 0u);
                    DxrDenoiseConsts dnConsts = {
                        renderW,
                        renderH,
                        reverseMainDepthPrepass ? 1u : 0u,
                        (ng.dxrDenoiseHistoryValid && hasValidPrevCamRelHistory) ? 1u : 0u,
                        1u,
                        denoiseFlags,
                        frameCamNearZ,
                        frameCamFarZ,
                        ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, renderW)),
                        ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, renderH)),
                        1.0f / static_cast<float>(std::max<U32>(1u, renderW)),
                        1.0f / static_cast<float>(std::max<U32>(1u, renderH)),
                        ctx.invViewProj,
                        ctx.prevViewProjForCurrCamRel};

                    epilogueCmdList->SetComputeRootSignature(ng.dxrDenoiseRootSig);
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                    epilogueCmdList->SetPipelineState(ng.dxrDenoiseTemporalPso);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(0u));
                    epilogueCmdList->Dispatch((renderW + 7u) / 8u, (renderH + 7u) / 8u, 1u);

                    D3D12_RESOURCE_BARRIER preAtr1[5] = {};
                    UINT preAtr1Count = 4u;
                    preAtr1[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preAtr1[0].Transition = {
                        dxrReflTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON};
                    preAtr1[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preAtr1[1].Transition = {
                        st.directPresentDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE};
                    preAtr1[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preAtr1[2].Transition = {
                        curHistTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                    preAtr1[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preAtr1[3].Transition = {
                        curLinDepthTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                    if (validHitDistTex != nullptr)
                    {
                        preAtr1[4].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        preAtr1[4].Transition = {
                            validHitDistTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON};
                        preAtr1Count = 5u;
                    }
                    epilogueCmdList->ResourceBarrier(preAtr1Count, preAtr1);

                    ng.directTransientPool.activateForPass(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
                        firedodo_d3d12_render_graph::RgResourceAccess::UnorderedAccess,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);

                    dnConsts.stepSize = 2u;
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                    epilogueCmdList->SetPipelineState(ng.dxrDenoiseAtrousPso);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(1u));
                    epilogueCmdList->Dispatch((renderW + 7u) / 8u, (renderH + 7u) / 8u, 1u);

                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
                        firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadCS,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    ng.directTransientPool.activateForPass(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                        firedodo_d3d12_render_graph::RgResourceAccess::UnorderedAccess,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);

                    dnConsts.stepSize = 4u;
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(2u));
                    epilogueCmdList->Dispatch((renderW + 7u) / 8u, (renderH + 7u) / 8u, 1u);

                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
                        firedodo_d3d12_render_graph::RgResourceAccess::Common,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);

                    perf.resourceBarrierCalls += 2u;
                    perf.resourceTransitionsCount += preTempCount + preAtr1Count;
                    ng.dxrDenoisePingPongIdx = curIdx;
                    ng.dxrDenoiseHistoryValid = true;
                    compositeSrcTex = ng.dxrDenoiseScratchB_D3D12;
                    compositeSrcRestState = D3D12_RESOURCE_STATE_COMMON;
                }

                D3D12ScopedPixEvent pixDxrComp(epilogueCmdList, L"Pass_CompositeDxrReflectionIntoHdr");
                const bool dxrCompositeUsedPoolScratchB = (compositeSrcTex == ng.dxrDenoiseScratchB_D3D12);
                D3D12_SHADER_RESOURCE_VIEW_DESC reflSrv = {};
                reflSrv.Format = dxrCompositeUsedPoolScratchB
                    ? DXGI_FORMAT_R16G16B16A16_FLOAT
                    : reflFmt;
                reflSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                reflSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                reflSrv.Texture2D.MostDetailedMip = 0u;
                reflSrv.Texture2D.MipLevels = 1u;
                const D3D12_CPU_DESCRIPTOR_HANDLE cpuH = unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset,
                    0u);
                st.directPresentDevice->CreateShaderResourceView(compositeSrcTex, &reflSrv, cpuH);

                D3D12_SHADER_RESOURCE_VIEW_DESC thinSrv = {};
                thinSrv.Format = thinCompFmt;
                thinSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                thinSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                thinSrv.Texture2D.MostDetailedMip = 0u;
                thinSrv.Texture2D.MipLevels = 1u;
                const D3D12_CPU_DESCRIPTOR_HANDLE cpuH1 = unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset,
                    1u);
                st.directPresentDevice->CreateShaderResourceView(thinGBufForComp, &thinSrv, cpuH1);

                // R81 (DXR 6.3): Bind alpha/water/particle overlay mask at t2 so DXR reflections/GI
                // never overwrite foreground transparent glass/particles/water (preserving mirror glass).
                D3D12_SHADER_RESOURCE_VIEW_DESC reactMaskSrv = {};
                reactMaskSrv.Format = DXGI_FORMAT_R8_UNORM;
                reactMaskSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                reactMaskSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                reactMaskSrv.Texture2D.MostDetailedMip = 0u;
                reactMaskSrv.Texture2D.MipLevels = 1u;
                const D3D12_CPU_DESCRIPTOR_HANDLE cpuH2 = unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset,
                    2u);
                st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &reactMaskSrv, cpuH2);

                // Wildfire R154 (PT Steg 2): Bind ReSTIR DI shadowed direct lighting at t3 (null SRV when inactive).
                ID3D12Resource* validRestirDiTex = nullptr;
                if (ctx.dxrRestirDiTex != nullptr)
                {
                    const D3D12_RESOURCE_DESC rdDesc = ctx.dxrRestirDiTex->GetDesc();
                    if (rdDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                        rdDesc.Width == static_cast<UINT64>(renderW) &&
                        rdDesc.Height == renderH)
                    {
                        validRestirDiTex = ctx.dxrRestirDiTex;
                    }
                }
                D3D12_SHADER_RESOURCE_VIEW_DESC restirSrv = {};
                restirSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                restirSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                restirSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                restirSrv.Texture2D.MostDetailedMip = 0u;
                restirSrv.Texture2D.MipLevels = 1u;
                const D3D12_CPU_DESCRIPTOR_HANDLE cpuH3 = unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset,
                    3u);
                st.directPresentDevice->CreateShaderResourceView(validRestirDiTex, &restirSrv, cpuH3);

                if (validRestirDiTex != nullptr)
                {
                    D3D12_RESOURCE_BARRIER restirToPs = {};
                    restirToPs.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    restirToPs.Transition = {
                        validRestirDiTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                    epilogueCmdList->ResourceBarrier(1u, &restirToPs);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }

                if (ctx.reactiveMaskTex != nullptr)
                {
                    D3D12_RESOURCE_BARRIER reactToPs = {};
                    reactToPs.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    reactToPs.Transition = {
                        ctx.reactiveMaskTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                    epilogueCmdList->ResourceBarrier(1u, &reactToPs);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }

                if (dxrCompositeUsedPoolScratchB)
                {
                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                        firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadPS,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                }
                else
                {
                    D3D12_RESOURCE_BARRIER toPs = {};
                    toPs.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toPs.Transition.pResource = compositeSrcTex;
                    toPs.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toPs.Transition.StateBefore = compositeSrcRestState;
                    toPs.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    epilogueCmdList->ResourceBarrier(1u, &toPs);
                    perf.resourceBarrierCalls += 1u;
                    perf.resourceTransitionsCount += 1u;
                }

                epilogueCmdList->SetGraphicsRootSignature(ng.dxrCompositeRootSig);
                epilogueCmdList->SetPipelineState(ng.dxrCompositePso);
                epilogueCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                epilogueCmdList->RSSetViewports(1u, &vpDesc);
                epilogueCmdList->RSSetScissorRects(1u, &fullScissor);
                epilogueCmdList->OMSetRenderTargets(1u, &worldRtv, FALSE, nullptr);
                const D3D12_GPU_DESCRIPTOR_HANDLE gpuH = unifiedSvGpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset,
                    0u);
                epilogueCmdList->SetGraphicsRootDescriptorTable(0u, gpuH);
                epilogueCmdList->DrawInstanced(3u, 1u, 0u, 0u);

                if (dxrCompositeUsedPoolScratchB)
                {
                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                        firedodo_d3d12_render_graph::RgResourceAccess::Common,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                }
                else
                {
                    D3D12_RESOURCE_BARRIER toRest = {};
                    toRest.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toRest.Transition.pResource = compositeSrcTex;
                    toRest.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toRest.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    toRest.Transition.StateAfter = compositeSrcRestState;
                    epilogueCmdList->ResourceBarrier(1u, &toRest);
                    perf.resourceBarrierCalls += 1u;
                    perf.resourceTransitionsCount += 1u;
                }

                if (validRestirDiTex != nullptr)
                {
                    D3D12_RESOURCE_BARRIER restirToCommon = {};
                    restirToCommon.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    restirToCommon.Transition = {
                        validRestirDiTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON};
                    epilogueCmdList->ResourceBarrier(1u, &restirToCommon);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }

                if (ctx.reactiveMaskTex != nullptr)
                {
                    D3D12_RESOURCE_BARRIER reactToCommon = {};
                    reactToCommon.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    reactToCommon.Transition = {
                        ctx.reactiveMaskTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON};
                    epilogueCmdList->ResourceBarrier(1u, &reactToCommon);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }

                ++perf.psoSwitchCount;
                ++perf.rootDescTableCalls;
                ++perf.drawInstancedCount;
                ng.dxrHdrCompositeCount.fetch_add(1u, std::memory_order_relaxed);
                if (st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 21u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 21u);
                }
            }
        }
    }

    void recordDirectNativeVrsTaaAndPostTonemapLocked(
        DirectNativeVrsTaaPostContext& ctx) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        D3D12FramePerfStats& perf = ctx.perf;
        ID3D12GraphicsCommandList* const epilogueCmdList = ctx.epilogueCmdList;
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = ctx.rtv;
        const DXGI_FORMAT fmt = ctx.fmt;
        const U32 slot = ctx.slot;
        const U32 width = ctx.width;
        const U32 height = ctx.height;
        const U32 renderW = ctx.renderW;
        const U32 renderH = ctx.renderH;
        const bool vrsReadyForOpaqueDraws = ctx.vrsReadyForOpaqueDraws;
        const bool hdrWorldColor = ctx.hdrWorldColor;
        const bool zeroGlStartupOrDisconnected = ctx.zeroGlStartupOrDisconnected;
        const bool nativeTaaActiveThisFrame = ctx.nativeTaaActiveThisFrame;
        const bool prepassTargetsReadyThisFrame = ctx.prepassTargetsReadyThisFrame;
        const bool hasValidPrevCamRelHistory = ctx.hasValidPrevCamRelHistory;
        const bool reverseMainDepthPrepass = ctx.reverseMainDepthPrepass;
        const bool hdr10ActiveThisFrame = ctx.hdr10ActiveThisFrame;
        bool& dlssEvaluatedThisFrame = ctx.dlssEvaluatedThisFrame;
        const float frameCamNearZ = ctx.frameCamNearZ;
        const float frameCamFarZ = ctx.frameCamFarZ;
        const float effectiveHdrPaperWhiteNits = ctx.effectiveHdrPaperWhiteNits;
        const std::array<float, 2>& frameJitterPixels = ctx.frameJitterPixels;
        const FiredodoRenderSettingsSnapshot& pktSettings = ctx.pktSettings;
        const CutoverDisplayAndExposurePolicy& pktDisplayPolicy = ctx.pktDisplayPolicy;
        const bool pktDisplayPolicyReady = ctx.pktDisplayPolicyReady;
        const bool pktNoPost = ctx.pktNoPost;
        const bool pktBloomEnabled = ctx.pktBloomEnabled;
        const float pktBloomIntensity = ctx.pktBloomIntensity;
        const float pktBloomThreshold = ctx.pktBloomThreshold;
        const float pktBloomKnee = ctx.pktBloomKnee;
        const U32 pktBloomIterations = ctx.pktBloomIterations;
        const bool pktDofEnabled = ctx.pktDofEnabled;
        const float pktDofFocusDistance = ctx.pktDofFocusDistance;
        const float pktDofFNumber = ctx.pktDofFNumber;
        const float pktDofFocalLengthMm = ctx.pktDofFocalLengthMm;
        const float pktDofMaxCoCPixels = ctx.pktDofMaxCoCPixels;
        const float pktDofFovRadians = ctx.pktDofFovRadians;
        const U32 pktFsaaMode = ctx.pktFsaaMode;

        const bool realDlssSrOrRrEvaluated = dlssEvaluatedThisFrame;
        constexpr D3D12_RESOURCE_STATES kPrepassReadBothForEpilogue =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        if (vrsReadyForOpaqueDraws && hdrWorldColor && !zeroGlStartupOrDisconnected &&
            st.directPresentWorldHdrD3D12 && ng.vrsPrevLumaD3D12 &&
            ng.vrsTargetsWidth == renderW && ng.vrsTargetsHeight == renderH &&
            ng.vrsCsRootSig && ng.vrsDownsampleLumaPso &&
            st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u)
        {
            D3D12ScopedPixEvent pixVrsLuma(epilogueCmdList, L"Pass_NativeVrsDownsamplePrevLuma");
            auto vrsCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedVrsOffset,
                    4u + localIdx);
            };
            D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv = {};
            hdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            hdrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            hdrSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(st.directPresentWorldHdrD3D12, &hdrSrv, vrsCpu(0u));

            ID3D12Resource* const vrsExposureTex = nativeWorldPostEngine().currentExposureTexture();
            D3D12_SHADER_RESOURCE_VIEW_DESC expLumaSrv = {};
            expLumaSrv.Format = DXGI_FORMAT_R32_FLOAT;
            expLumaSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            expLumaSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            expLumaSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(vrsExposureTex, &expLumaSrv, vrsCpu(1u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC lumaUav = {};
            lumaUav.Format = DXGI_FORMAT_R8_UNORM;
            lumaUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(ng.vrsPrevLumaD3D12, nullptr, &lumaUav, vrsCpu(2u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC nullSriUav = {};
            nullSriUav.Format = DXGI_FORMAT_R8_UINT;
            nullSriUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(nullptr, nullptr, &nullSriUav, vrsCpu(3u));

            const float vrsManualExposure = std::isfinite(pktDisplayPolicy.manualExposure)
                ? std::clamp(pktDisplayPolicy.manualExposure, 0.25f, 8.0f)
                : 1.0f;
            U32 vrsManualExposureBits = 0u;
            std::memcpy(&vrsManualExposureBits, &vrsManualExposure, sizeof(vrsManualExposureBits));

            auto runVrsLumaDispatch = [&](ID3D12GraphicsCommandList* cl) {
                cl->SetComputeRootSignature(ng.vrsCsRootSig);
                cl->SetPipelineState(ng.vrsDownsampleLumaPso);
                const U32 vrsConsts[4] = {renderW, renderH, ng.vrsTileSize, vrsManualExposureBits};
                cl->SetComputeRoot32BitConstants(0u, 4u, vrsConsts, 0u);
                const D3D12_GPU_DESCRIPTOR_HANDLE vrsGpu = unifiedSvGpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedVrsOffset,
                    4u);
                cl->SetComputeRootDescriptorTable(1u, vrsGpu);
                cl->Dispatch((renderW + 7u) / 8u, (renderH + 7u) / 8u, 1u);
            };

            if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
            {
                using namespace firedodo_d3d12_render_graph;
                static thread_local FiredodoRenderGraph sVrsLumaRg{};
                sVrsLumaRg.reset();

                RgResourceDesc hdrDesc{};
                hdrDesc.name = "WorldHdrVrsLuma";
                hdrDesc.resource = st.directPresentWorldHdrD3D12;
                hdrDesc.initialAccess = RgResourceAccess::RenderTarget;
                hdrDesc.finalAccess = RgResourceAccess::RenderTarget;
                hdrDesc.isPersistentHistory = true;
                hdrDesc.isAliasEligible = false;
                const std::uint32_t rHdr = sVrsLumaRg.declareResource(hdrDesc);

                RgResourceDesc lumaDesc{};
                lumaDesc.name = "VrsPrevLuma";
                lumaDesc.resource = ng.vrsPrevLumaD3D12;
                lumaDesc.initialAccess = RgResourceAccess::ShaderReadCS;
                lumaDesc.finalAccess = RgResourceAccess::ShaderReadCS;
                lumaDesc.isPersistentHistory = true;
                lumaDesc.isAliasEligible = false;
                const std::uint32_t rLuma = sVrsLumaRg.declareResource(lumaDesc);

                RgPassAccess csAcc[3] = {
                    {rHdr, RgResourceAccess::ShaderReadCS},
                    {rLuma, RgResourceAccess::UnorderedAccess},
                    {0u, RgResourceAccess::Common}};
                RgPassAccess finAcc[3] = {
                    {rHdr, RgResourceAccess::RenderTarget},
                    {rLuma, RgResourceAccess::ShaderReadCS},
                    {0u, RgResourceAccess::Common}};
                U32 accCount = 2u;
                if (vrsExposureTex != nullptr)
                {
                    RgResourceDesc expDesc{};
                    expDesc.name = "VrsPostExposureHist";
                    expDesc.resource = vrsExposureTex;
                    expDesc.sizeBytes = 4u;
                    expDesc.initialAccess = RgResourceAccess::Common;
                    expDesc.finalAccess = RgResourceAccess::Common;
                    expDesc.isPersistentHistory = true;
                    expDesc.isAliasEligible = false;
                    const std::uint32_t rExp = sVrsLumaRg.declareResource(expDesc);
                    csAcc[2] = {rExp, RgResourceAccess::ShaderReadCS};
                    finAcc[2] = {rExp, RgResourceAccess::Common};
                    accCount = 3u;
                }
                auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                    (*static_cast<decltype(&runVrsLumaDispatch)>(raw))(cl);
                };
                const std::uint32_t pCs = sVrsLumaRg.addPass(
                    "Main_NativeVrsDownsamplePrevLuma", RgQueueKind::Direct, csAcc, accCount, tramp, &runVrsLumaDispatch);
                const std::uint32_t pFin = sVrsLumaRg.addPass(
                    "Main_NativeVrsDownsamplePrevLumaFinalize", RgQueueKind::Direct, finAcc, accCount, nullptr, nullptr);
                sVrsLumaRg.addDependency(pCs, pFin);
                if (sVrsLumaRg.compile(false))
                {
                    sVrsLumaRg.execute(
                        epilogueCmdList, false,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPostPresExec.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER toLumaCs[3] = {};
                toLumaCs[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toLumaCs[0].Transition = {
                    st.directPresentWorldHdrD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                toLumaCs[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toLumaCs[1].Transition = {
                    ng.vrsPrevLumaD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                UINT barCount = 2u;
                if (vrsExposureTex != nullptr)
                {
                    toLumaCs[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toLumaCs[2].Transition = {
                        vrsExposureTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                    barCount = 3u;
                }
                epilogueCmdList->ResourceBarrier(barCount, toLumaCs);

                runVrsLumaDispatch(epilogueCmdList);

                D3D12_RESOURCE_BARRIER postLumaCs[3] = {};
                postLumaCs[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postLumaCs[0].Transition = {
                    st.directPresentWorldHdrD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET};
                postLumaCs[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postLumaCs[1].Transition = {
                    ng.vrsPrevLumaD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                if (vrsExposureTex != nullptr)
                {
                    postLumaCs[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    postLumaCs[2].Transition = {
                        vrsExposureTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON};
                }
                epilogueCmdList->ResourceBarrier(barCount, postLumaCs);
            }
            ng.vrsPrevLumaValid = true;
        }
        if (!nativeTaaActiveThisFrame)
        {
            ng.nativeTaaHistoryValid = false;
        }
        else if (!dlssEvaluatedThisFrame &&
                 prepassTargetsReadyThisFrame &&
                 ng.directPresentVelocityD3D12 &&
                 st.directPresentWorldHdrD3D12 &&
                 st.directPresentWorldHdrUpscaledD3D12 &&
                 ensureDirectNativeTaaTargetsLocked(st, width, height) &&
                 ng.nativeTaaRootSig && ng.nativeTaaResolvePso &&
                 st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u)
        {
            D3D12ScopedPixEvent pixTaa(epilogueCmdList, L"Pass_NativeWorldTaaResolveHdr");
            const U32 prevHistIdx = ng.nativeTaaPingPongIdx & 1u;
            const U32 currHistIdx = prevHistIdx ^ 1u;
            ID3D12Resource* const prevHistTex = ng.nativeTaaHistoryD3D12[prevHistIdx];
            ID3D12Resource* const currHistTex = ng.nativeTaaHistoryD3D12[currHistIdx];
            auto taaCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedNativeTaaOffset,
                    localIdx);
            };
            D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv = {};
            hdrSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            hdrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            hdrSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(st.directPresentWorldHdrD3D12, &hdrSrv, taaCpu(0u));
            st.directPresentDevice->CreateShaderResourceView(prevHistTex, &hdrSrv, taaCpu(1u));

            D3D12_SHADER_RESOURCE_VIEW_DESC velSrv = {};
            velSrv.Format = DXGI_FORMAT_R16G16_FLOAT;
            velSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            velSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            velSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(ng.directPresentVelocityD3D12, &velSrv, taaCpu(2u));

            // R81 (B16): Bind scene depth (t3) for nearest-depth 3x3 velocity dilation and
            // alpha/particle reactive mask (t4) so hair/particles/water do not ghost in Native TAA/TAAU.
            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(st.directPresentDepthD3D12, &depthSrv, taaCpu(3u));

            D3D12_SHADER_RESOURCE_VIEW_DESC reactSrv = {};
            reactSrv.Format = DXGI_FORMAT_R8_UNORM;
            reactSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            reactSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            reactSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskTex, &reactSrv, taaCpu(4u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC upscaledHdrUav = {};
            upscaledHdrUav.Format = st.directPresentWorldHdrUpscaledD3D12->GetDesc().Format;
            upscaledHdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(
                st.directPresentWorldHdrUpscaledD3D12, nullptr, &upscaledHdrUav, taaCpu(5u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC hdrUav = {};
            hdrUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(currHistTex, nullptr, &hdrUav, taaCpu(6u));

            auto runTaaDispatch = [&](ID3D12GraphicsCommandList* cl) {
                cl->SetComputeRootSignature(ng.nativeTaaRootSig);
                cl->SetPipelineState(ng.nativeTaaResolvePso);
                struct NativeTaaConsts
                {
                    U32 outExtentX;
                    U32 outExtentY;
                    U32 renderExtentX;
                    U32 renderExtentY;
                    float motionScaleX;
                    float motionScaleY;
                    U32 resetHistory;
                    float blendAlpha;
                    float jitterUvX;
                    float jitterUvY;
                    U32 reverseZ;
                    U32 hasReactiveMask;
                };
                const bool renderExtentChanged =
                    (ng.nativeTaaLastRenderW != renderW || ng.nativeTaaLastRenderH != renderH);
                const U32 resetTaa =
                    (!ng.nativeTaaHistoryValid || !hasValidPrevCamRelHistory || renderExtentChanged) ? 1u : 0u;
                const bool isTaauScaled = (renderW != width || renderH != height);
                const NativeTaaConsts taaConsts = {
                    width,
                    height,
                    renderW,
                    renderH,
                    ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, renderW)),
                    ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, renderH)),
                    resetTaa,
                    isTaauScaled ? 0.12f : 0.14f,
                    frameJitterPixels[0] / std::max(1.0f, static_cast<float>(renderW)),
                    frameJitterPixels[1] / std::max(1.0f, static_cast<float>(renderH)),
                    reverseMainDepthPrepass ? 1u : 0u,
                    (ctx.reactiveMaskTex != nullptr) ? 1u : 0u};
                cl->SetComputeRoot32BitConstants(0u, 12u, &taaConsts, 0u);
                const D3D12_GPU_DESCRIPTOR_HANDLE taaGpu = unifiedSvGpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedNativeTaaOffset,
                    0u);
                cl->SetComputeRootDescriptorTable(1u, taaGpu);
                cl->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1u);
            };

            if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
            {
                using namespace firedodo_d3d12_render_graph;
                static thread_local FiredodoRenderGraph sTaaRg{};
                sTaaRg.reset();

                auto declTex = [&](const char* nm, ID3D12Resource* res, RgResourceAccess initA, RgResourceAccess finA) {
                    RgResourceDesc d{};
                    d.name = nm;
                    d.resource = res;
                    d.initialAccess = initA;
                    d.finalAccess = finA;
                    d.isPersistentHistory = true;
                    d.isAliasEligible = false;
                    return sTaaRg.declareResource(d);
                };
                const std::uint32_t rHdr = declTex(
                    "WorldHdrTaa", st.directPresentWorldHdrD3D12,
                    RgResourceAccess::RenderTarget, RgResourceAccess::RenderTarget);
                const std::uint32_t rUp = declTex(
                    "WorldHdrUpscaledTaa", st.directPresentWorldHdrUpscaledD3D12,
                    RgResourceAccess::RenderTarget, RgResourceAccess::RenderTarget);
                const std::uint32_t rHist = declTex(
                    "TaaCurrHistory", currHistTex,
                    RgResourceAccess::ShaderReadCS, RgResourceAccess::ShaderReadCS);
                const std::uint32_t rDepth = declTex(
                    "TaaSceneDepth", st.directPresentDepthD3D12,
                    RgResourceAccess::DepthWrite, RgResourceAccess::DepthWrite);

                RgPassAccess taaAcc[5] = {
                    {rHdr, RgResourceAccess::ShaderReadCS},
                    {rUp, RgResourceAccess::UnorderedAccess},
                    {rHist, RgResourceAccess::UnorderedAccess},
                    {rDepth, RgResourceAccess::ShaderReadCS},
                    {0u, RgResourceAccess::Common}};
                RgPassAccess finAcc[5] = {
                    {rHdr, RgResourceAccess::RenderTarget},
                    {rUp, RgResourceAccess::RenderTarget},
                    {rHist, RgResourceAccess::ShaderReadCS},
                    {rDepth, RgResourceAccess::DepthWrite},
                    {0u, RgResourceAccess::Common}};
                U32 taaAccN = 4u;
                if (ctx.reactiveMaskTex != nullptr)
                {
                    const std::uint32_t rReact = declTex(
                        "TaaReactiveMask", ctx.reactiveMaskTex,
                        RgResourceAccess::Common, RgResourceAccess::Common);
                    taaAcc[4] = {rReact, RgResourceAccess::ShaderReadCS};
                    finAcc[4] = {rReact, RgResourceAccess::Common};
                    taaAccN = 5u;
                }
                auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                    (*static_cast<decltype(&runTaaDispatch)>(raw))(cl);
                };
                const std::uint32_t pTaa = sTaaRg.addPass(
                    "Main_NativeWorldTaaResolveHdr", RgQueueKind::Direct, taaAcc, taaAccN, tramp, &runTaaDispatch);
                const std::uint32_t pFin = sTaaRg.addPass(
                    "Main_NativeWorldTaaResolveHdrFinalize", RgQueueKind::Direct, finAcc, taaAccN, nullptr, nullptr);
                sTaaRg.addDependency(pTaa, pFin);
                if (sTaaRg.compile(false))
                {
                    sTaaRg.execute(
                        epilogueCmdList, false,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPostPresExec.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER toTaa[5] = {};
                toTaa[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toTaa[0].Transition = {
                    st.directPresentWorldHdrD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                toTaa[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toTaa[1].Transition = {
                    st.directPresentWorldHdrUpscaledD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                toTaa[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toTaa[2].Transition = {
                    currHistTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                toTaa[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toTaa[3].Transition = {
                    st.directPresentDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                UINT taaBarCount = 4u;
                if (ctx.reactiveMaskTex != nullptr)
                {
                    toTaa[4].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toTaa[4].Transition = {
                        ctx.reactiveMaskTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                    taaBarCount = 5u;
                }
                epilogueCmdList->ResourceBarrier(taaBarCount, toTaa);

                runTaaDispatch(epilogueCmdList);

                D3D12_RESOURCE_BARRIER postTaa[5] = {};
                postTaa[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postTaa[0].Transition = {
                    st.directPresentWorldHdrD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET};
                postTaa[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postTaa[1].Transition = {
                    st.directPresentWorldHdrUpscaledD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RENDER_TARGET};
                postTaa[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postTaa[2].Transition = {
                    currHistTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
                postTaa[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postTaa[3].Transition = {
                    st.directPresentDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE};
                if (ctx.reactiveMaskTex != nullptr)
                {
                    postTaa[4].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    postTaa[4].Transition = {
                        ctx.reactiveMaskTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON};
                }
                epilogueCmdList->ResourceBarrier(taaBarCount, postTaa);
            }
            ng.nativeTaaLastRenderW = renderW;
            ng.nativeTaaLastRenderH = renderH;
            ng.nativeTaaPingPongIdx = currHistIdx;
            ng.nativeTaaHistoryValid = true;
            dlssEvaluatedThisFrame = true;
        }
        else
        {
            // R78 (C3): Invalidate TAA history whenever resolve preconditions fail so stale history is never reused.
            ng.nativeTaaHistoryValid = false;
        }
        (void)kPrepassReadBothForEpilogue;
        sLastFrameDlssEvaluated.store(dlssEvaluatedThisFrame, std::memory_order_relaxed);
        pruneInactiveDirectNativeNextGenTargetsLocked(st);

        // 1. World Post (DoF + Exposure + Bloom + Tonemap + FXAA/SMAA) -> st.directPresentTargetD3D12 (pure HUD-less SDR or HDR10 PQ!)
        if (hdrWorldColor && !zeroGlStartupOrDisconnected && st.directPresentWorldHdrD3D12)
        {
            ID3D12Resource* const postSrcHdr = dlssEvaluatedThisFrame
                ? st.directPresentWorldHdrUpscaledD3D12
                : st.directPresentWorldHdrD3D12;
            const U32 postSrcW = dlssEvaluatedThisFrame ? width : renderW;
            const U32 postSrcH = dlssEvaluatedThisFrame ? height : renderH;

            // Weather Phase 2/3 (Live-test fix 2026-12-13 #2 & #3): Render GPU Rain/Snow/Sleet/Blizzard
            // directly into the post-DLSS/TAA full-res linear HDR target with software world-depth test
            // and 512x512 top-down Shelter Map occlusion so DLSS-RR / DLSS SR / Native TAA never erase
            // moving rain or snow streaks during walking, flying, or camera panning.
            if (!ctx.frameCubeSnapshotFlag && st.directPresentDepthD3D12 != nullptr)
            {
                const auto weatherSnapPost = firedodo_weather::readGlobalWeatherSnapshot();
                if (weatherSnapPost.hasPrecipitation() || weatherSnapPost.hasActiveLightningBolt())
                {
                    const bool useUpscaledRtv =
                        (dlssEvaluatedThisFrame &&
                         st.directPresentWorldHdrUpscaledD3D12 != nullptr &&
                         ctx.worldHdrUpscaledRtv.ptr != 0u);
                    const D3D12_CPU_DESCRIPTOR_HANDLE precipRtv =
                        useUpscaledRtv ? ctx.worldHdrUpscaledRtv : ctx.worldHdrRtv;
                    const DXGI_FORMAT precipRtvFormat =
                        useUpscaledRtv
                            ? st.directPresentWorldHdrUpscaledD3D12->GetDesc().Format
                            : st.directPresentWorldHdrD3D12->GetDesc().Format;
                    if (precipRtv.ptr != 0u)
                    {
                        D3D12ScopedPixEvent pixPrecip(epilogueCmdList, L"Pass_WeatherPrecipitationPostDlssHdr");
                        const DirectNativeWeatherPrecipContext precipCtx{
                            st, ng, perf, epilogueCmdList,
                            precipRtv, st.directPresentDepthD3D12,
                            postSrcW, postSrcH, slot,
                            dlssEvaluatedThisFrame ? ctx.unjitteredViewProj : ctx.rasterViewProj,
                            ctx.pktCamOrigin, ng.prevCameraDelta,
                            ctx.pktEepSunColor, ctx.pktEepHorizonHaze,
                            weatherSnapPost,
                            static_cast<U32>(ctx.pktFrameIndex),
                            reverseMainDepthPrepass,
                            precipRtvFormat};
                        (void)recordDirectNativeWeatherPrecipPassLocked(precipCtx);
                    }
                }
            }

            D3D12ScopedPixEvent pixPost(epilogueCmdList, L"Pass_NativeWorldExposureAndTonemap");
            CutoverDisplayAndExposurePolicy effectivePostPolicy = pktDisplayPolicy;
            if (pktNoPost)
            {
                effectivePostPolicy.noPost = true;
            }
            if (!effectivePostPolicy.bloomEnabled && pktBloomEnabled && pktBloomIntensity > 1e-4f)
            {
                effectivePostPolicy.bloomEnabled = true;
                effectivePostPolicy.bloomIntensity = pktBloomIntensity;
                effectivePostPolicy.bloomThreshold = pktBloomThreshold;
                effectivePostPolicy.bloomKnee = pktBloomKnee;
                effectivePostPolicy.bloomIterations = pktBloomIterations;
            }
            if (!effectivePostPolicy.dofEnabled && pktDofEnabled)
            {
                effectivePostPolicy.dofEnabled = true;
                effectivePostPolicy.dofFocusDistance = pktDofFocusDistance;
                effectivePostPolicy.dofFNumber = pktDofFNumber;
                effectivePostPolicy.dofFocalLengthMm = pktDofFocalLengthMm;
                effectivePostPolicy.dofMaxCoCPixels = pktDofMaxCoCPixels;
                effectivePostPolicy.dofFovRadians = pktDofFovRadians;
            }
            if (effectivePostPolicy.fsaaMode == 0u && pktFsaaMode != 0u)
            {
                effectivePostPolicy.fsaaMode = pktFsaaMode;
            }
            // R79 (C1): If DLSS was requested (FSAA=3) but did not evaluate (unsupported/init failure)
            // and Native TAA did not run, fall back cleanly to SMAA instead of leaving the image with no AA.
            if (effectivePostPolicy.fsaaMode == 0u &&
                !dlssEvaluatedThisFrame &&
                pktSettings.renderFsaaType == 3u &&
                pktSettings.renderDlssMode > 0u)
            {
                effectivePostPolicy.fsaaMode = 2u;
            }
            // R78 (A1): Keep user/preset CAS sharpness active after DLSS SR/RR; world_post_engine already
            // sets appliedFsaaMode=0 when DLSS evaluated so only CAS runs on the tonemapped upscaled image.
            (void)realDlssSrOrRrEvaluated;
            const bool effectivePostPolicyReady =
                pktDisplayPolicyReady ||
                effectivePostPolicy.noPost ||
                effectivePostPolicy.bloomEnabled ||
                effectivePostPolicy.dofEnabled ||
                effectivePostPolicy.fsaaMode > 0u ||
                effectivePostPolicy.casSharpness > 1e-3f;
            const auto tEpPost0 = ctx.periodicCollectorActive ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (!nativeWorldPostEngine().record(
                    st.directPresentDevice,
                    epilogueCmdList,
                    slot,
                    width,
                    height,
                    postSrcHdr,
                    fmt,
                    rtv,
                    effectivePostPolicy,
                    effectivePostPolicyReady,
                    hdr10ActiveThisFrame,
                    effectiveHdrPaperWhiteNits,
                    st.directPresentHdrPeakNits,
                    st.directPresentHdrMaxFullFrameNits,
                    perf,
                    postSrcW,
                    postSrcH,
                    st.directPresentDepthD3D12,
                    renderW,
                    renderH,
                    frameCamNearZ,
                    frameCamFarZ,
                    reverseMainDepthPrepass,
                    dlssEvaluatedThisFrame,
                    st.directPresentWorldHdrD3D12))
            {
                epilogueCmdList->ClearRenderTargetView(rtv, kZeroGlStartupClear, 0u, nullptr);
            }
            if (ctx.periodicCollectorActive)
            {
                perf.cpuEpiloguePostMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tEpPost0).count();
            }
        }
        else
        {
            ng.wave2bBloomActiveLastFrame.store(0u, std::memory_order_relaxed);
            ng.wave2bBloomPassesLastFrame.store(0u, std::memory_order_relaxed);
            ng.wave2bBloomIntensityLastFrame.store(0.0f, std::memory_order_relaxed);
            ng.wave3cDofActiveLastFrame.store(0u, std::memory_order_relaxed);
            ng.wave3cDofFocusDistLastFrame.store(0.0f, std::memory_order_relaxed);
            ng.wave3cDofMaxCoCLastFrame.store(0.0f, std::memory_order_relaxed);
            ng.wave3cNoPostActiveLastFrame.store(0u, std::memory_order_relaxed);
            ng.wave3cFsaaModeLastFrame.store(0u, std::memory_order_relaxed);
        }
    }

    void recordDirectNativeDisplayCompositeAndSwapCopyLocked(
        const DirectNativeDisplayCompositeContext& ctx) noexcept
    {
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        D3D12FramePerfStats& perf = ctx.perf;
        ID3D12GraphicsCommandList* const epilogueCmdList = ctx.epilogueCmdList;
        ID3D12Resource* const swapChainBackBuffer = ctx.swapChainBackBuffer;
        const D3D12_CPU_DESCRIPTOR_HANDLE compositeRtv = ctx.compositeRtv;
        const DXGI_FORMAT fmt = ctx.fmt;
        const DXGI_FORMAT scBackBufferFmt = ctx.scBackBufferFmt;
        const U32 slot = ctx.slot;
        const U32 width = ctx.width;
        const U32 height = ctx.height;
        const bool frameSnapshotFlag = ctx.frameSnapshotFlag;
        const bool frameCubeSnapshotFlag = ctx.frameCubeSnapshotFlag;
        const bool hdr10ActiveThisFrame = ctx.hdr10ActiveThisFrame;
        const bool sdrWorldColor = ctx.sdrWorldColor;
        const float effectiveHdrPaperWhiteNits = ctx.effectiveHdrPaperWhiteNits;

        const bool directSwapChainComposite =
            (swapChainBackBuffer != nullptr &&
             !firedodoIsNativeD3D12StreamlineFrameGenActive() &&
             !frameSnapshotFlag &&
             !frameCubeSnapshotFlag &&
             scBackBufferFmt == fmt);
        sLastFrameDirectSwapChainComposite.store(directSwapChainComposite, std::memory_order_relaxed);

        // 3. Display Composite: HUD-less st.directPresentTargetD3D12 + Premult UI st.directPresentUiLayerD3D12
        //    -> Directly into swapChainBackBuffer when eligible, else st.directPresentCompositeD3D12
        D3D12_CPU_DESCRIPTOR_HANDLE activeCompositeRtv = compositeRtv;
        if (directSwapChainComposite)
        {
            activeCompositeRtv = st.directPresentRtvHeap->GetCPUDescriptorHandleForHeapStart();
            activeCompositeRtv.ptr += static_cast<SIZE_T>(4u) *
                st.directPresentDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            D3D12_RENDER_TARGET_VIEW_DESC scRtvDesc = {};
            scRtvDesc.Format = fmt;
            scRtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            scRtvDesc.Texture2D.MipSlice = 0u;
            scRtvDesc.Texture2D.PlaneSlice = 0u;
            st.directPresentDevice->CreateRenderTargetView(swapChainBackBuffer, &scRtvDesc, activeCompositeRtv);
        }

        auto runDisplayCompositePass = [&](ID3D12GraphicsCommandList* cl) {
            D3D12ScopedPixEvent pixComp(cl, L"Pass_DisplayComposite");
            const DXGI_FORMAT hudlessSrvFmt = sdrWorldColor ? DXGI_FORMAT_R8G8B8A8_UNORM : fmt;
            const auto tEpComp0 = ctx.periodicCollectorActive ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (!nativeWorldPostEngine().recordDisplayComposite(
                    st.directPresentDevice,
                    cl,
                    slot,
                    width,
                    height,
                    st.directPresentTargetD3D12,
                    hudlessSrvFmt,
                    st.directPresentUiLayerD3D12,
                    fmt,
                    activeCompositeRtv,
                    hdr10ActiveThisFrame,
                    effectiveHdrPaperWhiteNits,
                    st.directPresentHdrPeakNits,
                    st.directPresentHdrMaxFullFrameNits,
                    perf))
            {
                cl->ClearRenderTargetView(activeCompositeRtv, kZeroGlStartupClear, 0u, nullptr);
            }
            if (ctx.periodicCollectorActive)
            {
                perf.cpuEpilogueCompositeMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tEpComp0).count();
            }
            if (st.directPresentSrvHeap && st.directPresentRootSig)
            {
                cl->SetGraphicsRootSignature(st.directPresentRootSig);
            }
        };

        auto runSwapChainCopyPass = [&](ID3D12GraphicsCommandList* cl) {
            D3D12ScopedPixEvent pixCopyScope(cl, L"Pass_SwapChainCopy");
            cl->CopyResource(swapChainBackBuffer, st.directPresentCompositeD3D12);
        };

        if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
        {
            using namespace firedodo_d3d12_render_graph;
            static thread_local FiredodoRenderGraph sDispCompRg{};
            sDispCompRg.reset();

            auto declTex = [&](const char* nm, ID3D12Resource* res, RgResourceAccess initA, RgResourceAccess finA) {
                RgResourceDesc d{};
                d.name = nm;
                d.resource = res;
                d.initialAccess = initA;
                d.finalAccess = finA;
                d.isPersistentHistory = true;
                d.isAliasEligible = false;
                return sDispCompRg.declareResource(d);
            };

            const std::uint32_t rWorld = declTex(
                "DisplayWorldTarget", st.directPresentTargetD3D12,
                RgResourceAccess::RenderTarget, RgResourceAccess::Common);
            const std::uint32_t rUi = declTex(
                "DisplayUiLayer", st.directPresentUiLayerD3D12,
                RgResourceAccess::RenderTarget, RgResourceAccess::ShaderReadAll);

            auto tComp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runDisplayCompositePass)>(raw))(cl);
            };
            auto tCopy = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runSwapChainCopyPass)>(raw))(cl);
            };

            std::uint64_t rgPassCount = 2u;
            if (directSwapChainComposite)
            {
                const std::uint32_t rBack = declTex(
                    "DisplaySwapChainBack", swapChainBackBuffer,
                    RgResourceAccess::Present, RgResourceAccess::Present);
                const RgPassAccess compAcc[3] = {
                    {rWorld, RgResourceAccess::ShaderReadPS},
                    {rUi, RgResourceAccess::ShaderReadAll},
                    {rBack, RgResourceAccess::RenderTarget}};
                const RgPassAccess finAcc[2] = {
                    {rBack, RgResourceAccess::Present},
                    {rWorld, RgResourceAccess::Common}};
                const std::uint32_t pComp = sDispCompRg.addPass(
                    "Main_DisplayComposite", RgQueueKind::Direct, compAcc, 3u, tComp, &runDisplayCompositePass);
                const std::uint32_t pFin = sDispCompRg.addPass(
                    "Main_DisplayFinalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
                sDispCompRg.addDependency(pComp, pFin);
            }
            else if (swapChainBackBuffer)
            {
                const std::uint32_t rComp = declTex(
                    "DisplayCompositeTarget", st.directPresentCompositeD3D12,
                    RgResourceAccess::Common, RgResourceAccess::Common);
                const std::uint32_t rBack = declTex(
                    "DisplaySwapChainBack", swapChainBackBuffer,
                    RgResourceAccess::Present, RgResourceAccess::Present);
                const RgPassAccess compAcc[3] = {
                    {rWorld, RgResourceAccess::ShaderReadPS},
                    {rUi, RgResourceAccess::ShaderReadAll},
                    {rComp, RgResourceAccess::RenderTarget}};
                const RgPassAccess copyAcc[3] = {
                    {rBack, RgResourceAccess::CopyDst},
                    {rComp, RgResourceAccess::CopySrc},
                    {rWorld, RgResourceAccess::Common}};
                const RgPassAccess finAcc[2] = {
                    {rBack, RgResourceAccess::Present},
                    {rComp, RgResourceAccess::Common}};
                const std::uint32_t pComp = sDispCompRg.addPass(
                    "Main_DisplayComposite", RgQueueKind::Direct, compAcc, 3u, tComp, &runDisplayCompositePass);
                const std::uint32_t pCopy = sDispCompRg.addPass(
                    "Main_DisplaySwapChainCopy", RgQueueKind::Direct, copyAcc, 3u, tCopy, &runSwapChainCopyPass);
                const std::uint32_t pFin = sDispCompRg.addPass(
                    "Main_DisplayFinalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
                sDispCompRg.addDependency(pComp, pCopy);
                sDispCompRg.addDependency(pCopy, pFin);
                rgPassCount = 3u;
            }
            else
            {
                const std::uint32_t rComp = declTex(
                    "DisplayCompositeTarget", st.directPresentCompositeD3D12,
                    RgResourceAccess::Common, RgResourceAccess::Common);
                const RgPassAccess compAcc[3] = {
                    {rWorld, RgResourceAccess::ShaderReadPS},
                    {rUi, RgResourceAccess::ShaderReadAll},
                    {rComp, RgResourceAccess::RenderTarget}};
                const RgPassAccess finAcc[2] = {
                    {rComp, RgResourceAccess::Common},
                    {rWorld, RgResourceAccess::Common}};
                const std::uint32_t pComp = sDispCompRg.addPass(
                    "Main_DisplayComposite", RgQueueKind::Direct, compAcc, 3u, tComp, &runDisplayCompositePass);
                const std::uint32_t pFin = sDispCompRg.addPass(
                    "Main_DisplayFinalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
                sDispCompRg.addDependency(pComp, pFin);
            }

            if (sDispCompRg.compile(false))
            {
                sDispCompRg.execute(
                    epilogueCmdList, false,
                    &perf.resourceBarrierCalls,
                    &perf.resourceTransitionsCount);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPostPresExec.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(rgPassCount, std::memory_order_relaxed);
            }
        }
        else
        {
            D3D12_RESOURCE_BARRIER compInBars[3] = {};
            compInBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            compInBars[0].Transition.pResource = st.directPresentTargetD3D12;
            compInBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            compInBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            compInBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            compInBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            compInBars[1].Transition.pResource = st.directPresentUiLayerD3D12;
            compInBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            compInBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            compInBars[1].Transition.StateAfter =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            compInBars[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            compInBars[2].Transition.pResource =
                directSwapChainComposite ? swapChainBackBuffer : st.directPresentCompositeD3D12;
            compInBars[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            compInBars[2].Transition.StateBefore =
                directSwapChainComposite ? D3D12_RESOURCE_STATE_PRESENT : D3D12_RESOURCE_STATE_COMMON;
            compInBars[2].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

            epilogueCmdList->ResourceBarrier(3u, compInBars);
            perf.resourceBarrierCalls += 1u;
            perf.resourceTransitionsCount += 3u;

            runDisplayCompositePass(epilogueCmdList);

            if (directSwapChainComposite)
            {
                D3D12_RESOURCE_BARRIER directDoneBars[2] = {};
                directDoneBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                directDoneBars[0].Transition.pResource = swapChainBackBuffer;
                directDoneBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                directDoneBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                directDoneBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;

                directDoneBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                directDoneBars[1].Transition.pResource = st.directPresentTargetD3D12;
                directDoneBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                directDoneBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                directDoneBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;

                epilogueCmdList->ResourceBarrier(2u, directDoneBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;
            }
            else if (swapChainBackBuffer)
            {
                D3D12_RESOURCE_BARRIER copyBars[3] = {};
                copyBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                copyBars[0].Transition.pResource = swapChainBackBuffer;
                copyBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                copyBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
                copyBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;

                copyBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                copyBars[1].Transition.pResource = st.directPresentCompositeD3D12;
                copyBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                copyBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                copyBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

                copyBars[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                copyBars[2].Transition.pResource = st.directPresentTargetD3D12;
                copyBars[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                copyBars[2].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                copyBars[2].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;

                epilogueCmdList->ResourceBarrier(3u, copyBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 3u;

                runSwapChainCopyPass(epilogueCmdList);

                D3D12_RESOURCE_BARRIER copyDoneBars[2] = {};
                copyDoneBars[0] = copyBars[0];
                copyDoneBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                copyDoneBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
                copyDoneBars[1] = copyBars[1];
                copyDoneBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                copyDoneBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                epilogueCmdList->ResourceBarrier(2u, copyDoneBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;
            }
            else
            {
                D3D12_RESOURCE_BARRIER outToCommon[2] = {};
                outToCommon[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                outToCommon[0].Transition.pResource = st.directPresentCompositeD3D12;
                outToCommon[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                outToCommon[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                outToCommon[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;

                outToCommon[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                outToCommon[1].Transition.pResource = st.directPresentTargetD3D12;
                outToCommon[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                outToCommon[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                outToCommon[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;

                epilogueCmdList->ResourceBarrier(2u, outToCommon);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;
            }
        }
    }
} // namespace firedodo_d3d12_cutover
