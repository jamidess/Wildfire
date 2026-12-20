// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_post_and_present.cpp
 * @brief DXR Denoise/Composite, VRS Luma Downsample, Native TAA, World Post, and Display Composite / SwapChain Copy (M3b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_pass_post_and_present_internal.h"
#include "firedodo_fsr3_runtime.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_world_post_engine_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"
#include "firedodo_d3d12_weather_precip.h"
#include <algorithm>
#include <chrono>

extern bool firedodoIsNativeD3D12StreamlineFrameGenActive() noexcept;
extern void firedodoQueryDirectNativeDxrSunRadianceRgb(float outRgb[3]) noexcept;
extern bool firedodoQueryCurrentFrameWaterRtHalfValid() noexcept;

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

                // Phase 1 (F3): Single unified RR decision — when DLSS-RR runs, skip ALL 8 hand-denoiser
                // passes (specular + diffuse) and feed raw reflection + pre-modulated diffuse GI directly
                // into PSDxrHdrComposite. Reset hand-denoiser history so falling back starts clean.
                ID3D12Resource* compositeDiffGiTex = nullptr;
                bool compositeDiffGiIsScratch = false;
                ID3D12Resource* validRawDiffGiTex = nullptr;
                if (ctx.dxrDiffGiTex != nullptr)
                {
                    const D3D12_RESOURCE_DESC dgDesc = ctx.dxrDiffGiTex->GetDesc();
                    if (dgDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                        dgDesc.Width == static_cast<UINT64>(renderW) &&
                        dgDesc.Height == renderH)
                    {
                        validRawDiffGiTex = ctx.dxrDiffGiTex;
                    }
                }
                const U32 activeTierForHist = firedodoGetActiveDxrQualityTier();
                const bool hasDiffGiNow = (validRawDiffGiTex != nullptr);
                if (ctx.skipHandDenoiseForDlssRr)
                {
                    ng.dxrDenoiseHistoryValid = false;
                    ng.dxrDenoiseLastHadDiffGi = false;
                    ng.dxrDenoiseLastQualityTier = activeTierForHist;
                    compositeSrcTex = dxrReflTex;
                    compositeSrcRestState = D3D12_RESOURCE_STATE_COMMON;
                    compositeDiffGiTex = validRawDiffGiTex;
                    compositeDiffGiIsScratch = false;
                }
                else
                {
                    if (ng.dxrDenoiseLastHadDiffGi != hasDiffGiNow ||
                        ng.dxrDenoiseLastQualityTier != activeTierForHist)
                    {
                        ng.dxrDenoiseHistoryValid = false;
                    }
                    ng.dxrDenoiseLastHadDiffGi = hasDiffGiNow;
                    ng.dxrDenoiseLastQualityTier = activeTierForHist;
                }
                if (!ctx.skipHandDenoiseForDlssRr &&
                    prepassTargetsReadyThisFrame &&
                    thinGBufForComp != nullptr &&
                    ng.directPresentVelocityD3D12 != nullptr &&
                    st.directPresentDepthD3D12 != nullptr &&
                    ensureDirectNativeDxrDenoiseReadyLocked(st, renderW, renderH) &&
                    ng.dxrDenoiseRootSig && ng.dxrDenoiseTemporalPso && ng.dxrDenoiseAtrousPso &&
                    st.directPresentSrvHeap && st.directPresentSrvDescriptorSize != 0u &&
                    ng.dxrDenoiseHistoryD3D12[0] && ng.dxrDenoiseHistoryD3D12[1] &&
                    ng.dxrSpecFastHistD3D12[0] && ng.dxrSpecFastHistD3D12[1] &&
                    ng.dxrSpecMomentsD3D12[0] && ng.dxrSpecMomentsD3D12[1] &&
                    ng.dxrDiffHistoryD3D12[0] && ng.dxrDiffHistoryD3D12[1] &&
                    ng.dxrDiffFastHistD3D12[0] && ng.dxrDiffFastHistD3D12[1] &&
                    ng.dxrDiffMomentsD3D12[0] && ng.dxrDiffMomentsD3D12[1] &&
                    ng.dxrDenoiseVarScratchD3D12[0] && ng.dxrDenoiseVarScratchD3D12[1] &&
                    ng.dxrDiffOutScratch_D3D12 &&
                    ng.dxrDenoiseLinDepthD3D12[0] && ng.dxrDenoiseLinDepthD3D12[1] &&
                    ng.dxrDenoiseScratchA_D3D12 && ng.dxrDenoiseScratchB_D3D12)
                {
                    D3D12ScopedPixEvent pixDxrDenoise(epilogueCmdList, L"Pass_ReblurSplitDenoiseDxrSpecAndDiffGi");
                    if (st.directPresentTimestampQueryHeap)
                    {
                        epilogueCmdList->EndQuery(
                            st.directPresentTimestampQueryHeap,
                            D3D12_QUERY_TYPE_TIMESTAMP,
                            slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 24u);
                        noteDirectNativeTimestampMask(st, slot, 1u << 24u);
                    }
                    const U32 prevIdx = ng.dxrDenoisePingPongIdx & 1u;
                    const U32 curIdx = prevIdx ^ 1u;
                    ID3D12Resource* const prevSpecHist = ng.dxrDenoiseHistoryD3D12[prevIdx];
                    ID3D12Resource* const curSpecHist  = ng.dxrDenoiseHistoryD3D12[curIdx];
                    ID3D12Resource* const prevSpecFast = ng.dxrSpecFastHistD3D12[prevIdx];
                    ID3D12Resource* const curSpecFast  = ng.dxrSpecFastHistD3D12[curIdx];
                    ID3D12Resource* const prevSpecMom  = ng.dxrSpecMomentsD3D12[prevIdx];
                    ID3D12Resource* const curSpecMom   = ng.dxrSpecMomentsD3D12[curIdx];
                    ID3D12Resource* const prevDiffHist = ng.dxrDiffHistoryD3D12[prevIdx];
                    ID3D12Resource* const curDiffHist  = ng.dxrDiffHistoryD3D12[curIdx];
                    ID3D12Resource* const prevDiffFast = ng.dxrDiffFastHistD3D12[prevIdx];
                    ID3D12Resource* const curDiffFast  = ng.dxrDiffFastHistD3D12[curIdx];
                    ID3D12Resource* const prevDiffMom  = ng.dxrDiffMomentsD3D12[prevIdx];
                    ID3D12Resource* const curDiffMom   = ng.dxrDiffMomentsD3D12[curIdx];
                    ID3D12Resource* const varScratch0  = ng.dxrDenoiseVarScratchD3D12[0];
                    ID3D12Resource* const varScratch1  = ng.dxrDenoiseVarScratchD3D12[1];
                    ID3D12Resource* const prevLinDepthTex = ng.dxrDenoiseLinDepthD3D12[prevIdx];
                    ID3D12Resource* const curLinDepthTex  = ng.dxrDenoiseLinDepthD3D12[curIdx];

                    static constexpr U32 kDnSetStride = 15u; // 11 SRVs (t0..t10) + 4 UAVs (u0..u3)
                    auto dnCpu = [&](U32 setIdx, U32 descIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                        return unifiedSvCpuHandle(
                            st.directPresentSrvHeap,
                            st.directPresentSrvDescriptorSize,
                            slot,
                            kUnifiedPostPassesBase + kUnifiedDxrDenoiseOffset,
                            setIdx * kDnSetStride + descIdx);
                    };
                    auto dnGpu = [&](U32 setIdx) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
                        return unifiedSvGpuHandle(
                            st.directPresentSrvHeap,
                            st.directPresentSrvDescriptorSize,
                            slot,
                            kUnifiedPostPassesBase + kUnifiedDxrDenoiseOffset,
                            setIdx * kDnSetStride);
                    };

                    D3D12_SHADER_RESOURCE_VIEW_DESC colorSrv = {};
                    colorSrv.Format = reflFmt;
                    colorSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    colorSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    colorSrv.Texture2D.MipLevels = 1u;

                    D3D12_SHADER_RESOURCE_VIEW_DESC rgba16Srv = colorSrv;
                    rgba16Srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

                    D3D12_SHADER_RESOURCE_VIEW_DESC gbufDnSrv = colorSrv;
                    gbufDnSrv.Format = thinCompFmt;

                    D3D12_SHADER_RESOURCE_VIEW_DESC r32Srv = colorSrv;
                    r32Srv.Format = DXGI_FORMAT_R32_FLOAT;

                    D3D12_SHADER_RESOURCE_VIEW_DESC r16Srv = colorSrv;
                    r16Srv.Format = DXGI_FORMAT_R16_FLOAT;

                    D3D12_SHADER_RESOURCE_VIEW_DESC rg16Srv = colorSrv;
                    rg16Srv.Format = DXGI_FORMAT_R16G16_FLOAT;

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

                    ID3D12Resource* validDiffGiTex = nullptr;
                    if (ctx.dxrDiffGiTex != nullptr)
                    {
                        const D3D12_RESOURCE_DESC dgDesc = ctx.dxrDiffGiTex->GetDesc();
                        if (dgDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                            dgDesc.Width == static_cast<UINT64>(renderW) &&
                            dgDesc.Height == renderH)
                        {
                            validDiffGiTex = ctx.dxrDiffGiTex;
                        }
                    }

                    const bool hasRrGuides =
                        ng.rrDiffuseAlbedoD3D12 != nullptr &&
                        ng.rrSpecularAlbedoD3D12 != nullptr &&
                        ng.rrGuideTargetsWidth == renderW &&
                        ng.rrGuideTargetsHeight == renderH;
                    ID3D12Resource* const rrSpecGuide = hasRrGuides ? ng.rrSpecularAlbedoD3D12 : nullptr;
                    ID3D12Resource* const rrDiffGuide = hasRrGuides ? ng.rrDiffuseAlbedoD3D12 : nullptr;
                    ID3D12Resource* const rrHitDistR16 =
                        (hasRrGuides && ng.rrHitDistanceD3D12 != nullptr) ? ng.rrHitDistanceD3D12 : nullptr;

                    D3D12_UNORDERED_ACCESS_VIEW_DESC rgba16Uav = {};
                    rgba16Uav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    rgba16Uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

                    D3D12_UNORDERED_ACCESS_VIEW_DESC r32Uav = rgba16Uav;
                    r32Uav.Format = DXGI_FORMAT_R32_FLOAT;

                    D3D12_UNORDERED_ACCESS_VIEW_DESC rg16Uav = rgba16Uav;
                    rg16Uav.Format = DXGI_FORMAT_R16G16_FLOAT;

                    auto writeDnSet = [&](
                        U32 setIdx,
                        ID3D12Resource* s0, const D3D12_SHADER_RESOURCE_VIEW_DESC& s0Desc,
                        ID3D12Resource* s1, ID3D12Resource* s2, ID3D12Resource* s3,
                        ID3D12Resource* s4, ID3D12Resource* s5, ID3D12Resource* s6,
                        ID3D12Resource* s7, ID3D12Resource* s8, ID3D12Resource* s9, ID3D12Resource* s10,
                        ID3D12Resource* u0, ID3D12Resource* u1, ID3D12Resource* u2, ID3D12Resource* u3) noexcept
                    {
                        st.directPresentDevice->CreateShaderResourceView(s0, &s0Desc, dnCpu(setIdx, 0u));
                        st.directPresentDevice->CreateShaderResourceView(s1, &gbufDnSrv, dnCpu(setIdx, 1u));
                        st.directPresentDevice->CreateShaderResourceView(s2, &r32Srv, dnCpu(setIdx, 2u));
                        st.directPresentDevice->CreateShaderResourceView(s3, &velSrv, dnCpu(setIdx, 3u));
                        st.directPresentDevice->CreateShaderResourceView(s4, &rgba16Srv, dnCpu(setIdx, 4u));
                        st.directPresentDevice->CreateShaderResourceView(s5, &r32Srv, dnCpu(setIdx, 5u));
                        st.directPresentDevice->CreateShaderResourceView(s6, &hitDistSrv, dnCpu(setIdx, 6u));
                        st.directPresentDevice->CreateShaderResourceView(s7, &rgba16Srv, dnCpu(setIdx, 7u));
                        st.directPresentDevice->CreateShaderResourceView(s8, &rg16Srv, dnCpu(setIdx, 8u));
                        st.directPresentDevice->CreateShaderResourceView(s9, &rgba16Srv, dnCpu(setIdx, 9u));
                        st.directPresentDevice->CreateShaderResourceView(s10, &r16Srv, dnCpu(setIdx, 10u));
                        st.directPresentDevice->CreateUnorderedAccessView(u0, nullptr, &rgba16Uav, dnCpu(setIdx, 11u));
                        st.directPresentDevice->CreateUnorderedAccessView(u1, nullptr, &r32Uav, dnCpu(setIdx, 12u));
                        st.directPresentDevice->CreateUnorderedAccessView(u2, nullptr, &rgba16Uav, dnCpu(setIdx, 13u));
                        st.directPresentDevice->CreateUnorderedAccessView(u3, nullptr, &rg16Uav, dnCpu(setIdx, 14u));
                    };

                    // Phase 2 (F2): Use pre-alpha opaque(+mirror-glass) depth snapshot whenever valid.
                    const bool useOpaqueDepthForDenoise =
                        st.waterOpaqueShoreDepthValidThisFrame &&
                        (st.waterOpaqueShoreDepthD3D12 != nullptr) &&
                        (st.waterOpaqueShoreDepthWidth == renderW) &&
                        (st.waterOpaqueShoreDepthHeight == renderH);
                    ID3D12Resource* const denoiseDepthRes = useOpaqueDepthForDenoise
                        ? st.waterOpaqueShoreDepthD3D12
                        : st.directPresentDepthD3D12;
                    const D3D12_RESOURCE_STATES denoiseDepthSteady = useOpaqueDepthForDenoise
                        ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
                        : D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    // Set 0: Specular Temporal (dxrReflTex -> curSpecHist, curLinDepth, curSpecFast, curSpecMom)
                    writeDnSet(0u,
                        dxrReflTex, colorSrv, thinGBufForComp, denoiseDepthRes, ng.directPresentVelocityD3D12,
                        prevSpecHist, prevLinDepthTex, validHitDistTex, prevSpecFast, prevSpecMom, rrSpecGuide, rrHitDistR16,
                        curSpecHist, curLinDepthTex, curSpecFast, curSpecMom);

                    // Set 1: Specular Atrous step=1 (curSpecHist -> ScratchA, curSpecMom -> varScratch0)
                    writeDnSet(1u,
                        curSpecHist, rgba16Srv, thinGBufForComp, curLinDepthTex, nullptr,
                        nullptr, nullptr, validHitDistTex, curSpecFast, curSpecMom, nullptr, rrHitDistR16,
                        ng.dxrDenoiseScratchA_D3D12, nullptr, nullptr, varScratch0);

                    // Set 2: Specular Atrous step=2 (ScratchA -> ScratchB, varScratch0 -> varScratch1)
                    writeDnSet(2u,
                        ng.dxrDenoiseScratchA_D3D12, rgba16Srv, thinGBufForComp, curLinDepthTex, nullptr,
                        nullptr, nullptr, validHitDistTex, curSpecFast, varScratch0, nullptr, rrHitDistR16,
                        ng.dxrDenoiseScratchB_D3D12, nullptr, nullptr, varScratch1);

                    // Set 3: Specular Atrous step=4 + Remodulate (ScratchB -> ScratchA, reads varScratch1 & rrSpecGuide)
                    writeDnSet(3u,
                        ng.dxrDenoiseScratchB_D3D12, rgba16Srv, thinGBufForComp, curLinDepthTex, nullptr,
                        nullptr, nullptr, validHitDistTex, curSpecFast, varScratch1, rrSpecGuide, rrHitDistR16,
                        ng.dxrDenoiseScratchA_D3D12, nullptr, nullptr, nullptr);

                    if (validDiffGiTex != nullptr)
                    {
                        // Set 4: Diffuse GI Temporal (validDiffGiTex -> curDiffHist, curDiffFast, curDiffMom)
                        writeDnSet(4u,
                            validDiffGiTex, rgba16Srv, thinGBufForComp, denoiseDepthRes, ng.directPresentVelocityD3D12,
                            prevDiffHist, prevLinDepthTex, nullptr, prevDiffFast, prevDiffMom, rrDiffGuide, nullptr,
                            curDiffHist, nullptr, curDiffFast, curDiffMom);

                        // Set 5: Diffuse GI Atrous step=1 (curDiffHist -> dxrDiffOutScratch, curDiffMom -> varScratch0)
                        writeDnSet(5u,
                            curDiffHist, rgba16Srv, thinGBufForComp, curLinDepthTex, nullptr,
                            nullptr, nullptr, nullptr, curDiffFast, curDiffMom, nullptr, nullptr,
                            ng.dxrDiffOutScratch_D3D12, nullptr, nullptr, varScratch0);

                        // Set 6: Diffuse GI Atrous step=2 (dxrDiffOutScratch -> ScratchB, varScratch0 -> varScratch1)
                        writeDnSet(6u,
                            ng.dxrDiffOutScratch_D3D12, rgba16Srv, thinGBufForComp, curLinDepthTex, nullptr,
                            nullptr, nullptr, nullptr, curDiffFast, varScratch0, nullptr, nullptr,
                            ng.dxrDenoiseScratchB_D3D12, nullptr, nullptr, varScratch1);

                        // Set 7: Diffuse GI Atrous step=4 + Remodulate (ScratchB -> dxrDiffOutScratch, reads varScratch1 & rrDiffGuide)
                        writeDnSet(7u,
                            ng.dxrDenoiseScratchB_D3D12, rgba16Srv, thinGBufForComp, curLinDepthTex, nullptr,
                            nullptr, nullptr, nullptr, curDiffFast, varScratch1, rrDiffGuide, nullptr,
                            ng.dxrDiffOutScratch_D3D12, nullptr, nullptr, nullptr);
                    }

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
                    const U32 specBaseFlags =
                        (ctx.skipHandDenoiseForDlssRr ? 1u : 0u) |
                        (validHitDistTex != nullptr ? 2u : 0u) |
                        (rrSpecGuide != nullptr ? 8u : 0u) |
                        (rrHitDistR16 != nullptr ? 32u : 0u);
                    const U32 diffBaseFlags =
                        4u |
                        (rrDiffGuide != nullptr ? 8u : 0u);

                    DxrDenoiseConsts dnConsts = {
                        renderW,
                        renderH,
                        reverseMainDepthPrepass ? 1u : 0u,
                        (ng.dxrDenoiseHistoryValid && hasValidPrevCamRelHistory) ? 1u : 0u,
                        1u,
                        specBaseFlags,
                        frameCamNearZ,
                        frameCamFarZ,
                        ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, renderW)),
                        ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, renderH)),
                        1.0f / static_cast<float>(std::max<U32>(1u, renderW)),
                        1.0f / static_cast<float>(std::max<U32>(1u, renderH)),
                        ctx.invViewProj,
                        ctx.prevViewProjForCurrCamRel};

                    const UINT groupsX = (renderW + 7u) / 8u;
                    const UINT groupsY = (renderH + 7u) / 8u;

                    // Pre-Temporal barriers (both Specular and Diffuse Temporal read HW depth once).
                    D3D12_RESOURCE_BARRIER preTemp[12] = {};
                    UINT preTempCount = 0u;
                    auto addT = [&](D3D12_RESOURCE_BARRIER* arr, UINT& cnt, ID3D12Resource* res,
                                    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept {
                        arr[cnt].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        arr[cnt].Transition = {res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
                        ++cnt;
                    };
                    addT(preTemp, preTempCount, dxrReflTex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    addT(preTemp, preTempCount, denoiseDepthRes, denoiseDepthSteady, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    addT(preTemp, preTempCount, curSpecHist, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    addT(preTemp, preTempCount, curSpecFast, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    addT(preTemp, preTempCount, curSpecMom,  D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    addT(preTemp, preTempCount, curLinDepthTex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    if (validHitDistTex != nullptr)
                    {
                        addT(preTemp, preTempCount, validHitDistTex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    }
                    if (validDiffGiTex != nullptr)
                    {
                        addT(preTemp, preTempCount, validDiffGiTex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                        addT(preTemp, preTempCount, curDiffHist, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                        addT(preTemp, preTempCount, curDiffFast, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                        addT(preTemp, preTempCount, curDiffMom,  D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    }
                    epilogueCmdList->ResourceBarrier(preTempCount, preTemp);
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += preTempCount;

                    epilogueCmdList->SetComputeRootSignature(ng.dxrDenoiseRootSig);
                    epilogueCmdList->SetPipelineState(ng.dxrDenoiseTemporalPso);
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(0u));
                    epilogueCmdList->Dispatch(groupsX, groupsY, 1u);

                    if (validDiffGiTex != nullptr)
                    {
                        dnConsts.pad0 = diffBaseFlags;
                        epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                        epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(4u));
                        epilogueCmdList->Dispatch(groupsX, groupsY, 1u);
                    }

                    // Post-Temporal barriers: restore raw inputs & HW depth, transition history/moments to SRV, varScratch0 to UAV.
                    D3D12_RESOURCE_BARRIER postTemp[12] = {};
                    UINT postTempCount = 0u;
                    addT(postTemp, postTempCount, dxrReflTex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
                    addT(postTemp, postTempCount, denoiseDepthRes, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, denoiseDepthSteady);
                    addT(postTemp, postTempCount, curSpecHist, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    addT(postTemp, postTempCount, curSpecFast, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    addT(postTemp, postTempCount, curSpecMom,  D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    addT(postTemp, postTempCount, curLinDepthTex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    addT(postTemp, postTempCount, varScratch0, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    if (validDiffGiTex != nullptr)
                    {
                        addT(postTemp, postTempCount, validDiffGiTex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
                        addT(postTemp, postTempCount, curDiffHist, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                        addT(postTemp, postTempCount, curDiffFast, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                        addT(postTemp, postTempCount, curDiffMom,  D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    }
                    epilogueCmdList->ResourceBarrier(postTempCount, postTemp);
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += postTempCount;

                    // --- Specular 3-Pass Variance-Guided À-Trous (step=1 -> ScratchA, step=2 -> ScratchB, step=4+remod -> ScratchA) ---
                    ng.directTransientPool.activateForPass(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
                        firedodo_d3d12_render_graph::RgResourceAccess::UnorderedAccess,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);

                    epilogueCmdList->SetPipelineState(ng.dxrDenoiseAtrousPso);
                    dnConsts.stepSize = 1u;
                    dnConsts.pad0 = specBaseFlags;
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(1u));
                    epilogueCmdList->Dispatch(groupsX, groupsY, 1u);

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
                    {
                        D3D12_RESOURCE_BARRIER vSwap[2] = {};
                        UINT vCnt = 0u;
                        addT(vSwap, vCnt, varScratch0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                        addT(vSwap, vCnt, varScratch1, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                        epilogueCmdList->ResourceBarrier(vCnt, vSwap);
                        ++perf.resourceBarrierCalls;
                        perf.resourceTransitionsCount += vCnt;
                    }

                    dnConsts.stepSize = 2u;
                    dnConsts.pad0 = specBaseFlags;
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(2u));
                    epilogueCmdList->Dispatch(groupsX, groupsY, 1u);

                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                        firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadCS,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
                        firedodo_d3d12_render_graph::RgResourceAccess::UnorderedAccess,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    {
                        D3D12_RESOURCE_BARRIER vDone[1] = {};
                        UINT vCnt = 0u;
                        addT(vDone, vCnt, varScratch1, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                        epilogueCmdList->ResourceBarrier(vCnt, vDone);
                        ++perf.resourceBarrierCalls;
                        perf.resourceTransitionsCount += vCnt;
                    }

                    dnConsts.stepSize = 4u;
                    dnConsts.pad0 = specBaseFlags | 16u; // remodulate by crisp rrSpecularAlbedo
                    epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                    epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(3u));
                    epilogueCmdList->Dispatch(groupsX, groupsY, 1u);

                    if (validHitDistTex != nullptr)
                    {
                        D3D12_RESOURCE_BARRIER hdRest[1] = {};
                        UINT hdCnt = 0u;
                        addT(hdRest, hdCnt, validHitDistTex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
                        epilogueCmdList->ResourceBarrier(hdCnt, hdRest);
                        ++perf.resourceBarrierCalls;
                        perf.resourceTransitionsCount += hdCnt;
                    }

                    // --- Diffuse GI 3-Pass Variance-Guided À-Trous (step=1 -> diffOut, step=2 -> ScratchB, step=4+remod -> diffOut) ---
                    if (validDiffGiTex != nullptr)
                    {
                        {
                            D3D12_RESOURCE_BARRIER dPre1[2] = {};
                            UINT dCnt = 0u;
                            addT(dPre1, dCnt, ng.dxrDiffOutScratch_D3D12, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                            addT(dPre1, dCnt, varScratch0, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                            epilogueCmdList->ResourceBarrier(dCnt, dPre1);
                            ++perf.resourceBarrierCalls;
                            perf.resourceTransitionsCount += dCnt;
                        }
                        dnConsts.stepSize = 1u;
                        dnConsts.pad0 = diffBaseFlags;
                        epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                        epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(5u));
                        epilogueCmdList->Dispatch(groupsX, groupsY, 1u);

                        ng.directTransientPool.transitionSlot(
                            epilogueCmdList,
                            firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                            firedodo_d3d12_render_graph::RgResourceAccess::UnorderedAccess,
                            firedodo_d3d12_render_graph::RgQueueKind::Direct,
                            ebActiveThisFrame,
                            &perf.resourceBarrierCalls,
                            &perf.resourceTransitionsCount);
                        {
                            D3D12_RESOURCE_BARRIER dPre2[3] = {};
                            UINT dCnt = 0u;
                            addT(dPre2, dCnt, ng.dxrDiffOutScratch_D3D12, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                            addT(dPre2, dCnt, varScratch0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                            addT(dPre2, dCnt, varScratch1, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                            epilogueCmdList->ResourceBarrier(dCnt, dPre2);
                            ++perf.resourceBarrierCalls;
                            perf.resourceTransitionsCount += dCnt;
                        }
                        dnConsts.stepSize = 2u;
                        dnConsts.pad0 = diffBaseFlags;
                        epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                        epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(6u));
                        epilogueCmdList->Dispatch(groupsX, groupsY, 1u);

                        ng.directTransientPool.transitionSlot(
                            epilogueCmdList,
                            firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                            firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadCS,
                            firedodo_d3d12_render_graph::RgQueueKind::Direct,
                            ebActiveThisFrame,
                            &perf.resourceBarrierCalls,
                            &perf.resourceTransitionsCount);
                        {
                            D3D12_RESOURCE_BARRIER dPre3[2] = {};
                            UINT dCnt = 0u;
                            addT(dPre3, dCnt, ng.dxrDiffOutScratch_D3D12, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                            addT(dPre3, dCnt, varScratch1, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                            epilogueCmdList->ResourceBarrier(dCnt, dPre3);
                            ++perf.resourceBarrierCalls;
                            perf.resourceTransitionsCount += dCnt;
                        }
                        dnConsts.stepSize = 4u;
                        dnConsts.pad0 = diffBaseFlags | 16u; // remodulate by crisp rrDiffuseAlbedo
                        epilogueCmdList->SetComputeRoot32BitConstants(0u, 44u, &dnConsts, 0u);
                        epilogueCmdList->SetComputeRootDescriptorTable(1u, dnGpu(7u));
                        epilogueCmdList->Dispatch(groupsX, groupsY, 1u);

                        compositeDiffGiTex = ng.dxrDiffOutScratch_D3D12;
                        compositeDiffGiIsScratch = true;
                    }

                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                        firedodo_d3d12_render_graph::RgResourceAccess::Common,
                        firedodo_d3d12_render_graph::RgQueueKind::Direct,
                        ebActiveThisFrame,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);

                    ng.dxrDenoisePingPongIdx = curIdx;
                    ng.dxrDenoiseHistoryValid = true;
                    compositeSrcTex = ng.dxrDenoiseScratchA_D3D12;
                    compositeSrcRestState = D3D12_RESOURCE_STATE_COMMON;
                    if (st.directPresentTimestampQueryHeap)
                    {
                        epilogueCmdList->EndQuery(
                            st.directPresentTimestampQueryHeap,
                            D3D12_QUERY_TYPE_TIMESTAMP,
                            slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 25u);
                        noteDirectNativeTimestampMask(st, slot, 1u << 25u);
                    }
                }

                D3D12ScopedPixEvent pixDxrComp(epilogueCmdList, L"Pass_CompositeDxrReflectionIntoHdr");
                if (st.directPresentTimestampQueryHeap)
                {
                    epilogueCmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 26u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 26u);
                }
                const bool dxrCompositeUsedPoolScratchA = (compositeSrcTex == ng.dxrDenoiseScratchA_D3D12);
                D3D12_SHADER_RESOURCE_VIEW_DESC reflSrv = {};
                reflSrv.Format = dxrCompositeUsedPoolScratchA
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

                // Phase 2 (ReBLUR): Bind denoised & remodulated Diffuse GI at t4 (null SRV when inactive).
                const D3D12_CPU_DESCRIPTOR_HANDLE cpuH4 = unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset,
                    4u);
                st.directPresentDevice->CreateShaderResourceView(compositeDiffGiTex, &restirSrv, cpuH4);

                // Phase 2 (F7): Bind unified log-domain optical-depth buffer at t5 (R32_UINT).
                ID3D12Resource* validOptDepthTex =
                    (ng.alphaOpticalDepthValidThisFrame &&
                     ng.alphaOpticalDepthD3D12 != nullptr &&
                     ng.phase2TargetsWidth == renderW &&
                     ng.phase2TargetsHeight == renderH)
                        ? ng.alphaOpticalDepthD3D12
                        : nullptr;
                D3D12_SHADER_RESOURCE_VIEW_DESC optSrv = {};
                optSrv.Format = DXGI_FORMAT_R32_UINT;
                optSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                optSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                optSrv.Texture2D.MostDetailedMip = 0u;
                optSrv.Texture2D.MipLevels = 1u;
                st.directPresentDevice->CreateShaderResourceView(
                    validOptDepthTex, &optSrv,
                    unifiedSvCpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                        slot, kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset, 5u));

                // Phase 2 (F1): Bind raster indirect split targets at t6 (diffuse ambient) and t7 (specular IBL).
                const bool validSplitTargets =
                    ng.indirectSplitValidThisFrame &&
                    ng.rasterDiffAmbD3D12 != nullptr &&
                    ng.rasterSpecIblD3D12 != nullptr &&
                    ng.phase2TargetsWidth == renderW &&
                    ng.phase2TargetsHeight == renderH;
                st.directPresentDevice->CreateShaderResourceView(
                    validSplitTargets ? ng.rasterDiffAmbD3D12 : nullptr, &restirSrv,
                    unifiedSvCpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                        slot, kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset, 6u));
                st.directPresentDevice->CreateShaderResourceView(
                    validSplitTargets ? ng.rasterSpecIblD3D12 : nullptr, &restirSrv,
                    unifiedSvCpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                        slot, kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset, 7u));

                // Alternativ A: Bind half-res RT water reflection (t8), water RT surface (t9), and PSWaterMain prevRefl (t10).
                const bool validWaterRtTargets =
                    firedodoQueryCurrentFrameWaterRtHalfValid() &&
                    ng.waterRtTargetsValidThisFrame &&
                    ng.waterRtHalfReflD3D12 != nullptr &&
                    ng.waterRtSurfD3D12 != nullptr &&
                    ng.waterRtPrevReflD3D12 != nullptr &&
                    ng.phase2TargetsWidth == renderW &&
                    ng.phase2TargetsHeight == renderH &&
                    ng.waterRtHalfWidth == (renderW + 1u) / 2u &&
                    ng.waterRtHalfHeight == (renderH + 1u) / 2u;
                st.directPresentDevice->CreateShaderResourceView(
                    validWaterRtTargets ? ng.waterRtHalfReflD3D12 : nullptr, &restirSrv,
                    unifiedSvCpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                        slot, kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset, 8u));
                st.directPresentDevice->CreateShaderResourceView(
                    validWaterRtTargets ? ng.waterRtSurfD3D12 : nullptr, &restirSrv,
                    unifiedSvCpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                        slot, kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset, 9u));
                st.directPresentDevice->CreateShaderResourceView(
                    validWaterRtTargets ? ng.waterRtPrevReflD3D12 : nullptr, &restirSrv,
                    unifiedSvCpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                        slot, kUnifiedPostPassesBase + kUnifiedDxrCompositeOffset, 10u));
                if (validWaterRtTargets)
                {
                    D3D12_RESOURCE_BARRIER wrToPs = {};
                    wrToPs.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    wrToPs.Transition = {
                        ng.waterRtHalfReflD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                    epilogueCmdList->ResourceBarrier(1u, &wrToPs);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }

                if (compositeDiffGiTex != nullptr)
                {
                    D3D12_RESOURCE_BARRIER diffToPs = {};
                    diffToPs.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    diffToPs.Transition = {
                        compositeDiffGiTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        compositeDiffGiIsScratch
                            ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
                            : D3D12_RESOURCE_STATE_COMMON,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                    epilogueCmdList->ResourceBarrier(1u, &diffToPs);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }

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

                if (dxrCompositeUsedPoolScratchA)
                {
                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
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
                float compSunRgb[3] = { 0.0f, 0.0f, 0.0f };
                firedodoQueryDirectNativeDxrSunRadianceRgb(compSunRgb);
                const float maxCompSun = std::max(compSunRgb[0], std::max(compSunRgb[1], compSunRgb[2]));
                const float sunT = std::clamp((maxCompSun - 0.05f) / 0.20f, 0.0f, 1.0f);
                const float compSunPresence = sunT * sunT * (3.0f - 2.0f * sunT);
                const float minDiffRatio = 0.20f + 0.32f * compSunPresence;
                const uint32_t minDiffRatioQ8 =
                    static_cast<uint32_t>(std::clamp(static_cast<int>(minDiffRatio * 255.0f + 0.5f), 1, 255));
                const uint32_t compFlags =
                    ((ng.ptReplaceIndirectActiveThisFrame && validSplitTargets) ? 1u : 0u) |
                    ((validOptDepthTex != nullptr) ? 2u : 0u) |
                    (validSplitTargets ? 4u : 0u) |
                    (ctx.skipHandDenoiseForDlssRr ? 8u : 0u) |
                    (validWaterRtTargets ? 16u : 0u) |
                    (minDiffRatioQ8 << 16u);
                const uint32_t compConsts[4] = {
                    compFlags,
                    renderW,
                    renderH,
                    (compositeDiffGiTex != nullptr) ? 1u : 0u};
                epilogueCmdList->SetGraphicsRootDescriptorTable(0u, gpuH);
                epilogueCmdList->SetGraphicsRoot32BitConstants(1u, 4u, compConsts, 0u);
                epilogueCmdList->DrawInstanced(3u, 1u, 0u, 0u);

                if (validWaterRtTargets)
                {
                    D3D12_RESOURCE_BARRIER wrToCommon = {};
                    wrToCommon.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    wrToCommon.Transition = {
                        ng.waterRtHalfReflD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON};
                    epilogueCmdList->ResourceBarrier(1u, &wrToCommon);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }
                if (dxrCompositeUsedPoolScratchA)
                {
                    ng.directTransientPool.transitionSlot(
                        epilogueCmdList,
                        firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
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

                if (compositeDiffGiTex != nullptr)
                {
                    D3D12_RESOURCE_BARRIER diffToRest = {};
                    diffToRest.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    diffToRest.Transition = {
                        compositeDiffGiTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        compositeDiffGiIsScratch
                            ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                            : D3D12_RESOURCE_STATE_COMMON};
                    epilogueCmdList->ResourceBarrier(1u, &diffToRest);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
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
            // R79 (C1): If DLSS (FSAA=3) or AMD FSR 3.1 (FSAA=4) was requested but did not evaluate
            // and Native TAA did not run, fall back cleanly to SMAA instead of leaving the image with no AA.
            if (effectivePostPolicy.fsaaMode == 0u &&
                !dlssEvaluatedThisFrame &&
                (pktSettings.renderFsaaType == 3u ||
                 pktSettings.renderFsaaType == 4u))
            {
                effectivePostPolicy.fsaaMode = 2u;
            }
            // F7: AMD FSR already runs its built-in RCAS sharpening pass; skip post-tonemap CAS
            // when FSR evaluated this frame to avoid double-sharpening.
            if (ctx.fsr3EvaluatedThisFrame)
            {
                effectivePostPolicy.casSharpness = 0.0f;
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

        bool fsr3DirectUiComposition = false;
        if (swapChainBackBuffer != nullptr &&
            firedodo_fsr3::isFrameGenSwapChainWrapped() &&
            !firedodoIsNativeD3D12StreamlineFrameGenActive() &&
            !hdr10ActiveThisFrame &&
            !sdrWorldColor &&
            !frameSnapshotFlag &&
            !frameCubeSnapshotFlag &&
            st.directPresentWorldStarted &&
            st.directPresentTargetD3D12 != nullptr &&
            st.directPresentUiLayerD3D12 != nullptr &&
            scBackBufferFmt == fmt)
        {
            const D3D12_RESOURCE_DESC scDesc = swapChainBackBuffer->GetDesc();
            const D3D12_RESOURCE_DESC worldDesc = st.directPresentTargetD3D12->GetDesc();
            fsr3DirectUiComposition =
                (scDesc.Width == worldDesc.Width &&
                 scDesc.Height == worldDesc.Height &&
                 scDesc.Format == worldDesc.Format);
        }
        firedodo_fsr3::setLastFrameDirectUiResource(
            fsr3DirectUiComposition ? st.directPresentUiLayerD3D12 : nullptr);

        const bool directSwapChainComposite =
            (swapChainBackBuffer != nullptr &&
             !fsr3DirectUiComposition &&
             !firedodoIsNativeD3D12StreamlineFrameGenActive() &&
             !firedodo_fsr3::isFrameGenSwapChainWrapped() &&
             !frameSnapshotFlag &&
             !frameCubeSnapshotFlag &&
             scBackBufferFmt == fmt);
        sLastFrameDirectSwapChainComposite.store(
            directSwapChainComposite || fsr3DirectUiComposition, std::memory_order_relaxed);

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

        auto runHudlessSwapCopyPass = [&](ID3D12GraphicsCommandList* cl) {
            D3D12ScopedPixEvent pixCopyScope(cl, L"Pass_Fsr3HudlessSwapChainCopy");
            cl->CopyResource(swapChainBackBuffer, st.directPresentTargetD3D12);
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
            auto tHudlessCopy = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runHudlessSwapCopyPass)>(raw))(cl);
            };

            std::uint64_t rgPassCount = 2u;
            if (fsr3DirectUiComposition)
            {
                const std::uint32_t rBack = declTex(
                    "DisplaySwapChainBack", swapChainBackBuffer,
                    RgResourceAccess::Present, RgResourceAccess::Present);
                const RgPassAccess copyAcc[3] = {
                    {rBack, RgResourceAccess::CopyDst},
                    {rWorld, RgResourceAccess::CopySrc},
                    {rUi, RgResourceAccess::ShaderReadAll}};
                const RgPassAccess finAcc[3] = {
                    {rBack, RgResourceAccess::Present},
                    {rWorld, RgResourceAccess::Common},
                    {rUi, RgResourceAccess::ShaderReadAll}};
                const std::uint32_t pCopy = sDispCompRg.addPass(
                    "Main_Fsr3HudlessSwapCopy", RgQueueKind::Direct, copyAcc, 3u, tHudlessCopy, &runHudlessSwapCopyPass);
                const std::uint32_t pFin = sDispCompRg.addPass(
                    "Main_DisplayFinalize", RgQueueKind::Direct, finAcc, 3u, nullptr, nullptr);
                sDispCompRg.addDependency(pCopy, pFin);
            }
            else if (directSwapChainComposite)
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
        else if (fsr3DirectUiComposition)
        {
            D3D12_RESOURCE_BARRIER hudlessInBars[3] = {};
            hudlessInBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            hudlessInBars[0].Transition.pResource = swapChainBackBuffer;
            hudlessInBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            hudlessInBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
            hudlessInBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;

            hudlessInBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            hudlessInBars[1].Transition.pResource = st.directPresentTargetD3D12;
            hudlessInBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            hudlessInBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            hudlessInBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

            hudlessInBars[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            hudlessInBars[2].Transition.pResource = st.directPresentUiLayerD3D12;
            hudlessInBars[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            hudlessInBars[2].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            hudlessInBars[2].Transition.StateAfter =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            epilogueCmdList->ResourceBarrier(3u, hudlessInBars);
            perf.resourceBarrierCalls += 1u;
            perf.resourceTransitionsCount += 3u;

            runHudlessSwapCopyPass(epilogueCmdList);

            D3D12_RESOURCE_BARRIER hudlessDoneBars[2] = {};
            hudlessDoneBars[0] = hudlessInBars[0];
            hudlessDoneBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            hudlessDoneBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
            hudlessDoneBars[1] = hudlessInBars[1];
            hudlessDoneBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            hudlessDoneBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
            epilogueCmdList->ResourceBarrier(2u, hudlessDoneBars);
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += 2u;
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
