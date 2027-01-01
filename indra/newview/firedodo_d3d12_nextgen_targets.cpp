// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_nextgen_targets.cpp
 * @brief Native D3D12 NextGen render target, water, GTAO, WBOIT, and post-compute allocators (M2g).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_kept_surfaces_internal.h"
#include "firedodo_d3d12_pipelines_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_texture_slab_allocator_internal.h"
#include "firedodo_d3d12_csm_indirect_internal.h"
#include "llerror.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

extern bool firedodoCompileD3D12HlslBytecode(
    ID3D12Device* device,
    const char* virtualName,
    const char* hlslSource,
    std::size_t hlslLength,
    const char* entryPoint,
    const char* targetStage,
    bool preferSm66Dxil,
    std::vector<std::uint8_t>& outBytecode) noexcept;
extern const char* firedodoGetDlssReactiveMaskComputeHlsl() noexcept;
extern const char* firedodoGetDxrHdrReflectionCompositeHlsl() noexcept;
extern const char* firedodoGetWboitResolveHlsl() noexcept;
extern const char* firedodoGetPpllOitResolveAndClearHlsl() noexcept;
extern const char* firedodoGetDxrDenoiseHlsl() noexcept;
extern const char* firedodoGetNativeVrsComputeHlsl() noexcept;
extern const char* firedodoGetNativeTaaResolveComputeHlsl() noexcept;
extern const char* firedodoGetNativeVolumetricRaysComputeHlsl() noexcept;
extern const char* firedodoGetNativeSsgiComputeHlsl() noexcept;
extern const char* firedodoGetNativeSsrComputeHlsl() noexcept;
extern const char* firedodoGetNativeSsrMinHiZComputeHlsl() noexcept;
extern const char* firedodoGetNativeContactShadowsComputeHlsl() noexcept;
extern const char* firedodoGetNativeSkinSeparableSssComputeHlsl() noexcept;
extern const char* firedodoGetNativeVolumetricFogComputeHlsl() noexcept;
extern const char* firedodoGetScreenSpaceSunShadowComputeHlsl() noexcept;

namespace firedodo_d3d12_cutover
{
    namespace kept = firedodo_d3d12_kept_surfaces;

    void releaseDirectNativeNextGenTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        bool immediate,
        U32 groupMask) noexcept
    {
        auto& ng = nextGenState();
        const U64 retireFence = st.directPresentFenceValue + 1u;
        auto retireOrRelease = [&](ID3D12Resource*& res, U64 approxBytes) noexcept {
            if (!res) return;
            if (immediate)
            {
                res->Release();
            }
            else
            {
                try
                {
                    st.deferredReleaseQueue.push_back({res, retireFence, approxBytes});
                }
                catch (...)
                {
                    res->Release();
                }
            }
            res = nullptr;
        };
        auto retirePoolSlot = [&](
            firedodo_d3d12_render_graph::FiredodoTransientHeapPool& pool,
            firedodo_d3d12_render_graph::RgTransientSlot slotEnum,
            ID3D12Resource*& res) noexcept {
            RgDeferReleaseCtx deferCtx{&st, retireFence};
            firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
                (!immediate && st.directPresentDevice != nullptr && st.directPresentFence != nullptr)
                    ? rgDeferReleaseToQueue
                    : nullptr;
            pool.retireSlot(slotEnum, deferFn, &deferCtx);
            res = nullptr;
        };
        if ((groupMask & DirectNativeNextGenState::kNgGroupCore) != 0u)
        {
            const U64 pxCount = static_cast<U64>(ng.targetsWidth) * ng.targetsHeight;
            retireOrRelease(ng.directPresentVelocityD3D12, pxCount * 4u);
            retireOrRelease(ng.directPresentThinGBufferD3D12, pxCount * 4u);
            retireOrRelease(ng.directPresentPrimaryAlbedoD3D12, pxCount * 4u);
            retireOrRelease(ng.directPresentHiZPyramidD3D12, (pxCount * 4u * 4u) / 3u);
            retireOrRelease(ng.directPresentHiZPredicationDefault, static_cast<U64>(ng.predicationCapDraws) * sizeof(U64));
            // R90 Audit: Retire screen-space sun shadow mask on core target resize/rebuild so stale resolutions never linger.
            const U64 ssPxBytes = static_cast<U64>(ng.screenShadowMaskW) * ng.screenShadowMaskH;
            retireOrRelease(ng.screenShadowMaskTex, ssPxBytes);
            retireOrRelease(ng.screenShadowLinDepthTex[0], ssPxBytes * 4u);
            retireOrRelease(ng.screenShadowLinDepthTex[1], ssPxBytes * 4u);
            ng.screenShadowLinDepthPingPongIdx = 0u;
            ng.screenShadowLinDepthValid = false;
            ng.screenShadowMaskW = 0u;
            ng.screenShadowMaskH = 0u;
            ng.lastBoundScreenShadowMask = nullptr;
            ng.lastBoundScreenShadowMaskHeap = nullptr;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupDlssReactive) != 0u)
        {
            const U64 reactivePxCount = static_cast<U64>(ng.dlssReactiveTargetsWidth) * ng.dlssReactiveTargetsHeight;
            retireOrRelease(ng.directPresentPreAlphaHdrD3D12, reactivePxCount * 8u);
            retireOrRelease(ng.directPresentDlssTransparencyHintD3D12, reactivePxCount);
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::DlssReactiveMask,
                ng.directPresentDlssReactiveMaskD3D12);
            ng.dlssReactiveTargetsWidth = 0u;
            ng.dlssReactiveTargetsHeight = 0u;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupRrGuide) != 0u)
        {
            const U64 rrGuidePxCount = static_cast<U64>(ng.rrGuideTargetsWidth) * ng.rrGuideTargetsHeight;
            retireOrRelease(ng.rrDiffuseAlbedoD3D12, rrGuidePxCount * 8u);
            retireOrRelease(ng.rrSpecularAlbedoD3D12, rrGuidePxCount * 8u);
            retireOrRelease(ng.rrNormalRoughnessD3D12, rrGuidePxCount * 8u);
            retireOrRelease(ng.rrHitDistanceD3D12, rrGuidePxCount * 2u);
            ng.rrGuideTargetsWidth = 0u;
            ng.rrGuideTargetsHeight = 0u;
            const U64 rrSssPxCount = static_cast<U64>(ng.rrSssGuideWidth) * ng.rrSssGuideHeight;
            retireOrRelease(ng.rrSssGuideD3D12, rrSssPxCount * 2u);
            ng.rrSssGuideWidth = 0u;
            ng.rrSssGuideHeight = 0u;
            ng.rrSssGuideValidThisFrame = false;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupVrs) != 0u)
        {
            const U64 vrsSriBytes = static_cast<U64>(ng.vrsSriWidth) * ng.vrsSriHeight;
            const U64 vrsLumaBytes = static_cast<U64>(ng.vrsTargetsWidth) * ng.vrsTargetsHeight;
            retireOrRelease(ng.vrsShadingRateD3D12, vrsSriBytes);
            retireOrRelease(ng.vrsPrevLumaD3D12, vrsLumaBytes);
            ng.vrsTargetsWidth = 0u;
            ng.vrsTargetsHeight = 0u;
            ng.vrsSriWidth = 0u;
            ng.vrsSriHeight = 0u;
            ng.vrsPrevLumaValid = false;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupNativeTaa) != 0u)
        {
            const U64 taaPxBytes = static_cast<U64>(ng.nativeTaaWidth) * ng.nativeTaaHeight * 8u;
            for (auto& histRes : ng.nativeTaaHistoryD3D12)
            {
                retireOrRelease(histRes, taaPxBytes);
            }
            ng.nativeTaaWidth = 0u;
            ng.nativeTaaHeight = 0u;
            ng.nativeTaaLastRenderW = 0u;
            ng.nativeTaaLastRenderH = 0u;
            ng.nativeTaaPingPongIdx = 0u;
            ng.nativeTaaHistoryValid = false;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupVolRays) != 0u)
        {
            retirePoolSlot(
                ng.epilogueComputeTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::VolRaysHalfRes,
                ng.volRaysHalfResD3D12);
            ng.volRaysWidth = 0u;
            ng.volRaysHeight = 0u;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupSsgi) != 0u)
        {
            const U64 ssgiHalfBytes = static_cast<U64>(ng.ssgiWidth) * ng.ssgiHeight * 8u;
            retireOrRelease(ng.ssgiPrevHdrD3D12, ssgiHalfBytes);
            retirePoolSlot(
                ng.epilogueComputeTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::SsgiRaw,
                ng.ssgiRawD3D12);
            retireOrRelease(ng.ssgiHistoryD3D12[0], ssgiHalfBytes);
            retireOrRelease(ng.ssgiHistoryD3D12[1], ssgiHalfBytes);
            ng.ssgiWidth = 0u;
            ng.ssgiHeight = 0u;
            ng.ssgiHistoryPingPongIdx = 0u;
            ng.ssgiPrevHdrValid = false;
            ng.ssgiHistoryValid = false;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupSsr) != 0u)
        {
            const U64 ssrHalfBytes = static_cast<U64>(ng.ssrWidth) * ng.ssrHeight * 8u;
            const U64 ssrHiZBytes = (static_cast<U64>(ng.ssrMinHiZWidth) * ng.ssrMinHiZHeight * 4u * 4u) / 3u;
            retirePoolSlot(
                ng.epilogueComputeTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::SsrHalfRes,
                ng.ssrHalfResD3D12);
            retireOrRelease(ng.ssrHistoryD3D12[0], ssrHalfBytes);
            retireOrRelease(ng.ssrHistoryD3D12[1], ssrHalfBytes);
            retireOrRelease(ng.ssrMinHiZD3D12, ssrHiZBytes);
            ng.ssrWidth = 0u;
            ng.ssrHeight = 0u;
            ng.ssrMinHiZWidth = 0u;
            ng.ssrMinHiZHeight = 0u;
            ng.ssrHistoryPingPongIdx = 0u;
            ng.ssrHistoryValid = false;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupVolFog) != 0u)
        {
            const U64 vfSliceCount = static_cast<U64>(std::max<U32>(1u, ng.volFogDepth));
            const U64 vfVolBytes = static_cast<U64>(ng.volFogWidth) * ng.volFogHeight * vfSliceCount * 8u;
            retirePoolSlot(
                ng.epilogueComputeTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::VolFogHalfRes,
                ng.volFogHalfResD3D12);
            retireOrRelease(ng.volFogHistoryD3D12[0], vfVolBytes);
            retireOrRelease(ng.volFogHistoryD3D12[1], vfVolBytes);
            retireOrRelease(ng.volFogFroxelIntegratedD3D12, vfVolBytes);
            ng.volFogWidth = 0u;
            ng.volFogHeight = 0u;
            ng.volFogDepth = 0u;
            ng.volFogHistoryPingPongIdx = 0u;
            ng.volFogHistoryValid = false;
            ng.volFogFroxelIntegratedValid = false;
            ng.lastBoundVolFogFroxel = nullptr;
            ng.lastBoundVolFogFroxelHeap = nullptr;
            ng.volFogProjCookieSlots = {0u, 0u, 0u, 0u};
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupDxrDenoise) != 0u)
        {
            const U64 dxrDenoiseColorBytes = static_cast<U64>(ng.dxrDenoiseWidth) * ng.dxrDenoiseHeight * 8u;
            const U64 dxrDenoiseMomentsBytes = static_cast<U64>(ng.dxrDenoiseWidth) * ng.dxrDenoiseHeight * 4u;
            const U64 dxrDenoiseDepthBytes = static_cast<U64>(ng.dxrDenoiseWidth) * ng.dxrDenoiseHeight * 4u;
            retireOrRelease(ng.dxrDenoiseHistoryD3D12[0], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrDenoiseHistoryD3D12[1], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrSpecFastHistD3D12[0], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrSpecFastHistD3D12[1], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrSpecMomentsD3D12[0], dxrDenoiseMomentsBytes);
            retireOrRelease(ng.dxrSpecMomentsD3D12[1], dxrDenoiseMomentsBytes);
            retireOrRelease(ng.dxrDiffHistoryD3D12[0], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrDiffHistoryD3D12[1], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrDiffFastHistD3D12[0], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrDiffFastHistD3D12[1], dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrDiffMomentsD3D12[0], dxrDenoiseMomentsBytes);
            retireOrRelease(ng.dxrDiffMomentsD3D12[1], dxrDenoiseMomentsBytes);
            const U64 dxrRestirColorBytes = static_cast<U64>(ng.dxrRestirDenoiseWidth) * ng.dxrRestirDenoiseHeight * 8u;
            const U64 dxrRestirMomentsBytes = static_cast<U64>(ng.dxrRestirDenoiseWidth) * ng.dxrRestirDenoiseHeight * 4u;
            retireOrRelease(ng.dxrRestirHistoryD3D12[0], dxrRestirColorBytes);
            retireOrRelease(ng.dxrRestirHistoryD3D12[1], dxrRestirColorBytes);
            retireOrRelease(ng.dxrRestirFastHistD3D12[0], dxrRestirColorBytes);
            retireOrRelease(ng.dxrRestirFastHistD3D12[1], dxrRestirColorBytes);
            retireOrRelease(ng.dxrRestirMomentsD3D12[0], dxrRestirMomentsBytes);
            retireOrRelease(ng.dxrRestirMomentsD3D12[1], dxrRestirMomentsBytes);
            retireOrRelease(ng.dxrRestirOutScratch_D3D12, dxrRestirColorBytes);
            ng.dxrRestirDenoiseWidth = 0u;
            ng.dxrRestirDenoiseHeight = 0u;
            ng.dxrRestirDenoiseHistoryValid = false;
            retireOrRelease(ng.dxrDenoiseVarScratchD3D12[0], dxrDenoiseMomentsBytes);
            retireOrRelease(ng.dxrDenoiseVarScratchD3D12[1], dxrDenoiseMomentsBytes);
            retireOrRelease(ng.dxrDiffOutScratch_D3D12, dxrDenoiseColorBytes);
            retireOrRelease(ng.dxrDenoiseLinDepthD3D12[0], dxrDenoiseDepthBytes);
            retireOrRelease(ng.dxrDenoiseLinDepthD3D12[1], dxrDenoiseDepthBytes);
            const U64 dxrDenoiseTileClassBytes = static_cast<U64>(ng.dxrDenoiseTileGridW) * ng.dxrDenoiseTileGridH;
            const U64 dxrDenoiseTileListBytes = dxrDenoiseTileClassBytes * 12u * 4u;
            retireOrRelease(ng.dxrDenoiseTileClassD3D12[0], dxrDenoiseTileClassBytes);
            retireOrRelease(ng.dxrDenoiseTileClassD3D12[1], dxrDenoiseTileClassBytes);
            retireOrRelease(ng.dxrDenoiseTileClassD3D12[2], dxrDenoiseTileClassBytes);
            retireOrRelease(ng.dxrDenoiseTileListsD3D12, dxrDenoiseTileListBytes);
            retireOrRelease(ng.dxrDenoiseIndirectArgsD3D12, 256u);
            ng.dxrDenoiseTileGridW = 0u;
            ng.dxrDenoiseTileGridH = 0u;
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
                ng.dxrDenoiseScratchA_D3D12);
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
                ng.dxrDenoiseScratchB_D3D12);
            ng.dxrDenoiseWidth = 0u;
            ng.dxrDenoiseHeight = 0u;
            ng.dxrDenoisePingPongIdx = 0u;
            ng.dxrDenoiseHistoryValid = false;
            ng.dlssRrFallbackToHandDenoise = false;
        }

        // Re-write typed nullptr SRVs at 8214u..8217u BEFORE retiring/releasing resources.
        if (st.directPresentDevice && st.directPresentSrvMasterHeap && st.directPresentSrvDescriptorSize > 0u)
        {
            const D3D12_CPU_DESCRIPTOR_HANDLE heapStart =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            auto cpuAt = [&](U32 slot) noexcept {
                D3D12_CPU_DESCRIPTOR_HANDLE h = heapStart;
                h.ptr += static_cast<SIZE_T>(slot) * st.directPresentSrvDescriptorSize;
                return h;
            };
            D3D12_SHADER_RESOURCE_VIEW_DESC tex2dNull = {};
            tex2dNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            tex2dNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            tex2dNull.Texture2D.MostDetailedMip = 0u;
            tex2dNull.Texture2D.MipLevels = 1u;
            if ((groupMask & DirectNativeNextGenState::kNgGroupCore) != 0u)
            {
                tex2dNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex2dNull, cpuAt(kDirectNativeWaterPreAlphaHdrSrvSlot));
                tex2dNull.Format = DXGI_FORMAT_R32_FLOAT;
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex2dNull, cpuAt(kDirectNativeSceneDepthSrvSlot));
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex2dNull, cpuAt(kDirectNativeWaterOpaqueShoreDepthSrvSlot));
                tex2dNull.Format = DXGI_FORMAT_R8_UNORM;
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex2dNull, cpuAt(kDirectNativeWaterExclusionMaskSrvSlot));
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex2dNull, cpuAt(kDirectNativeScreenShadowMaskSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterPreAlphaHdrSrvSlot);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeSceneDepthSrvSlot);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterOpaqueShoreDepthSrvSlot);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterExclusionMaskSrvSlot);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeScreenShadowMaskSrvSlot);
                D3D12_SHADER_RESOURCE_VIEW_DESC projShadowNull = {};
                projShadowNull.Format = DXGI_FORMAT_R32_FLOAT;
                projShadowNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                projShadowNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                projShadowNull.Texture2DArray.MostDetailedMip = 0u;
                projShadowNull.Texture2DArray.MipLevels = 1u;
                projShadowNull.Texture2DArray.FirstArraySlice = 0u;
                projShadowNull.Texture2DArray.ArraySize = kDirectNativeProjectorShadowSlotCount;
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &projShadowNull, cpuAt(kDirectNativeProjectorShadowSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeProjectorShadowSrvSlot);
            }
            if ((groupMask & DirectNativeNextGenState::kNgGroupPlanarMirror) != 0u)
            {
                tex2dNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex2dNull, cpuAt(kDirectNativePlanarMirrorSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativePlanarMirrorSrvSlot);
            }
            if ((groupMask & DirectNativeNextGenState::kNgGroupGtao) != 0u)
            {
                // R90 Audit: Match R83 XeGTAO bent-normal + AO RGBA8 format when clearing master slot 8226u.
                tex2dNull.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex2dNull, cpuAt(kDirectNativeGtaoOcclusionSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeGtaoOcclusionSrvSlot);
            }
            if ((groupMask & DirectNativeNextGenState::kNgGroupVolFog) != 0u)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC tex3dNull = {};
                tex3dNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                tex3dNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                tex3dNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                tex3dNull.Texture3D.MostDetailedMip = 0u;
                tex3dNull.Texture3D.MipLevels = 1u;
                st.directPresentDevice->CreateShaderResourceView(
                    nullptr, &tex3dNull, cpuAt(kDirectNativeVolFogFroxelSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeVolFogFroxelSrvSlot);
            }
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupPlanarMirror) != 0u)
        {
            masterSrvCacheState().lastBoundPlanarMirrorHeap = nullptr;
            const U64 mirrorPxCount = static_cast<U64>(ng.planarMirrorWidth) * ng.planarMirrorHeight;
            retireOrRelease(ng.planarMirrorHdrD3D12, mirrorPxCount * 8u);
            retireOrRelease(ng.planarMirrorDepthD3D12, mirrorPxCount * 4u);
            ng.planarMirrorWidth = 0u;
            ng.planarMirrorHeight = 0u;
            ng.planarMirrorHdrFormat = DXGI_FORMAT_UNKNOWN;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupGtao) != 0u)
        {
            masterSrvCacheState().lastBoundGtaoTargetsHeap = nullptr;
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoRaw,
                ng.gtaoRawTex);
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::GtaoOcclusion,
                ng.gtaoOcclusionTex);
            ng.gtaoWidth = 0u;
            ng.gtaoHeight = 0u;
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupWboit) != 0u)
        {
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::WboitAccum,
                ng.wboitAccumD3D12);
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::WboitReveal,
                ng.wboitRevealD3D12);
            ng.wboitTargetsWidth = 0u;
            ng.wboitTargetsHeight = 0u;
            for (U32 sIdx = 0u; sIdx < 3u; ++sIdx)
            {
                ng.wboitBoundSrvAccumTex[sIdx] = nullptr;
                ng.wboitBoundSrvRevealTex[sIdx] = nullptr;
            }
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupPpllOit) != 0u)
        {
            const U64 headBytes =
                static_cast<U64>(ng.ppllTargetsWidth) * static_cast<U64>(ng.ppllTargetsHeight) * 4ull;
            const U64 nodesBytes =
                (ng.ppllMaxNodes > 0u) ? ((static_cast<U64>(ng.ppllMaxNodes) + 1ull) * 16ull) : 0ull;
            retireOrRelease(ng.ppllHeadTexD3D12, headBytes);
            retireOrRelease(ng.ppllNodesBufD3D12, nodesBytes);
            ng.ppllTargetsWidth = 0u;
            ng.ppllTargetsHeight = 0u;
            ng.ppllMaxNodes = 0u;
            ng.ppllHeadNeedsFullClear = true;
            for (U32 sIdx = 0u; sIdx < 3u; ++sIdx)
            {
                ng.ppllBoundUavHeadTex[sIdx] = nullptr;
                ng.ppllBoundUavNodesBuf[sIdx] = nullptr;
            }
        }
        if ((groupMask & DirectNativeNextGenState::kNgGroupCore) != 0u)
        {
            masterSrvCacheState().lastBoundWaterSceneDepth = nullptr;
            masterSrvCacheState().lastBoundWaterSceneDepthHeap = nullptr;
            masterSrvCacheState().lastBoundWaterOpaqueShoreDepth = nullptr;
            masterSrvCacheState().lastBoundWaterOpaqueShoreDepthHeap = nullptr;
            masterSrvCacheState().lastBoundWaterTargetsHeap = nullptr;
            ng.lastBoundProjectorShadowSrvHeap = nullptr;
            ng.boundResolveWorldDepthTex.fill(nullptr);

            const U64 shorePxCount =
                static_cast<U64>(st.waterOpaqueShoreDepthWidth) * st.waterOpaqueShoreDepthHeight;
            retireOrRelease(st.waterOpaqueShoreDepthD3D12, shorePxCount * 4u);
            st.waterOpaqueShoreDepthWidth = 0u;
            st.waterOpaqueShoreDepthHeight = 0u;

            const U64 waterPxCount = static_cast<U64>(ng.waterTargetsWidth) * ng.waterTargetsHeight;
            retireOrRelease(ng.waterPreAlphaHdrD3D12, waterPxCount * 8u);
            retirePoolSlot(
                ng.directTransientPool,
                firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion,
                ng.waterExclusionMaskD3D12);
            ng.waterTargetsWidth = 0u;
            ng.waterTargetsHeight = 0u;
            ng.waterPreAlphaFormat = DXGI_FORMAT_UNKNOWN;

            retireOrRelease(
                ng.projectorShadowDepthD3D12,
                static_cast<U64>(kDirectNativeProjectorShadowMapDim) *
                    kDirectNativeProjectorShadowMapDim *
                    kDirectNativeProjectorShadowSlotCount * 4u);

            ng.targetsWidth = 0u;
            ng.targetsHeight = 0u;
            ng.hiZMipCount = 0u;
            ng.predicationCapDraws = 0u;
            ng.renderedWorldTargetsValid = false;
            ng.rrGuideFrameSerial = 0u;
            ng.renderedWorldWidth = 0u;
            ng.renderedWorldHeight = 0u;
            ng.prevHiZPyramidValid = false;
            ng.indirectBoundHiZPyramid = nullptr;
            masterSrvCacheState().nextGenPredicationInPredState = false;
            masterSrvCacheState().nextGenBoundDepthSrvRes = nullptr;
            ng.activeTargetGroupsFrameMask = 0u;
            ng.inactiveTargetGroupFrames.fill(0u);
            {
                firedodo_d3d12_csm_indirect::CsmDeferredReleaseFn relFn = nullptr; void* relCtx = nullptr;
                firedodo_d3d12_csm_indirect::deferReleaseWithQueue(st.deferredReleaseQueue, retireFence, relFn, relCtx);
                firedodo_d3d12_csm_indirect::globalCsmIndirectEngine().releaseTargets(relFn, relCtx, immediate);
            }
        }
    }

    void pruneInactiveDirectNativeNextGenTargetsLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept
    {
        auto& ng = nextGenState();
        const U32 activeMask = ng.activeTargetGroupsFrameMask;
        ng.activeTargetGroupsFrameMask = 0u;
        if (!st.directPresentDevice || !st.directPresentWorldStarted || firedodoCoreActiveIsSnapshot() || firedodoCoreActiveIsCubeSnapshot())
        {
            return;
        }
        const bool hasGroupRes[13] = {
            ng.directPresentPreAlphaHdrD3D12 != nullptr || ng.directPresentDlssReactiveMaskD3D12 != nullptr,
            ng.rrDiffuseAlbedoD3D12 != nullptr || ng.rrSpecularAlbedoD3D12 != nullptr ||
                ng.rrNormalRoughnessD3D12 != nullptr || ng.rrHitDistanceD3D12 != nullptr,
            ng.vrsShadingRateD3D12 != nullptr || ng.vrsPrevLumaD3D12 != nullptr,
            ng.nativeTaaHistoryD3D12[0] != nullptr || ng.nativeTaaHistoryD3D12[1] != nullptr,
            ng.volRaysHalfResD3D12 != nullptr,
            ng.ssgiPrevHdrD3D12 != nullptr || ng.ssgiRawD3D12 != nullptr ||
                ng.ssgiHistoryD3D12[0] != nullptr || ng.ssgiHistoryD3D12[1] != nullptr,
            ng.dxrDenoiseHistoryD3D12[0] != nullptr || ng.dxrDenoiseHistoryD3D12[1] != nullptr ||
                ng.dxrSpecFastHistD3D12[0] != nullptr || ng.dxrDiffHistoryD3D12[0] != nullptr ||
                ng.dxrRestirHistoryD3D12[0] != nullptr || ng.dxrRestirOutScratch_D3D12 != nullptr ||
                ng.dxrDiffOutScratch_D3D12 != nullptr ||
                ng.dxrDenoiseLinDepthD3D12[0] != nullptr || ng.dxrDenoiseLinDepthD3D12[1] != nullptr ||
                ng.dxrDenoiseTileClassD3D12[0] != nullptr || ng.dxrDenoiseTileListsD3D12 != nullptr ||
                ng.dxrDenoiseIndirectArgsD3D12 != nullptr ||
                ng.dxrDenoiseScratchA_D3D12 != nullptr || ng.dxrDenoiseScratchB_D3D12 != nullptr,
            ng.ssrHalfResD3D12 != nullptr || ng.ssrHistoryD3D12[0] != nullptr ||
                ng.ssrHistoryD3D12[1] != nullptr || ng.ssrMinHiZD3D12 != nullptr,
            ng.volFogHalfResD3D12 != nullptr || ng.volFogHistoryD3D12[0] != nullptr || ng.volFogHistoryD3D12[1] != nullptr,
            ng.planarMirrorHdrD3D12 != nullptr || ng.planarMirrorDepthD3D12 != nullptr,
            ng.gtaoRawTex != nullptr || ng.gtaoOcclusionTex != nullptr,
            ng.wboitAccumD3D12 != nullptr || ng.wboitRevealD3D12 != nullptr,
            ng.ppllHeadTexD3D12 != nullptr || ng.ppllNodesBufD3D12 != nullptr
        };
        U32 pruneMask = 0u;
        for (U32 gi = 0u; gi < 13u; ++gi)
        {
            const U32 bit = (gi == 12u)
                ? DirectNativeNextGenState::kNgGroupPpllOit
                : ((gi == 11u) ? DirectNativeNextGenState::kNgGroupWboit : (U32{1u} << gi));
            if ((activeMask & bit) != 0u || !hasGroupRes[gi])
            {
                ng.inactiveTargetGroupFrames[gi] = 0u;
                continue;
            }
            if (++ng.inactiveTargetGroupFrames[gi] >= 16u)
            {
                pruneMask |= bit;
                ng.inactiveTargetGroupFrames[gi] = 0u;
            }
        }
        if (pruneMask != 0u)
        {
            releaseDirectNativeNextGenTargetsLocked(st, false, pruneMask);
        }
    }

    bool ensureProjectorShadowTargetsLocked(
        ID3D12Device* dev,
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        if (!dev || !st.directPresentSrvMasterHeap || st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        if (!ng.projectorShadowDsvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC dsvDesc = {};
            dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvDesc.NumDescriptors = kDirectNativeProjectorShadowSlotCount;
            if (FAILED(dev->CreateDescriptorHeap(
                    &dsvDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.projectorShadowDsvHeap))) || !ng.projectorShadowDsvHeap)
            {
                return false;
            }
            (void)ng.projectorShadowDsvHeap->SetName(L"Firedodo_ProjectorShadowDsvHeap");
        }
        if (!ng.projectorShadowDepthD3D12)
        {
            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kDirectNativeProjectorShadowMapDim;
            texDesc.Height = kDirectNativeProjectorShadowMapDim;
            texDesc.DepthOrArraySize = static_cast<UINT16>(kDirectNativeProjectorShadowSlotCount);
            texDesc.MipLevels = 1u;
            texDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

            D3D12_CLEAR_VALUE clearVal = {};
            clearVal.Format = DXGI_FORMAT_D32_FLOAT;
            clearVal.DepthStencil.Depth = 1.0f;

            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &texDesc,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    &clearVal,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&ng.projectorShadowDepthD3D12))) || !ng.projectorShadowDepthD3D12)
            {
                return false;
            }
            (void)ng.projectorShadowDepthD3D12->SetName(L"Firedodo_ProjectorShadowDepthArray");

            const U32 dsvStride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            const D3D12_CPU_DESCRIPTOR_HANDLE dsvStart = ng.projectorShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
            for (U32 si = 0u; si < kDirectNativeProjectorShadowSlotCount; ++si)
            {
                D3D12_DEPTH_STENCIL_VIEW_DESC dsvView = {};
                dsvView.Format = DXGI_FORMAT_D32_FLOAT;
                dsvView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                dsvView.Texture2DArray.MipSlice = 0u;
                dsvView.Texture2DArray.FirstArraySlice = si;
                dsvView.Texture2DArray.ArraySize = 1u;
                D3D12_CPU_DESCRIPTOR_HANDLE hDsv = dsvStart;
                hDsv.ptr += static_cast<SIZE_T>(si) * dsvStride;
                dev->CreateDepthStencilView(ng.projectorShadowDepthD3D12, &dsvView, hDsv);
            }
            setD3D12PageableResidencyPriorityHigh(dev, ng.projectorShadowDepthD3D12);
            setD3D12PageableResidencyPriorityMaximum(dev, ng.projectorShadowDepthD3D12);
            ng.lastBoundProjectorShadowSrvHeap = nullptr;
        }

        if (ng.lastBoundProjectorShadowSrvHeap != st.directPresentSrvMasterHeap)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2DArray.MostDetailedMip = 0u;
            srvDesc.Texture2DArray.MipLevels = 1u;
            srvDesc.Texture2DArray.FirstArraySlice = 0u;
            srvDesc.Texture2DArray.ArraySize = kDirectNativeProjectorShadowSlotCount;
            D3D12_CPU_DESCRIPTOR_HANDLE hSrv = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            hSrv.ptr += static_cast<SIZE_T>(kDirectNativeProjectorShadowSrvSlot) * st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(ng.projectorShadowDepthD3D12, &srvDesc, hSrv);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeProjectorShadowSrvSlot);
            ng.lastBoundProjectorShadowSrvHeap = st.directPresentSrvMasterHeap;
        }
        return true;
    }

    bool ensureWave2BMappedUploadBufferLocked(
        ID3D12Device* dev,
        FiredodoD3D12NativeCutoverState& st,
        ID3D12Resource*& ioRes,
        void*& ioMapped,
        U32& ioCapBytes,
        U32 requiredBytes) noexcept
    {
        if (!dev || requiredBytes == 0u) return false;
        const U32 alignedBytes = (requiredBytes + 255u) & ~255u;
        if (ioRes && ioMapped && ioCapBytes >= alignedBytes)
        {
            return true;
        }
        const U32 grownBytes = std::max<U32>(alignedBytes, ioCapBytes * 2u);
        D3D12_HEAP_PROPERTIES uploadHeap = {};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
        uploadHeap.CreationNodeMask = 1u;
        uploadHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC bufDesc = {};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Width = grownBytes;
        bufDesc.Height = 1u;
        bufDesc.DepthOrArraySize = 1;
        bufDesc.MipLevels = 1;
        bufDesc.Format = DXGI_FORMAT_UNKNOWN;
        bufDesc.SampleDesc.Count = 1u;
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ID3D12Resource* newRes = nullptr;
        if (FAILED(dev->CreateCommittedResource(
                &uploadHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newRes))) || !newRes)
        {
            return false;
        }
        (void)newRes->SetName(L"Firedodo_Wave2BUploadBuffer");
        void* newMapped = nullptr;
        const D3D12_RANGE emptyRead = {0u, 0u};
        if (FAILED(newRes->Map(0u, &emptyRead, &newMapped)) || !newMapped)
        {
            newRes->Release();
            return false;
        }
        std::memset(newMapped, 0, grownBytes);
        if (ioRes)
        {
            if (ioMapped)
            {
                ioRes->Unmap(0u, nullptr);
                ioMapped = nullptr;
            }
            try
            {
                st.deferredReleaseQueue.push_back(
                    {ioRes, st.directPresentFenceValue + 1u, ioCapBytes});
            }
            catch (...)
            {
                ioRes->Release();
            }
        }
        ioRes = newRes;
        ioMapped = newMapped;
        ioCapBytes = grownBytes;
        return true;
    }

    bool ensureDirectNativeWave2BWaterTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        DXGI_FORMAT worldHdrFormat) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev || !st.directPresentSrvMasterHeap || !st.directPresentDepthD3D12 ||
            width == 0u || height == 0u || worldHdrFormat == DXGI_FORMAT_UNKNOWN)
        {
            return false;
        }

        if (!ng.waterExclusionRtvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
            rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvDesc.NumDescriptors = 1u;
            rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &rtvDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.waterExclusionRtvHeap))) || !ng.waterExclusionRtvHeap)
            {
                return false;
            }
            (void)ng.waterExclusionRtvHeap->SetName(L"Firedodo_WaterExclusionRtvHeap");
        }

        const D3D12_CPU_DESCRIPTOR_HANDLE masterStart =
            st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
        auto masterCpuAt = [&](U32 slot) noexcept {
            D3D12_CPU_DESCRIPTOR_HANDLE h = masterStart;
            h.ptr += static_cast<SIZE_T>(slot) * st.directPresentSrvDescriptorSize;
            return h;
        };

        // Always keep SceneDepth SRV (8215u) synced to current st.directPresentDepthD3D12 & master heap
        if (masterSrvCacheState().lastBoundWaterSceneDepth != st.directPresentDepthD3D12 ||
            masterSrvCacheState().lastBoundWaterSceneDepthHeap != st.directPresentSrvMasterHeap)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MostDetailedMip = 0u;
            depthSrv.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(
                st.directPresentDepthD3D12, &depthSrv, masterCpuAt(kDirectNativeSceneDepthSrvSlot));
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeSceneDepthSrvSlot);
            masterSrvCacheState().lastBoundWaterSceneDepth = st.directPresentDepthD3D12;
            masterSrvCacheState().lastBoundWaterSceneDepthHeap = st.directPresentSrvMasterHeap;
        }

        D3D12_RESOURCE_DESC exclDesc = {};
        exclDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        exclDesc.Width = width;
        exclDesc.Height = height;
        exclDesc.DepthOrArraySize = 1;
        exclDesc.MipLevels = 1;
        exclDesc.Format = DXGI_FORMAT_R8_UNORM;
        exclDesc.SampleDesc.Count = 1u;
        exclDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE exclClear = {};
        exclClear.Format = DXGI_FORMAT_R8_UNORM;

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;

        if (ng.waterPreAlphaHdrD3D12 &&
            st.waterOpaqueShoreDepthD3D12 &&
            ng.waterTargetsWidth == width && ng.waterTargetsHeight == height &&
            st.waterOpaqueShoreDepthWidth == width && st.waterOpaqueShoreDepthHeight == height &&
            ng.waterPreAlphaFormat == worldHdrFormat)
        {
            ID3D12Resource* newExcl = ng.directTransientPool.ensureDynamicSlot(
                dev,
                firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion,
                exclDesc,
                &exclClear,
                firedodoCoreIsTransientAliasingEnabled(),
                deferFn,
                &deferCtx);
            if (!newExcl)
            {
                return false;
            }
            const bool exclChanged = (newExcl != ng.waterExclusionMaskD3D12);
            ng.waterExclusionMaskD3D12 = newExcl;
            if (exclChanged ||
                masterSrvCacheState().lastBoundWaterTargetsHeap != st.directPresentSrvMasterHeap ||
                masterSrvCacheState().lastBoundWaterOpaqueShoreDepth != st.waterOpaqueShoreDepthD3D12 ||
                masterSrvCacheState().lastBoundWaterOpaqueShoreDepthHeap != st.directPresentSrvMasterHeap)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = worldHdrFormat;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(
                    ng.waterPreAlphaHdrD3D12, &srvDesc, masterCpuAt(kDirectNativeWaterPreAlphaHdrSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterPreAlphaHdrSrvSlot);
                srvDesc.Format = DXGI_FORMAT_R8_UNORM;
                dev->CreateShaderResourceView(
                    ng.waterExclusionMaskD3D12, &srvDesc, masterCpuAt(kDirectNativeWaterExclusionMaskSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterExclusionMaskSrvSlot);
                srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
                dev->CreateShaderResourceView(
                    st.waterOpaqueShoreDepthD3D12, &srvDesc, masterCpuAt(kDirectNativeWaterOpaqueShoreDepthSrvSlot));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterOpaqueShoreDepthSrvSlot);
                if (exclChanged)
                {
                    D3D12_RENDER_TARGET_VIEW_DESC rtvView = {};
                    rtvView.Format = DXGI_FORMAT_R8_UNORM;
                    rtvView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                    dev->CreateRenderTargetView(
                        ng.waterExclusionMaskD3D12, &rtvView,
                        ng.waterExclusionRtvHeap->GetCPUDescriptorHandleForHeapStart());
                }
                masterSrvCacheState().lastBoundWaterTargetsHeap = st.directPresentSrvMasterHeap;
                masterSrvCacheState().lastBoundWaterOpaqueShoreDepth = st.waterOpaqueShoreDepthD3D12;
                masterSrvCacheState().lastBoundWaterOpaqueShoreDepthHeap = st.directPresentSrvMasterHeap;
            }
            return true;
        }

        auto retireOld = [&](ID3D12Resource*& res, U64 approxBytes) noexcept {
            if (!res) return;
            try
            {
                st.deferredReleaseQueue.push_back({res, st.directPresentFenceValue + 1u, approxBytes});
            }
            catch (...)
            {
                res->Release();
            }
            res = nullptr;
        };
        const U64 oldPx = static_cast<U64>(ng.waterTargetsWidth) * ng.waterTargetsHeight;
        const U64 oldShorePx =
            static_cast<U64>(st.waterOpaqueShoreDepthWidth) * st.waterOpaqueShoreDepthHeight;
        retireOld(ng.waterPreAlphaHdrD3D12, oldPx * 8u);
        ng.directTransientPool.retireSlot(
            firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion, deferFn, &deferCtx);
        ng.waterExclusionMaskD3D12 = nullptr;
        retireOld(st.waterOpaqueShoreDepthD3D12, oldShorePx * 4u);
        st.waterOpaqueShoreDepthWidth = 0u;
        st.waterOpaqueShoreDepthHeight = 0u;

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC preHdrDesc = {};
        preHdrDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        preHdrDesc.Width = width;
        preHdrDesc.Height = height;
        preHdrDesc.DepthOrArraySize = 1;
        preHdrDesc.MipLevels = 1;
        preHdrDesc.Format = worldHdrFormat;
        preHdrDesc.SampleDesc.Count = 1u;
        preHdrDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
        if (FAILED(kept::createWorldSurface(
                dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &preHdrDesc,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                &ng.waterPreAlphaHdrD3D12)) ||
            !ng.waterPreAlphaHdrD3D12)
        {
            return false;
        }
        (void)ng.waterPreAlphaHdrD3D12->SetName(L"Firedodo_WaterPreAlphaHdr");

        // The shared pool plans its surfaces later in the picture. Until then the views of this one are empty.
        const bool poolIsPlanned = !kept::store().together();
        ng.waterExclusionMaskD3D12 = !poolIsPlanned ? nullptr : ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion,
            exclDesc,
            &exclClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (poolIsPlanned && !ng.waterExclusionMaskD3D12)
        {
            retireOld(ng.waterPreAlphaHdrD3D12, static_cast<U64>(width) * height * 8u);
            return false;
        }

        D3D12_RESOURCE_DESC shoreDepthDesc = preHdrDesc;
        shoreDepthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        shoreDepthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        if (FAILED(kept::createWorldSurface(
                dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &shoreDepthDesc,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                &st.waterOpaqueShoreDepthD3D12)) ||
            !st.waterOpaqueShoreDepthD3D12)
        {
            retireOld(ng.waterPreAlphaHdrD3D12, static_cast<U64>(width) * height * 8u);
            ng.directTransientPool.retireSlot(
                firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion, deferFn, &deferCtx);
            ng.waterExclusionMaskD3D12 = nullptr;
            return false;
        }
        (void)st.waterOpaqueShoreDepthD3D12->SetName(L"Firedodo_WaterOpaqueShoreDepth");
        if (!ng.waterOpaqueShoreDepthDsvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC dsvHd = {};
            dsvHd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvHd.NumDescriptors = 1u;
            dsvHd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &dsvHd, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.waterOpaqueShoreDepthDsvHeap))) ||
                !ng.waterOpaqueShoreDepthDsvHeap)
            {
                ng.waterOpaqueShoreDepthDsvHeap = nullptr;
            }
            else
            {
                (void)ng.waterOpaqueShoreDepthDsvHeap->SetName(L"Firedodo_WaterOpaqueShoreDepthDsvHeap");
            }
        }
        if (ng.waterOpaqueShoreDepthDsvHeap)
        {
            D3D12_DEPTH_STENCIL_VIEW_DESC shoreDsv = {};
            shoreDsv.Format = DXGI_FORMAT_D32_FLOAT;
            shoreDsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dev->CreateDepthStencilView(
                st.waterOpaqueShoreDepthD3D12, &shoreDsv,
                ng.waterOpaqueShoreDepthDsvHeap->GetCPUDescriptorHandleForHeapStart());
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = worldHdrFormat;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MostDetailedMip = 0u;
        srvDesc.Texture2D.MipLevels = 1u;
        dev->CreateShaderResourceView(
            ng.waterPreAlphaHdrD3D12, &srvDesc, masterCpuAt(kDirectNativeWaterPreAlphaHdrSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterPreAlphaHdrSrvSlot);

        srvDesc.Format = DXGI_FORMAT_R8_UNORM;
        dev->CreateShaderResourceView(
            ng.waterExclusionMaskD3D12, &srvDesc, masterCpuAt(kDirectNativeWaterExclusionMaskSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterExclusionMaskSrvSlot);

        srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        dev->CreateShaderResourceView(
            st.waterOpaqueShoreDepthD3D12, &srvDesc, masterCpuAt(kDirectNativeWaterOpaqueShoreDepthSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterOpaqueShoreDepthSrvSlot);

        D3D12_RENDER_TARGET_VIEW_DESC rtvView = {};
        rtvView.Format = DXGI_FORMAT_R8_UNORM;
        rtvView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        dev->CreateRenderTargetView(
            ng.waterExclusionMaskD3D12, &rtvView,
            ng.waterExclusionRtvHeap->GetCPUDescriptorHandleForHeapStart());

        ng.waterTargetsWidth = width;
        ng.waterTargetsHeight = height;
        ng.waterPreAlphaFormat = worldHdrFormat;
        st.waterOpaqueShoreDepthWidth = width;
        st.waterOpaqueShoreDepthHeight = height;
        masterSrvCacheState().lastBoundWaterTargetsHeap = st.directPresentSrvMasterHeap;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepth = st.waterOpaqueShoreDepthD3D12;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepthHeap = st.directPresentSrvMasterHeap;
        return true;
    }

    bool ensureDirectNativePlanarMirrorTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 baseWidth,
        U32 baseHeight,
        DXGI_FORMAT worldHdrFormat,
        bool reverseMainDepth) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupPlanarMirror;
        if (!dev || !st.directPresentSrvMasterHeap || baseWidth == 0u || baseHeight == 0u ||
            worldHdrFormat == DXGI_FORMAT_UNKNOWN)
        {
            return false;
        }
        FiredodoRenderSettingsSnapshot rtSettingsFallback{};
        const S32 heroProbeRes = firedodoCoreActiveRenderSettings(rtSettingsFallback).renderHeroProbeResolution;
        const U32 configuredHeroMaxDim = static_cast<U32>(std::clamp<S32>(heroProbeRes, 64, 4096));
        const U32 maxBaseDim = std::max(baseWidth, baseHeight);
        // R80 (A11): Honor RenderHeroProbeResolution up to viewport long edge (remove 1024px hard cap).
        const U32 targetLongDim = std::clamp<U32>(configuredHeroMaxDim, 64u, std::max<U32>(64u, maxBaseDim));
        U32 mirrorW = std::clamp<U32>(baseWidth >> 1u, 64u, 2048u);
        U32 mirrorH = std::clamp<U32>(baseHeight >> 1u, 64u, 2048u);
        if (baseWidth >= baseHeight)
        {
            mirrorW = targetLongDim;
            mirrorH = std::clamp<U32>(
                static_cast<U32>(std::lround(static_cast<double>(targetLongDim) *
                    static_cast<double>(baseHeight) / static_cast<double>(baseWidth))),
                64u, 4096u);
        }
        else
        {
            mirrorH = targetLongDim;
            mirrorW = std::clamp<U32>(
                static_cast<U32>(std::lround(static_cast<double>(targetLongDim) *
                    static_cast<double>(baseWidth) / static_cast<double>(baseHeight))),
                64u, 4096u);
        }

        if (!ng.planarMirrorRtvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
            rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvDesc.NumDescriptors = 1u;
            if (FAILED(dev->CreateDescriptorHeap(
                    &rtvDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.planarMirrorRtvHeap))) || !ng.planarMirrorRtvHeap)
            {
                return false;
            }
            (void)ng.planarMirrorRtvHeap->SetName(L"Firedodo_PlanarMirrorRtvHeap");
        }
        if (!ng.planarMirrorDsvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC dsvDesc = {};
            dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvDesc.NumDescriptors = 1u;
            if (FAILED(dev->CreateDescriptorHeap(
                    &dsvDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.planarMirrorDsvHeap))) || !ng.planarMirrorDsvHeap)
            {
                return false;
            }
            (void)ng.planarMirrorDsvHeap->SetName(L"Firedodo_PlanarMirrorDsvHeap");
        }

        if (ng.planarMirrorHdrD3D12 && ng.planarMirrorDepthD3D12 &&
            ng.planarMirrorWidth == mirrorW && ng.planarMirrorHeight == mirrorH &&
            ng.planarMirrorHdrFormat == worldHdrFormat)
        {
            if (masterSrvCacheState().lastBoundPlanarMirrorHeap != st.directPresentSrvMasterHeap)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = worldHdrFormat;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;
                D3D12_CPU_DESCRIPTOR_HANDLE mirrorSrv =
                    st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                mirrorSrv.ptr +=
                    static_cast<SIZE_T>(kDirectNativePlanarMirrorSrvSlot) * st.directPresentSrvDescriptorSize;
                dev->CreateShaderResourceView(ng.planarMirrorHdrD3D12, &srvDesc, mirrorSrv);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativePlanarMirrorSrvSlot);
                masterSrvCacheState().lastBoundPlanarMirrorHeap = st.directPresentSrvMasterHeap;
            }
            return true;
        }

        auto retireOld = [&](ID3D12Resource*& res, U64 approxBytes) noexcept {
            if (!res) return;
            try
            {
                st.deferredReleaseQueue.push_back({res, st.directPresentFenceValue + 1u, approxBytes});
            }
            catch (...)
            {
                res->Release();
            }
            res = nullptr;
        };
        const U64 oldPx = static_cast<U64>(ng.planarMirrorWidth) * ng.planarMirrorHeight;
        retireOld(ng.planarMirrorHdrD3D12, oldPx * 8u);
        retireOld(ng.planarMirrorDepthD3D12, oldPx * 4u);

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC hdrDesc = {};
        hdrDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        hdrDesc.Width = mirrorW;
        hdrDesc.Height = mirrorH;
        hdrDesc.DepthOrArraySize = 1;
        hdrDesc.MipLevels = 1;
        hdrDesc.Format = worldHdrFormat;
        hdrDesc.SampleDesc.Count = 1u;
        hdrDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE hdrClear = {};
        hdrClear.Format = worldHdrFormat;
        std::copy_n(kDirectPresentHdrWorldClear, 4u, hdrClear.Color);
        if (FAILED(kept::createWorldSurface(
                dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &hdrDesc,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &hdrClear,
                &ng.planarMirrorHdrD3D12)) ||
            !ng.planarMirrorHdrD3D12)
        {
            return false;
        }
        (void)ng.planarMirrorHdrD3D12->SetName(L"Firedodo_PlanarMirrorHdr");

        D3D12_RESOURCE_DESC depDesc = hdrDesc;
        depDesc.Format = DXGI_FORMAT_D32_FLOAT;
        depDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE depClear = {};
        depClear.Format = DXGI_FORMAT_D32_FLOAT;
        depClear.DepthStencil.Depth = reverseMainDepth ? 0.0f : 1.0f;
        depClear.DepthStencil.Stencil = 0u;
        if (FAILED(kept::createWorldSurface(
                dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &depDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, &depClear,
                &ng.planarMirrorDepthD3D12)) ||
            !ng.planarMirrorDepthD3D12)
        {
            retireOld(ng.planarMirrorHdrD3D12, static_cast<U64>(mirrorW) * mirrorH * 8u);
            return false;
        }
        (void)ng.planarMirrorDepthD3D12->SetName(L"Firedodo_PlanarMirrorDepth");

        D3D12_RENDER_TARGET_VIEW_DESC rtvView = {};
        rtvView.Format = worldHdrFormat;
        rtvView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        dev->CreateRenderTargetView(
            ng.planarMirrorHdrD3D12, &rtvView,
            ng.planarMirrorRtvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvView = {};
        dsvView.Format = DXGI_FORMAT_D32_FLOAT;
        dsvView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dev->CreateDepthStencilView(
            ng.planarMirrorDepthD3D12, &dsvView,
            ng.planarMirrorDsvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = worldHdrFormat;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MostDetailedMip = 0u;
        srvDesc.Texture2D.MipLevels = 1u;
        D3D12_CPU_DESCRIPTOR_HANDLE mirrorSrv =
            st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
        mirrorSrv.ptr += static_cast<SIZE_T>(kDirectNativePlanarMirrorSrvSlot) * st.directPresentSrvDescriptorSize;
        dev->CreateShaderResourceView(ng.planarMirrorHdrD3D12, &srvDesc, mirrorSrv);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativePlanarMirrorSrvSlot);
        setD3D12PageableResidencyPriorityHigh(dev, ng.planarMirrorHdrD3D12);
        setD3D12PageableResidencyPriorityHigh(dev, ng.planarMirrorDepthD3D12);

        ng.planarMirrorWidth = mirrorW;
        ng.planarMirrorHeight = mirrorH;
        ng.planarMirrorHdrFormat = worldHdrFormat;
        masterSrvCacheState().lastBoundPlanarMirrorHeap = st.directPresentSrvMasterHeap;
        return true;
    }


    bool ensureDirectNativeWaveCGtaoTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 renderW,
        U32 renderH) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupGtao;
        if (!dev || !st.directPresentSrvMasterHeap || st.directPresentSrvDescriptorSize == 0u ||
            renderW == 0u || renderH == 0u || ng.gtaoPsoInitFailed)
        {
            return false;
        }

        if (!ng.gtaoRootSig || !ng.gtaoHorizonPso || !ng.gtaoBlurPso)
        {
            if (!ng.gtaoRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange01 = {};
                srvRange01.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange01.NumDescriptors = 2u; // t0 = SceneDepth, t1 = ThinGBuffer
                srvRange01.BaseShaderRegister = 0u;
                srvRange01.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_DESCRIPTOR_RANGE srvRange2 = {};
                srvRange2.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange2.NumDescriptors = 1u; // t2 = GtaoRaw (bound only in spatial blur pass)
                srvRange2.BaseShaderRegister = 2u;
                srvRange2.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_ROOT_PARAMETER params[3] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                params[0].Constants.ShaderRegister = 0u;
                params[0].Constants.Num32BitValues = sizeof(WaveCGtaoConstants) / 4u;
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable.NumDescriptorRanges = 1u;
                params[1].DescriptorTable.pDescriptorRanges = &srvRange01;
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[2].DescriptorTable.NumDescriptorRanges = 1u;
                params[2].DescriptorTable.pDescriptorRanges = &srvRange2;
                params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_STATIC_SAMPLER_DESC pointClamp = {};
                pointClamp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                pointClamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointClamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointClamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointClamp.MaxAnisotropy = 1u;
                pointClamp.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
                pointClamp.MaxLOD = D3D12_FLOAT32_MAX;
                pointClamp.ShaderRegister = 0u;
                pointClamp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = params;
                rsDesc.NumStaticSamplers = 1u;
                rsDesc.pStaticSamplers = &pointClamp;
                rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        dev, rsDesc, L"Firedodo_WaveCGtaoRootSig", ng.gtaoRootSig))
                {
                    LL_WARNS("Firedodo") << "[FiredodoGTAO] Init failed: CreateRootSignature (RS 1.1) failed." << LL_ENDL;
                    ng.gtaoPsoInitFailed = true;
                    return false;
                }
            }

            static constexpr char kWaveCGtaoHlsl[] = R"(
cbuffer GtaoCb : register(b0)
{
    float4 gViewRow0;
    float4 gViewRow1;
    float4 gViewRow2;
    float  gProjScaleX;
    float  gProjScaleY;
    float  gNearZ;
    float  gFarZ;
    uint   gRenderW;
    uint   gRenderH;
    uint   gReverseZ;
    uint   gFrameIndex;
    float  gSsaoFactor;
    float  gSsaoEffect;
    float  gGtaoRadiusMeters;
    float  gSsaoMaxScale;
};

Texture2D<float>  tSceneDepth : register(t0);
Texture2D<float4> tThinGBuf   : register(t1);
Texture2D<float4> tGtaoRaw    : register(t2);
SamplerState      sPointClamp : register(s0);

float4 VSGtaoFullScreen(uint vid : SV_VertexID) : SV_Position
{
    float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

float gtaoLinearizeDepth(float hwZ)
{
    float n = max(gNearZ, 0.01);
    float f = max(gFarZ, n + 1.0);
    if (gReverseZ != 0u)
    {
        float zRev = clamp(hwZ, 0.0, 1.0);
        return (n * f) / max(n + zRev * (f - n), 1e-6);
    }
    float zStd = clamp(hwZ, 0.0, 1.0);
    return (n * f) / max(f - zStd * (f - n), 1e-6);
}

float3 gtaoDecodeViewNormal(float2 octUnorm)
{
    float2 e = octUnorm * 2.0 - 1.0;
    float3 n = float3(e.x, e.y, 1.0 - abs(e.x) - abs(e.y));
    if (n.z < 0.0)
    {
        float2 sgn = float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * sgn;
    }
    float lenSq = dot(n, n);
    n = (lenSq > 1e-10) ? (n * rsqrt(lenSq)) : float3(0.0, 0.0, 1.0);
    float3 nVs = float3(dot(gViewRow0.xyz, n), dot(gViewRow1.xyz, n), dot(gViewRow2.xyz, n));
    float vsLenSq = dot(nVs, nVs);
    return (vsLenSq > 1e-10) ? (nVs * rsqrt(vsLenSq)) : float3(0.0, 0.0, 1.0);
}

float3 gtaoReconstructViewPos(float2 uv, float zLin)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    ndc += float2(gViewRow0.w, gViewRow1.w); // the camera looks beside the middle of the window
    float sx = max(gProjScaleX, 0.1);
    float sy = max(gProjScaleY, 0.1);
    return float3(ndc.x * zLin / sx, ndc.y * zLin / sy, -zLin);
}

float gtaoFastAcos(float x)
{
    float ax = abs(clamp(x, -1.0, 1.0));
    float res = -0.156583 * ax + 1.5707963;
    res *= sqrt(max(1.0 - ax, 0.0));
    return (x >= 0.0) ? res : (3.14159265 - res);
}

// R83 (B11): True XeGTAO two-horizon cosine-weighted visibility arc integral (Jimenez 2016 / Intel XeGTAO).
float gtaoIntegrateArc(float h1, float h2, float nAngle)
{
    float cosN = cos(nAngle);
    float sinN = sin(nAngle);
    float a1 = -cos(2.0 * h1 - nAngle) + cosN + 2.0 * h1 * sinN;
    float a2 = -cos(2.0 * h2 - nAngle) + cosN + 2.0 * h2 * sinN;
    return 0.25 * (a1 + a2);
}

float3 gtaoViewToWorldDir(float3 vDir)
{
    float3 w = float3(
        gViewRow0.x * vDir.x + gViewRow1.x * vDir.y + gViewRow2.x * vDir.z,
        gViewRow0.y * vDir.x + gViewRow1.y * vDir.y + gViewRow2.y * vDir.z,
        gViewRow0.z * vDir.x + gViewRow1.z * vDir.y + gViewRow2.z * vDir.z);
    float lenSq = dot(w, w);
    return (lenSq > 1e-10) ? (w * rsqrt(lenSq)) : float3(0.0, 0.0, 1.0);
}

float4 PSGtaoHorizonMain(float4 p : SV_Position) : SV_Target
{
    int2 px = clamp(int2(p.xy), int2(0, 0), int2(max(int(gRenderW) - 1, 0), max(int(gRenderH) - 1, 0)));
    float hwZ = tSceneDepth.Load(int3(px, 0));
    bool isSky = (gReverseZ != 0u) ? (hwZ <= 1e-6) : (hwZ >= 0.999999);
    if (isSky)
    {
        return float4(1.0, 0.5, 0.5, 1.0);
    }

    float zCenter = gtaoLinearizeDepth(hwZ);
    float3 N = gtaoDecodeViewNormal(tThinGBuf.Load(int3(px, 0)).xy);
    float2 invRes = 1.0 / float2(max(gRenderW, 1u), max(gRenderH, 1u));
    float2 uv = (float2(px) + 0.5) * invRes;
    float3 P = gtaoReconstructViewPos(uv, zCenter);
    float3 V = normalize(-P);
    // R79c: Flip back-facing double-sided card normals cleanly face-forward instead of grazing deflection.
    if (dot(N, V) < 0.0)
    {
        N = -N;
    }
    float3 worldNDefault = gtaoViewToWorldDir(N);
    if (zCenter >= gFarZ * 0.98)
    {
        return float4(1.0, saturate(worldNDefault * 0.5 + 0.5));
    }

    // R83 (B11) + R108: Physical world-space radius in meters (default 0.85m), capped at 56px with
    // distance-aware foreground thickness rejection so avatars ~2m in front of walls/ground do not cast an AO silhouette aura.
    float worldRad = clamp(gGtaoRadiusMeters, 0.25, 3.5);
    float maxPxCap = (gSsaoMaxScale > 4.0)
        ? clamp(gSsaoMaxScale, 16.0, 56.0)
        : clamp(gSsaoMaxScale * 48.0, 16.0, 56.0);
    float projPxRadius = worldRad * max(gProjScaleY, 0.25) * 0.5 * float(gRenderH) / max(zCenter, 0.20);
    float radiusPx = clamp(projPxRadius, 2.5, maxPxCap);
    float effWorldRad = max(worldRad, (radiusPx * zCenter) / max(0.5 * float(gRenderH) * max(gProjScaleY, 0.25), 1.0));
    float falloffStart = effWorldRad * 0.20;
    float falloffEnd = effWorldRad;
    float invFalloffRange = 1.0 / max(falloffEnd - falloffStart, 1e-4);
    float thinObjThresh = clamp(min(effWorldRad * 0.50, zCenter * 0.14), 0.16, max(effWorldRad * 0.55, 0.22));

    // Spatial 4x4 Bayer rotation + golden-ratio radial jitter for clean 4x4 bilateral denoising.
    uint2 bxy = uint2(px) & 3u;
    uint bayer16 = ((bxy.y & 1u) << 3u) | ((bxy.x & 1u) << 2u) | ((bxy.y & 2u) >> 0u) | ((bxy.x & 2u) >> 1u);
    float rotNoise = (float(bayer16) + 0.5) * (1.0 / 16.0);
    float stepJitter = frac(rotNoise * 3.73 + 0.25);

    const float kHalfPi = 1.57079632679;
    float visSum = 0.0;
    float weightSum = 0.0;
    float3 bentNormalVs = float3(0.0, 0.0, 0.0);

    // 3 slice orientations x 2 opposing directions x 4 steps = 24 taps (XeGTAO Medium/High quality).
    [unroll]
    for (uint slice = 0u; slice < 3u; ++slice)
    {
        float phi = (float(slice) + rotNoise) * (3.14159265 / 3.0);
        float cPhi = cos(phi);
        float sPhi = sin(phi);
        float2 dirUv = float2(cPhi, -sPhi);
        float3 sliceDirVs = float3(cPhi, sPhi, 0.0);
        float3 orthoDirVs = sliceDirVs - dot(sliceDirVs, V) * V;
        float orthoLenSq = dot(orthoDirVs, orthoDirVs);
        orthoDirVs = (orthoLenSq > 1e-8) ? (orthoDirVs * rsqrt(orthoLenSq)) : sliceDirVs;
        float3 axisVs = normalize(cross(orthoDirVs, V));
        float3 projN = N - axisVs * dot(N, axisVs);
        float projNLen = max(length(projN), 1e-4);
        float cosGamma = clamp(dot(projN, V) / projNLen, -1.0, 1.0);
        float signGamma = (dot(projN, orthoDirVs) >= 0.0) ? 1.0 : -1.0;
        float gamma = signGamma * gtaoFastAcos(cosGamma);

        // R95: True Intel XeGTAO tangent-horizon baseline per side so radial falloff fades to zero occlusion
        // (surface tangent horizon), NOT -1.0 (which previously killed AO across the outer 50-65% of radius).
        float sinGamma = sin(gamma);
        float cosH1 = -sinGamma;
        float cosH2 = sinGamma;

        [unroll]
        for (uint side = 0u; side < 2u; ++side)
        {
            float sideSign = (side == 0u) ? 1.0 : -1.0;
            float lowHorizonCos = (side == 0u) ? -sinGamma : sinGamma;
            float maxCosH = lowHorizonCos;
            [unroll]
            for (uint s = 1u; s <= 4u; ++s)
            {
                float fracStep = (float(s) - 0.5 + 0.45 * stepJitter) * 0.25;
                float stepDistPx = max(1.0, radiusPx * (fracStep * fracStep * 0.65 + fracStep * 0.35));
                float2 uvTap = clamp(uv + (dirUv * sideSign * stepDistPx) * invRes, 0.5 * invRes, 1.0 - 0.5 * invRes);
                float hwTap = tSceneDepth.SampleLevel(sPointClamp, uvTap, 0.0);
                bool tapSky = (gReverseZ != 0u) ? (hwTap <= 1e-6) : (hwTap >= 0.999999);
                if (!tapSky)
                {
                    float zTap = gtaoLinearizeDepth(hwTap);
                    float3 Ptap = gtaoReconstructViewPos(uvTap, zTap);
                    float3 delta = Ptap - P;
                    float distSq = dot(delta, delta);
                    if (distSq > 1e-6)
                    {
                        float dist = sqrt(distSq);
                        float rawCosH = dot(delta, V) / dist;
                        float radialFalloff = saturate((falloffEnd - dist) * invFalloffRange);
                        // Thin-object thickness heuristic: reject thin foreground poles/limbs floating far in front of background.
                        float behindDist = max(zCenter - zTap, 0.0);
                        float thinAtten = 1.0 - smoothstep(thinObjThresh, thinObjThresh * 2.0, behindDist);
                        float effWeight = radialFalloff * thinAtten;
                        float weightedCosH = lerp(lowHorizonCos, rawCosH, effWeight);
                        maxCosH = max(maxCosH, weightedCosH);
                    }
                }
            }
            if (side == 0u) cosH1 = maxCosH;
            else            cosH2 = maxCosH;
        }

        // R95: True Jimenez 2016 / Intel XeGTAO horizon clamping (angles measured from V, clamped to [gamma - pi/2, gamma + pi/2]).
        float h1 = clamp(gtaoFastAcos(cosH1), gamma - kHalfPi, gamma + kHalfPi);
        float h2 = clamp(-gtaoFastAcos(cosH2), gamma - kHalfPi, gamma + kHalfPi);
        float sliceVis = saturate(gtaoIntegrateArc(h2, h1, gamma));
        visSum += sliceVis * projNLen;
        weightSum += projNLen;

        // Bent normal accumulation along unoccluded slice bisector (Jimenez 2016 Eq. 11).
        float bentAngle = 0.5 * (h1 + h2);
        float3 sliceBent = V * cos(bentAngle) + orthoDirVs * sin(bentAngle);
        bentNormalVs += sliceBent * (projNLen * max(sliceVis, 0.05));
    }

    float rawVis = (weightSum > 1e-4) ? saturate(visSum / weightSum) : 1.0;
    float strength = clamp(gSsaoFactor * (1.0 / 0.30), 0.25, 2.5);
    float vis = saturate(pow(rawVis, 0.85 * strength));
    // Multi-bounce albedo-neutral GTAO energy compensation (Jimenez 2016)
    float multiBounce = vis / max(1.0 - 0.35 * (1.0 - vis), 0.25);
    float finalAo = saturate(lerp(vis, multiBounce, 0.40));

    float bnLenSq = dot(bentNormalVs, bentNormalVs);
    float3 bentVsNorm = (bnLenSq > 1e-8) ? normalize(lerp(N, bentNormalVs * rsqrt(bnLenSq), 0.85)) : N;
    float3 bentWorldN = gtaoViewToWorldDir(bentVsNorm);
    return float4(finalAo, saturate(bentWorldN * 0.5 + 0.5));
}

float4 PSGtaoSpatialBlurMain(float4 p : SV_Position) : SV_Target
{
    int2 maxPx = int2(max(int(gRenderW) - 1, 0), max(int(gRenderH) - 1, 0));
    int2 px = clamp(int2(p.xy), int2(0, 0), maxPx);
    float hwCenter = tSceneDepth.Load(int3(px, 0));
    bool isSky = (gReverseZ != 0u) ? (hwCenter <= 1e-6) : (hwCenter >= 0.999999);
    if (isSky)
    {
        return float4(1.0, 0.5, 0.5, 1.0);
    }

    float zCenter = gtaoLinearizeDepth(hwCenter);
    float3 nCenter = gtaoDecodeViewNormal(tThinGBuf.Load(int3(px, 0)).xy);
    if (nCenter.z < 0.0)
    {
        nCenter = -nCenter;
    }
    float invDepthSigma = 1.0 / max(0.025 * zCenter, 0.015);

    float sumAo = 0.0;
    float3 sumBent = float3(0.0, 0.0, 0.0);
    float sumW = 0.0;
    [unroll]
    for (int oy = -1; oy <= 2; ++oy)
    {
        [unroll]
        for (int ox = -1; ox <= 2; ++ox)
        {
            int2 q = clamp(px + int2(ox, oy), int2(0, 0), maxPx);
            float4 gtaoTap = tGtaoRaw.Load(int3(q, 0));
            float hwTap = tSceneDepth.Load(int3(q, 0));
            bool qSky = (gReverseZ != 0u) ? (hwTap <= 1e-6) : (hwTap >= 0.999999);
            if (!qSky)
            {
                float zTap = gtaoLinearizeDepth(hwTap);
                float3 nTap = gtaoDecodeViewNormal(tThinGBuf.Load(int3(q, 0)).xy);
                if (nTap.z < 0.0)
                {
                    nTap = -nTap;
                }
                float wDepth = exp(-abs(zTap - zCenter) * invDepthSigma);
                float nCos = saturate(dot(nTap, nCenter));
                float wNorm = nCos * nCos * nCos * nCos;
                float wSpatial = (ox >= 0 && ox <= 1 && oy >= 0 && oy <= 1) ? 1.25 : 0.85;
                float w = wDepth * max(wNorm, 1e-3) * wSpatial;
                sumAo += gtaoTap.r * w;
                sumBent += (gtaoTap.gba * 2.0 - 1.0) * w;
                sumW += w;
            }
        }
    }
    if (sumW > 1e-5)
    {
        float outAo = saturate(sumAo / sumW);
        float bLenSq = dot(sumBent, sumBent);
        float3 outBent = (bLenSq > 1e-8) ? (sumBent * rsqrt(bLenSq)) : gtaoViewToWorldDir(nCenter);
        return float4(outAo, saturate(outBent * 0.5 + 0.5));
    }
    return tGtaoRaw.Load(int3(px, 0));
}
)";
            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            std::vector<std::uint8_t> gtaoVs, gtaoHorizPs, gtaoBlurPs;
            const std::size_t gtaoLen = sizeof(kWaveCGtaoHlsl) - 1u;
            if (!firedodoCompileD3D12HlslBytecode(
                    dev, "wavec_gtao_vs_v1", kWaveCGtaoHlsl, gtaoLen, "VSGtaoFullScreen", "vs", true, gtaoVs) ||
                !firedodoCompileD3D12HlslBytecode(
                    dev, "wavec_gtao_horizon_ps_v6", kWaveCGtaoHlsl, gtaoLen, "PSGtaoHorizonMain", "ps", true, gtaoHorizPs) ||
                !firedodoCompileD3D12HlslBytecode(
                    dev, "wavec_gtao_blur_ps_v3", kWaveCGtaoHlsl, gtaoLen, "PSGtaoSpatialBlurMain", "ps", true, gtaoBlurPs))
            {
                LL_WARNS("Firedodo") << "[FiredodoGTAO] Init failed: HLSL bytecode compile error; GTAO disabled for session." << LL_ENDL;
                ng.gtaoPsoInitFailed = true;
                return false;
            }
            saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);

            D3D12_GRAPHICS_PIPELINE_STATE_DESC pDesc = {};
            pDesc.pRootSignature = ng.gtaoRootSig;
            pDesc.VS = {gtaoVs.data(), gtaoVs.size()};
            auto& rt0 = pDesc.BlendState.RenderTarget[0];
            rt0.BlendEnable = FALSE;
            rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pDesc.SampleMask = UINT_MAX;
            pDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pDesc.RasterizerState.DepthClipEnable = TRUE;
            pDesc.DepthStencilState.DepthEnable = FALSE;
            pDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pDesc.NumRenderTargets = 1u;
            pDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pDesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
            pDesc.SampleDesc.Count = 1u;

            if (!ng.gtaoHorizonPso)
            {
                pDesc.PS = {gtaoHorizPs.data(), gtaoHorizPs.size()};
                const HRESULT hrHoriz = ::firedodoLoadOrCreateGraphicsPso(dev, L"ng_gtao_horizon_pso_v4", pDesc, &ng.gtaoHorizonPso);
                if (FAILED(hrHoriz) || !ng.gtaoHorizonPso)
                {
                    LL_WARNS("Firedodo") << "[FiredodoGTAO] Init failed: horizon PSO create hr=0x"
                                         << std::hex << static_cast<unsigned long>(hrHoriz) << std::dec << LL_ENDL;
                    ng.gtaoPsoInitFailed = true;
                    return false;
                }
            }
            if (!ng.gtaoBlurPso)
            {
                pDesc.PS = {gtaoBlurPs.data(), gtaoBlurPs.size()};
                const HRESULT hrBlur = ::firedodoLoadOrCreateGraphicsPso(dev, L"ng_gtao_blur_pso_v2", pDesc, &ng.gtaoBlurPso);
                if (FAILED(hrBlur) || !ng.gtaoBlurPso)
                {
                    LL_WARNS("Firedodo") << "[FiredodoGTAO] Init failed: blur PSO create hr=0x"
                                         << std::hex << static_cast<unsigned long>(hrBlur) << std::dec << LL_ENDL;
                    ng.gtaoPsoInitFailed = true;
                    return false;
                }
            }
        }

        if (!ng.gtaoRtvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
            rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvDesc.NumDescriptors = 2u; // [0] = gtaoRawTex, [1] = gtaoOcclusionTex
            rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &rtvDesc, __uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&ng.gtaoRtvHeap))) ||
                !ng.gtaoRtvHeap)
            {
                return false;
            }
            (void)ng.gtaoRtvHeap->SetName(L"Firedodo_GtaoRtvHeap");
            ng.gtaoRtvStride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }

        D3D12_RESOURCE_DESC r8Desc = {};
        r8Desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        r8Desc.Width = renderW;
        r8Desc.Height = renderH;
        r8Desc.DepthOrArraySize = 1;
        r8Desc.MipLevels = 1;
        r8Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        r8Desc.SampleDesc.Count = 1u;
        r8Desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE whiteClear = {};
        whiteClear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        whiteClear.Color[0] = 1.0f;
        whiteClear.Color[1] = 0.5f;
        whiteClear.Color[2] = 0.5f;
        whiteClear.Color[3] = 1.0f;

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;
        ID3D12Resource* newRaw = ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::GtaoRaw,
            r8Desc,
            &whiteClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        ID3D12Resource* newOcc = ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::GtaoOcclusion,
            r8Desc,
            &whiteClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (!newRaw || !newOcc)
        {
            if (!newRaw) ng.gtaoRawTex = nullptr;
            if (!newOcc) ng.gtaoOcclusionTex = nullptr;
            return false;
        }

        const bool gtaoChanged =
            (ng.gtaoRawTex != newRaw || ng.gtaoOcclusionTex != newOcc ||
             ng.gtaoWidth != renderW || ng.gtaoHeight != renderH);
        ng.gtaoRawTex = newRaw;
        ng.gtaoOcclusionTex = newOcc;

        if (!gtaoChanged)
        {
            if (masterSrvCacheState().lastBoundGtaoTargetsHeap != st.directPresentSrvMasterHeap)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;
                D3D12_CPU_DESCRIPTOR_HANDLE gtaoMasterSrv =
                    st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                gtaoMasterSrv.ptr +=
                    static_cast<SIZE_T>(kDirectNativeGtaoOcclusionSrvSlot) * st.directPresentSrvDescriptorSize;
                dev->CreateShaderResourceView(ng.gtaoOcclusionTex, &srvDesc, gtaoMasterSrv);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeGtaoOcclusionSrvSlot);
                masterSrvCacheState().lastBoundGtaoTargetsHeap = st.directPresentSrvMasterHeap;
            }
            return true;
        }

        D3D12_RENDER_TARGET_VIEW_DESC rtvView = {};
        rtvView.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtvView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv0 = ng.gtaoRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv1 = rtv0;
        rtv1.ptr += static_cast<SIZE_T>(ng.gtaoRtvStride);
        dev->CreateRenderTargetView(ng.gtaoRawTex, &rtvView, rtv0);
        dev->CreateRenderTargetView(ng.gtaoOcclusionTex, &rtvView, rtv1);

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MostDetailedMip = 0u;
        srvDesc.Texture2D.MipLevels = 1u;
        D3D12_CPU_DESCRIPTOR_HANDLE gtaoMasterSrv =
            st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
        gtaoMasterSrv.ptr +=
            static_cast<SIZE_T>(kDirectNativeGtaoOcclusionSrvSlot) * st.directPresentSrvDescriptorSize;
        dev->CreateShaderResourceView(ng.gtaoOcclusionTex, &srvDesc, gtaoMasterSrv);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeGtaoOcclusionSrvSlot);

        ng.gtaoWidth = renderW;
        ng.gtaoHeight = renderH;
        masterSrvCacheState().lastBoundGtaoTargetsHeap = st.directPresentSrvMasterHeap;
        return true;
    }

    bool ensureDirectNativeWaveCResolveDepthPsoLocked(ID3D12Device* dev) noexcept
    {
        auto& ng = nextGenState();
        if (!dev || ng.resolveWorldDepthPsoInitFailed) return false;
        if (ng.resolveWorldDepthRootSig && ng.resolveWorldDepthStdPso &&
            ng.resolveWorldDepthRevPso)
        {
            return true;
        }

        if (!ng.resolveWorldDepthRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 1u;
            srvRange.BaseShaderRegister = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.Num32BitValues = 4u; // srcW, srcH, dstW, dstH
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 0u;
            rsDesc.pStaticSamplers = nullptr;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_ResolveWorldDepthRootSig", ng.resolveWorldDepthRootSig))
            {
                ng.resolveWorldDepthPsoInitFailed = true;
                return false;
            }
        }

        static constexpr char kWaveCResolveDepthHlsl[] = R"(
cbuffer ResolveDepthCb : register(b0)
{
    uint gSrcW;
    uint gSrcH;
    uint gDstW;
    uint gDstH;
};

Texture2D<float> tWorldDepth : register(t0);

float4 VSResolveDepthFullScreen(uint vid : SV_VertexID) : SV_Position
{
    float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

void sample2x2WorldDepth(float2 dstPos, out float dMin, out float dMax)
{
    float2 uv = dstPos / float2(max(gDstW, 1u), max(gDstH, 1u));
    float2 srcCoord = uv * float2(max(gSrcW, 1u), max(gSrcH, 1u)) - 0.5;
    int2 basePx = int2(floor(srcCoord));
    int2 maxPx = int2(max(int(gSrcW) - 1, 0), max(int(gSrcH) - 1, 0));
    int2 p00 = clamp(basePx,               int2(0, 0), maxPx);
    int2 p10 = clamp(basePx + int2(1, 0),  int2(0, 0), maxPx);
    int2 p01 = clamp(basePx + int2(0, 1),  int2(0, 0), maxPx);
    int2 p11 = clamp(basePx + int2(1, 1),  int2(0, 0), maxPx);
    float d00 = tWorldDepth.Load(int3(p00, 0));
    float d10 = tWorldDepth.Load(int3(p10, 0));
    float d01 = tWorldDepth.Load(int3(p01, 0));
    float d11 = tWorldDepth.Load(int3(p11, 0));
    dMin = min(min(d00, d10), min(d01, d11));
    dMax = max(max(d00, d10), max(d01, d11));
}

float PSResolveDepthStdZ(float4 p : SV_Position) : SV_Depth
{
    float dMin, dMax;
    sample2x2WorldDepth(p.xy, dMin, dMax);
    return clamp(dMin, 0.0, 1.0);
}

float PSResolveDepthRevZ(float4 p : SV_Position) : SV_Depth
{
    float dMin, dMax;
    sample2x2WorldDepth(p.xy, dMin, dMax);
    return clamp(dMax, 0.0, 1.0);
}
)";
        const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
        const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
        std::vector<std::uint8_t> resVs, stdPs, revPs;
        const std::size_t resLen = sizeof(kWaveCResolveDepthHlsl) - 1u;
        if (!firedodoCompileD3D12HlslBytecode(
                dev, "wavec_res_depth_vs_v1", kWaveCResolveDepthHlsl, resLen, "VSResolveDepthFullScreen", "vs", true, resVs) ||
            !firedodoCompileD3D12HlslBytecode(
                dev, "wavec_res_depth_std_ps_v1", kWaveCResolveDepthHlsl, resLen, "PSResolveDepthStdZ", "ps", true, stdPs) ||
            !firedodoCompileD3D12HlslBytecode(
                dev, "wavec_res_depth_rev_ps_v1", kWaveCResolveDepthHlsl, resLen, "PSResolveDepthRevZ", "ps", true, revPs))
        {
            ng.resolveWorldDepthPsoInitFailed = true;
            return false;
        }
        saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);

        D3D12_GRAPHICS_PIPELINE_STATE_DESC dDesc = {};
        dDesc.pRootSignature = ng.resolveWorldDepthRootSig;
        dDesc.VS = {resVs.data(), resVs.size()};
        dDesc.SampleMask = UINT_MAX;
        dDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        dDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        dDesc.RasterizerState.DepthClipEnable = TRUE;
        dDesc.DepthStencilState.DepthEnable = TRUE;
        dDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        dDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        dDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        dDesc.NumRenderTargets = 0u;
        dDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        dDesc.SampleDesc.Count = 1u;

        if (!ng.resolveWorldDepthStdPso)
        {
            dDesc.PS = {stdPs.data(), stdPs.size()};
            if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                    dev, L"ng_resolve_world_depth_std_pso_v1", dDesc, &ng.resolveWorldDepthStdPso)) ||
                !ng.resolveWorldDepthStdPso)
            {
                ng.resolveWorldDepthPsoInitFailed = true;
                return false;
            }
        }
        if (!ng.resolveWorldDepthRevPso)
        {
            dDesc.PS = {revPs.data(), revPs.size()};
            if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                    dev, L"ng_resolve_world_depth_rev_pso_v1", dDesc, &ng.resolveWorldDepthRevPso)) ||
                !ng.resolveWorldDepthRevPso)
            {
                ng.resolveWorldDepthPsoInitFailed = true;
                return false;
            }
        }
        return true;
    }

    bool ensureDirectNativeDxrCompositePsoLocked(ID3D12Device* dev) noexcept
    {
        auto& ng = nextGenState();
        if (!dev || ng.dxrCompositeInitFailed)
        {
            return false;
        }
        if (ng.dxrCompositeRootSig && ng.dxrCompositePso)
        {
            return true;
        }
        if (!ng.dxrCompositeRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 11u;
            srvRange.BaseShaderRegister = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[0].DescriptorTable.NumDescriptorRanges = 1u;
            params[0].DescriptorTable.pDescriptorRanges = &srvRange;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[1].Constants.ShaderRegister = 0u;
            params[1].Constants.RegisterSpace = 0u;
            params[1].Constants.Num32BitValues = 5u;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_DxrCompositeRootSig", ng.dxrCompositeRootSig))
            {
                ng.dxrCompositeInitFailed = true;
                return false;
            }
        }
        if (!ng.dxrCompositePso)
        {
            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            const char* hlsl = firedodoGetDxrHdrReflectionCompositeHlsl();
            const std::size_t hlslLen = hlsl ? std::strlen(hlsl) : 0u;
            std::vector<std::uint8_t> compVs, compPs;
            if (!hlsl || hlslLen == 0u ||
                !firedodoCompileD3D12HlslBytecode(
                    dev, "dxr_hdr_refl_comp_vs_v2", hlsl, hlslLen, "VSDxrHdrCompositeFullScreen", "vs", true, compVs) ||
                !firedodoCompileD3D12HlslBytecode(
                    dev, "dxr_hdr_refl_comp_ps_v21", hlsl, hlslLen, "PSDxrHdrComposite", "ps", true, compPs))
            {
                ng.dxrCompositeInitFailed = true;
                return false;
            }
            saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);

            D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
            psoDesc.pRootSignature = ng.dxrCompositeRootSig;
            psoDesc.VS = {compVs.data(), compVs.size()};
            psoDesc.PS = {compPs.data(), compPs.size()};
            // Phase 2 (F1/F7): Pure additive blend (signed HDR RTV) preserves foreground alpha/glass color
            // untouched while subtracting exact raster indirect terms and scaling RT energy by transmittance T.
            psoDesc.BlendState.RenderTarget[0].BlendEnable = TRUE;
            psoDesc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
            psoDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
            psoDesc.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
            psoDesc.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ZERO;
            psoDesc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
            psoDesc.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
            psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            psoDesc.SampleMask = UINT_MAX;
            psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            psoDesc.NumRenderTargets = 1u;
            psoDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            psoDesc.SampleDesc.Count = 1u;
            if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                    dev, L"ng_dxr_composite_pso_v19", psoDesc, &ng.dxrCompositePso)) ||
                !ng.dxrCompositePso)
            {
                ng.dxrCompositeInitFailed = true;
                return false;
            }
        }
        return true;
    }

    bool ensureDirectNativePhase2TargetsReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        bool needIndirectSplit) noexcept
    {
        auto& ng = nextGenState();
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || width == 0u || height == 0u || !st.directPresentSrvMasterHeap || st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        const U32 halfW = (width + 1u) / 2u;
        const U32 halfH = (height + 1u) / 2u;
        const bool needSizeRebuild = (ng.phase2TargetsWidth != width || ng.phase2TargetsHeight != height);
        const bool needOpt = (ng.alphaOpticalDepthD3D12 == nullptr) || needSizeRebuild;
        const bool needSplit = needIndirectSplit && (ng.rasterDiffAmbD3D12 == nullptr || ng.rasterSpecIblD3D12 == nullptr || needSizeRebuild);
        const bool needWaterRt =
            (ng.waterRtSurfD3D12 == nullptr || ng.waterRtPrevReflD3D12 == nullptr ||
             ng.waterRtHalfReflD3D12 == nullptr || ng.waterRtHalfWidth != halfW ||
             ng.waterRtHalfHeight != halfH || needSizeRebuild);
        if (!needOpt && !needSplit && !needWaterRt && ng.phase2ClearCpuHeap != nullptr)
        {
            return true;
        }
        if (!ng.phase2ClearCpuHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC hd = {};
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            hd.NumDescriptors = 5u;
            hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &hd, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.phase2ClearCpuHeap))) ||
                !ng.phase2ClearCpuHeap)
            {
                ng.phase2ClearCpuHeap = nullptr;
                return false;
            }
            (void)ng.phase2ClearCpuHeap->SetName(L"Firedodo_Phase2ClearCpuHeap");
        }
        auto retireOld = [&](ID3D12Resource*& res, U64 approxBytes) noexcept {
            if (!res) return;
            try
            {
                st.deferredReleaseQueue.push_back({res, st.directPresentFenceValue + 1u, approxBytes});
            }
            catch (...)
            {
                res->Release();
            }
            res = nullptr;
        };
        if (needSizeRebuild)
        {
            const U64 oldPx = static_cast<U64>(ng.phase2TargetsWidth) * ng.phase2TargetsHeight;
            const U64 oldHalfPx = static_cast<U64>(ng.waterRtHalfWidth) * ng.waterRtHalfHeight;
            retireOld(ng.alphaOpticalDepthD3D12, oldPx * 4u);
            retireOld(ng.rasterDiffAmbD3D12, oldPx * 8u);
            retireOld(ng.rasterSpecIblD3D12, oldPx * 8u);
            retireOld(ng.waterRtSurfD3D12, oldPx * 8u);
            retireOld(ng.waterRtPrevReflD3D12, oldPx * 8u);
            retireOld(ng.waterRtHalfReflD3D12, oldHalfPx * 8u);
            ng.phase2TargetsWidth = 0u;
            ng.phase2TargetsHeight = 0u;
            ng.waterRtHalfWidth = 0u;
            ng.waterRtHalfHeight = 0u;
        }
        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;
        auto masterCpuAt = [&](U32 slotIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            D3D12_CPU_DESCRIPTOR_HANDLE h = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            h.ptr += static_cast<SIZE_T>(slotIdx) * st.directPresentSrvDescriptorSize;
            return h;
        };
        auto clearCpuAt = [&](U32 idx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            D3D12_CPU_DESCRIPTOR_HANDLE h = ng.phase2ClearCpuHeap->GetCPUDescriptorHandleForHeapStart();
            h.ptr += static_cast<SIZE_T>(idx) * st.directPresentSrvDescriptorSize;
            return h;
        };
        if (!ng.alphaOpticalDepthD3D12)
        {
            D3D12_RESOURCE_DESC d = {};
            d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            d.Width = width;
            d.Height = height;
            d.DepthOrArraySize = 1;
            d.MipLevels = 1;
            d.Format = DXGI_FORMAT_R32_UINT;
            d.SampleDesc.Count = 1u;
            d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &d,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                    &ng.alphaOpticalDepthD3D12)) ||
                !ng.alphaOpticalDepthD3D12)
            {
                ng.alphaOpticalDepthD3D12 = nullptr;
                return false;
            }
            (void)ng.alphaOpticalDepthD3D12->SetName(L"Firedodo_AlphaOpticalDepth");
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
            uav.Format = DXGI_FORMAT_R32_UINT;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            dev->CreateUnorderedAccessView(ng.alphaOpticalDepthD3D12, nullptr, &uav, masterCpuAt(kDirectNativeAlphaOpticalDepthUavSlot));
            dev->CreateUnorderedAccessView(ng.alphaOpticalDepthD3D12, nullptr, &uav, clearCpuAt(0u));
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeAlphaOpticalDepthUavSlot);
        }
        if (needIndirectSplit)
        {
            auto makeSplitTex = [&](ID3D12Resource*& tex, const wchar_t* nm, U32 uavSlot, U32 clearIdx) noexcept -> bool {
                if (tex) return true;
                D3D12_RESOURCE_DESC d = {};
                d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                d.Width = width;
                d.Height = height;
                d.DepthOrArraySize = 1;
                d.MipLevels = 1;
                d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                d.SampleDesc.Count = 1u;
                d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(kept::createWorldSurface(
                        dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &d,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                        &tex)) ||
                    !tex)
                {
                    tex = nullptr;
                    return false;
                }
                (void)tex->SetName(nm);
                D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
                uav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                dev->CreateUnorderedAccessView(tex, nullptr, &uav, masterCpuAt(uavSlot));
                dev->CreateUnorderedAccessView(tex, nullptr, &uav, clearCpuAt(clearIdx));
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(uavSlot);
                return true;
            };
            if (!makeSplitTex(ng.rasterDiffAmbD3D12, L"Firedodo_RasterDiffAmb", kDirectNativeRasterDiffAmbUavSlot, 1u) ||
                !makeSplitTex(ng.rasterSpecIblD3D12, L"Firedodo_RasterSpecIbl", kDirectNativeRasterSpecIblUavSlot, 2u))
            {
                return false;
            }
        }
        if (needWaterRt)
        {
            auto makeWaterRtTex = [&](ID3D12Resource*& tex, const wchar_t* nm, U32 tw, U32 th,
                                      D3D12_RESOURCE_STATES initState, U32 uavSlot, U32 clearIdx) noexcept -> bool {
                if (tex) return true;
                D3D12_RESOURCE_DESC d = {};
                d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                d.Width = tw;
                d.Height = th;
                d.DepthOrArraySize = 1;
                d.MipLevels = 1;
                d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                d.SampleDesc.Count = 1u;
                d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(kept::createWorldSurface(
                        dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &d,
                        initState, nullptr,
                        &tex)) ||
                    !tex)
                {
                    tex = nullptr;
                    return false;
                }
                (void)tex->SetName(nm);
                if (uavSlot != 0u)
                {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
                    uav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    dev->CreateUnorderedAccessView(tex, nullptr, &uav, masterCpuAt(uavSlot));
                    if (clearIdx != 0xFFFFFFFFu)
                    {
                        dev->CreateUnorderedAccessView(tex, nullptr, &uav, clearCpuAt(clearIdx));
                    }
                    firedodoCoreMarkMasterSrvDescriptorDirtyLocked(uavSlot);
                }
                return true;
            };
            const D3D12_RESOURCE_STATES surfSteady =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            if (makeWaterRtTex(ng.waterRtSurfD3D12, L"Firedodo_WaterRtSurf", width, height, surfSteady, kDirectNativeWaterRtSurfUavSlot, 3u) &&
                makeWaterRtTex(ng.waterRtPrevReflD3D12, L"Firedodo_WaterRtPrevRefl", width, height, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, kDirectNativeWaterRtPrevReflUavSlot, 4u) &&
                makeWaterRtTex(ng.waterRtHalfReflD3D12, L"Firedodo_WaterRtHalfRefl", halfW, halfH, D3D12_RESOURCE_STATE_COMMON, kDirectNativeWaterRtHalfReflUavSlot, 0xFFFFFFFFu))
            {
                ng.waterRtHalfWidth = halfW;
                ng.waterRtHalfHeight = halfH;
            }
        }
        ng.phase2TargetsWidth = width;
        ng.phase2TargetsHeight = height;
        return true;
    }

    bool ensureDirectNativeWboitReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        U32 slot) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupWboit;
        if (!dev ||
            width == 0u ||
            height == 0u ||
            !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u ||
            ng.wboitInitFailed)
        {
            return false;
        }

        if (!ng.wboitResolveRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = kWboitResolveSrvCount;
            srvRange.BaseShaderRegister = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 1u;
            uavRange.BaseShaderRegister = 0u;
            uavRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_ROOT_PARAMETER params[3] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[0].DescriptorTable.NumDescriptorRanges = 1u;
            params[0].DescriptorTable.pDescriptorRanges = &srvRange;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &uavRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[2].Constants.ShaderRegister = 0u;
            params[2].Constants.RegisterSpace = 0u;
            params[2].Constants.Num32BitValues = 1u;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 3u;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_WboitResolveRootSig", ng.wboitResolveRootSig))
            {
                ng.wboitInitFailed = true;
                return false;
            }
        }

        if (!ng.wboitResolvePso)
        {
            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            const char* hlsl = firedodoGetWboitResolveHlsl();
            const std::size_t hlslLen = hlsl ? std::strlen(hlsl) : 0u;
            std::vector<std::uint8_t> resVs, resPs;
            if (!hlsl || hlslLen == 0u ||
                !firedodoCompileD3D12HlslBytecode(
                    dev, "wboit_resolve_vs_v1", hlsl, hlslLen, "VSWboitResolveFullScreen", "vs", true, resVs) ||
                !firedodoCompileD3D12HlslBytecode(
                    dev, "wboit_resolve_ps_v2", hlsl, hlslLen, "PSWboitResolve", "ps", true, resPs))
            {
                ng.wboitInitFailed = true;
                return false;
            }
            saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);

            D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
            psoDesc.pRootSignature = ng.wboitResolveRootSig;
            psoDesc.VS = {resVs.data(), resVs.size()};
            psoDesc.PS = {resPs.data(), resPs.size()};
            psoDesc.BlendState.RenderTarget[0].BlendEnable = TRUE;
            psoDesc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
            psoDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            psoDesc.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
            psoDesc.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ZERO;
            psoDesc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
            psoDesc.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
            psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            psoDesc.SampleMask = UINT_MAX;
            psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            psoDesc.NumRenderTargets = 1u;
            psoDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            psoDesc.SampleDesc.Count = 1u;
            if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                    dev, L"ng_wboit_resolve_pso_v2", psoDesc, &ng.wboitResolvePso)) ||
                !ng.wboitResolvePso)
            {
                ng.wboitInitFailed = true;
                return false;
            }
        }

        if (!ng.wboitRtvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
            rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvDesc.NumDescriptors = 2u;
            rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &rtvDesc, __uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&ng.wboitRtvHeap))) ||
                !ng.wboitRtvHeap)
            {
                return false;
            }
            (void)ng.wboitRtvHeap->SetName(L"Firedodo_WboitRtvHeap");
            ng.wboitRtvStride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }

        D3D12_RESOURCE_DESC accumDesc = {};
        accumDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        accumDesc.Width = width;
        accumDesc.Height = height;
        accumDesc.DepthOrArraySize = 1;
        accumDesc.MipLevels = 1;
        accumDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        accumDesc.SampleDesc.Count = 1u;
        accumDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE accumClear = {};
        accumClear.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

        D3D12_RESOURCE_DESC revDesc = {};
        revDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        revDesc.Width = width;
        revDesc.Height = height;
        revDesc.DepthOrArraySize = 1;
        revDesc.MipLevels = 1;
        revDesc.Format = DXGI_FORMAT_R8_UNORM;
        revDesc.SampleDesc.Count = 1u;
        revDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE revClear = {};
        revClear.Format = DXGI_FORMAT_R8_UNORM;
        revClear.Color[0] = 1.0f;
        revClear.Color[1] = 1.0f;
        revClear.Color[2] = 1.0f;
        revClear.Color[3] = 1.0f;

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;

        ID3D12Resource* newAccum = ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::WboitAccum,
            accumDesc,
            &accumClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        ID3D12Resource* newRev = ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::WboitReveal,
            revDesc,
            &revClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (!newAccum || !newRev)
        {
            if (!newAccum) ng.wboitAccumD3D12 = nullptr;
            if (!newRev) ng.wboitRevealD3D12 = nullptr;
            return false;
        }
        const bool createdTargets =
            (newAccum != ng.wboitAccumD3D12 || newRev != ng.wboitRevealD3D12 ||
             ng.wboitTargetsWidth != width || ng.wboitTargetsHeight != height);
        ng.wboitAccumD3D12 = newAccum;
        ng.wboitRevealD3D12 = newRev;
        if (createdTargets)
        {
            for (U32 sIdx = 0u; sIdx < 3u; ++sIdx)
            {
                ng.wboitBoundSrvAccumTex[sIdx] = nullptr;
                ng.wboitBoundSrvRevealTex[sIdx] = nullptr;
            }
        }

        if (createdTargets || ng.wboitTargetsWidth != width || ng.wboitTargetsHeight != height)
        {
            D3D12_CPU_DESCRIPTOR_HANDLE rtvH = ng.wboitRtvHeap->GetCPUDescriptorHandleForHeapStart();
            D3D12_RENDER_TARGET_VIEW_DESC accumRtv = {};
            accumRtv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            accumRtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            dev->CreateRenderTargetView(ng.wboitAccumD3D12, &accumRtv, rtvH);

            rtvH.ptr += static_cast<SIZE_T>(ng.wboitRtvStride);
            D3D12_RENDER_TARGET_VIEW_DESC revRtv = {};
            revRtv.Format = DXGI_FORMAT_R8_UNORM;
            revRtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            dev->CreateRenderTargetView(ng.wboitRevealD3D12, &revRtv, rtvH);

            ng.wboitTargetsWidth = width;
            ng.wboitTargetsHeight = height;
        }

        const U32 rSlot = slot % kDirectNativeSrvFrameRegionCount;
        if (ng.wboitBoundSrvAccumTex[rSlot] != ng.wboitAccumD3D12 ||
            ng.wboitBoundSrvRevealTex[rSlot] != ng.wboitRevealD3D12)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC accumSrv = {};
            accumSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            accumSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            accumSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            accumSrv.Texture2D.MipLevels = 1u;

            D3D12_SHADER_RESOURCE_VIEW_DESC revSrv = accumSrv;
            revSrv.Format = DXGI_FORMAT_R8_UNORM;

            const D3D12_CPU_DESCRIPTOR_HANDLE cpu0 = unifiedSvCpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                rSlot,
                kUnifiedPostPassesBase + kWboitResolveSrvOffset,
                0u);
            const D3D12_CPU_DESCRIPTOR_HANDLE cpu1 = unifiedSvCpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                rSlot,
                kUnifiedPostPassesBase + kWboitResolveSrvOffset,
                1u);
            dev->CreateShaderResourceView(ng.wboitAccumD3D12, &accumSrv, cpu0);
            dev->CreateShaderResourceView(ng.wboitRevealD3D12, &revSrv, cpu1);
            ng.wboitBoundSrvAccumTex[rSlot] = ng.wboitAccumD3D12;
            ng.wboitBoundSrvRevealTex[rSlot] = ng.wboitRevealD3D12;
        }

        return true;
    }

    bool ensureDirectNativePpllOitReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        U32 slot) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupPpllOit;
        if (!dev ||
            width == 0u ||
            height == 0u ||
            !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u ||
            ng.ppllInitFailed)
        {
            return false;
        }

        if (!ng.ppllClearRootSig)
        {
            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = kUnifiedPpllOitCount;
            uavRange.BaseShaderRegister = 1u; // u1 = gPpllHead, u2 = gPpllNodes
            uavRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.RegisterSpace = 0u;
            params[0].Constants.Num32BitValues = 4u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &uavRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_PpllClearRootSig", ng.ppllClearRootSig))
            {
                ng.ppllInitFailed = true;
                return false;
            }
        }

        if (!ng.ppllResolveRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = kWboitResolveSrvCount;
            srvRange.BaseShaderRegister = 0u; // t0 = tWboitAccum, t1 = tWboitReveal
            srvRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_DESCRIPTOR_RANGE optDepthRange = {};
            optDepthRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            optDepthRange.NumDescriptors = 1u;
            optDepthRange.BaseShaderRegister = 0u; // u0 = uAlphaOptDepth
            optDepthRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_DESCRIPTOR_RANGE ppllUavRange = {};
            ppllUavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            ppllUavRange.NumDescriptors = kUnifiedPpllOitCount;
            ppllUavRange.BaseShaderRegister = 1u; // u1 = gPpllHead, u2 = gPpllNodes
            ppllUavRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_ROOT_PARAMETER params[4] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[0].DescriptorTable.NumDescriptorRanges = 1u;
            params[0].DescriptorTable.pDescriptorRanges = &srvRange;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &optDepthRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1u;
            params[2].DescriptorTable.pDescriptorRanges = &ppllUavRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[3].Constants.ShaderRegister = 0u;
            params[3].Constants.RegisterSpace = 0u;
            params[3].Constants.Num32BitValues = 4u;
            params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 4u;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_PpllResolveRootSig", ng.ppllResolveRootSig))
            {
                ng.ppllInitFailed = true;
                return false;
            }
        }

        if (!ng.ppllClearPso || !ng.ppllResolvePso)
        {
            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            const char* hlsl = firedodoGetPpllOitResolveAndClearHlsl();
            const std::size_t hlslLen = hlsl ? std::strlen(hlsl) : 0u;
            if (!hlsl || hlslLen == 0u)
            {
                ng.ppllInitFailed = true;
                return false;
            }

            if (!ng.ppllClearPso)
            {
                std::vector<std::uint8_t> clearCs;
                if (!firedodoCompileD3D12HlslBytecode(
                        dev, "ppll_clear_cs_v1", hlsl, hlslLen, "CSPpllClearMain", "cs", true, clearCs))
                {
                    ng.ppllInitFailed = true;
                    return false;
                }
                D3D12_COMPUTE_PIPELINE_STATE_DESC clearDesc = {};
                clearDesc.pRootSignature = ng.ppllClearRootSig;
                clearDesc.CS = {clearCs.data(), clearCs.size()};
                if (FAILED(::firedodoLoadOrCreateComputePso(
                        dev, L"ng_ppll_clear_pso_v1", clearDesc, &ng.ppllClearPso)) ||
                    !ng.ppllClearPso)
                {
                    ng.ppllInitFailed = true;
                    return false;
                }
            }

            if (!ng.ppllResolvePso)
            {
                std::vector<std::uint8_t> resVs, resPs;
                if (!firedodoCompileD3D12HlslBytecode(
                        dev, "ppll_resolve_vs_v1", hlsl, hlslLen, "VSPpllResolveFullScreen", "vs", true, resVs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "ppll_resolve_ps_v2", hlsl, hlslLen, "PSPpllResolve", "ps", true, resPs))
                {
                    ng.ppllInitFailed = true;
                    return false;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
                psoDesc.pRootSignature = ng.ppllResolveRootSig;
                psoDesc.VS = {resVs.data(), resVs.size()};
                psoDesc.PS = {resPs.data(), resPs.size()};
                // PSPpllResolve returns premultiplied RGB + coverage alpha; preserve worldHdr.a glow channel.
                psoDesc.BlendState.RenderTarget[0].BlendEnable = TRUE;
                psoDesc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
                psoDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                psoDesc.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
                psoDesc.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ZERO;
                psoDesc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
                psoDesc.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
                psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                psoDesc.SampleMask = UINT_MAX;
                psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                psoDesc.NumRenderTargets = 1u;
                psoDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                psoDesc.SampleDesc.Count = 1u;
                if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                        dev, L"ng_ppll_resolve_pso_v2", psoDesc, &ng.ppllResolvePso)) ||
                    !ng.ppllResolvePso)
                {
                    ng.ppllInitFailed = true;
                    return false;
                }
            }

            saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);
        }

        const U64 viewportPx = static_cast<U64>(width) * static_cast<U64>(height);
        const U32 targetMaxNodes =
            (viewportPx > 4000000ull) ? 16777216u
            : ((viewportPx > 2200000ull) ? 12582912u : 8388608u);
        if (!ng.ppllHeadTexD3D12 || !ng.ppllNodesBufD3D12 ||
            ng.ppllTargetsWidth != width || ng.ppllTargetsHeight != height ||
            (ng.ppllMaxNodes != targetMaxNodes && ng.ppllFailedMaxNodes != targetMaxNodes))
        {
            if (ng.ppllFailedWidth == width &&
                ng.ppllFailedHeight == height &&
                ng.ppllFailedMaxNodes == targetMaxNodes)
            {
                return false;
            }
            if (ng.ppllHeadTexD3D12 || ng.ppllNodesBufD3D12)
            {
                releaseDirectNativeNextGenTargetsLocked(
                    st, false, DirectNativeNextGenState::kNgGroupPpllOit);
            }

            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

            D3D12_RESOURCE_DESC headDesc = {};
            headDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            headDesc.Width = width;
            headDesc.Height = height;
            headDesc.DepthOrArraySize = 1;
            headDesc.MipLevels = 1;
            headDesc.Format = DXGI_FORMAT_R32_UINT;
            headDesc.SampleDesc.Count = 1u;
            headDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            ID3D12Resource* newHead = nullptr;
            if (FAILED(kept::createWorldSurface(
                    dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &headDesc,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    &newHead, &ng.ppllHeadTexD3D12)) ||
                !newHead)
            {
                ng.ppllFailedWidth = width;
                ng.ppllFailedHeight = height;
                ng.ppllFailedMaxNodes = targetMaxNodes;
                LL_WARNS("Firedodo") << "[D3D12PpllOit] Failed to allocate PPLL head texture ("
                    << width << "x" << height << "); backing off until resolution changes." << LL_ENDL;
                return false;
            }
            (void)newHead->SetName(L"Firedodo_PpllOitHeadTex");

            ID3D12Resource* newNodes = nullptr;
            U32 allocatedMaxNodes = targetMaxNodes;
            while (allocatedMaxNodes >= 2097152u)
            {
                D3D12_RESOURCE_DESC nodesDesc = {};
                nodesDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                nodesDesc.Width = (static_cast<UINT64>(allocatedMaxNodes) + 1ull) * 16ull;
                nodesDesc.Height = 1u;
                nodesDesc.DepthOrArraySize = 1u;
                nodesDesc.MipLevels = 1u;
                nodesDesc.Format = DXGI_FORMAT_UNKNOWN;
                nodesDesc.SampleDesc.Count = 1u;
                nodesDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                nodesDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

                if (SUCCEEDED(kept::createWorldSurface(
                        dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &nodesDesc,
                        D3D12_RESOURCE_STATE_COMMON, nullptr,
                        &newNodes, &ng.ppllNodesBufD3D12)) &&
                    newNodes)
                {
                    break;
                }
                newNodes = nullptr;
                if (allocatedMaxNodes <= 2097152u)
                {
                    break;
                }
                allocatedMaxNodes = std::max<U32>(2097152u, allocatedMaxNodes >> 1u);
            }
            if (!newNodes)
            {
                newHead->Release();
                ng.ppllFailedWidth = width;
                ng.ppllFailedHeight = height;
                ng.ppllFailedMaxNodes = targetMaxNodes;
                LL_WARNS("Firedodo") << "[D3D12PpllOit] Failed to allocate PPLL nodes buffer ("
                    << targetMaxNodes << " nodes); backing off until resolution changes." << LL_ENDL;
                return false;
            }
            (void)newNodes->SetName(L"Firedodo_PpllOitNodesBuf");

            ng.ppllHeadTexD3D12 = newHead;
            ng.ppllNodesBufD3D12 = newNodes;
            ng.ppllTargetsWidth = width;
            ng.ppllTargetsHeight = height;
            ng.ppllMaxNodes = allocatedMaxNodes;
            ng.ppllFailedWidth = 0u;
            ng.ppllFailedHeight = 0u;
            ng.ppllFailedMaxNodes = (allocatedMaxNodes < targetMaxNodes) ? targetMaxNodes : 0u;
            ng.ppllHeadNeedsFullClear = true;
            for (U32 sIdx = 0u; sIdx < 3u; ++sIdx)
            {
                ng.ppllBoundUavHeadTex[sIdx] = nullptr;
                ng.ppllBoundUavNodesBuf[sIdx] = nullptr;
            }
        }

        const U32 rSlot = slot % kDirectNativeSrvFrameRegionCount;
        if (ng.ppllBoundUavHeadTex[rSlot] != ng.ppllHeadTexD3D12 ||
            ng.ppllBoundUavNodesBuf[rSlot] != ng.ppllNodesBufD3D12)
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC headUav = {};
            headUav.Format = DXGI_FORMAT_R32_UINT;
            headUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            headUav.Texture2D.MipSlice = 0u;
            headUav.Texture2D.PlaneSlice = 0u;

            D3D12_UNORDERED_ACCESS_VIEW_DESC nodesUav = {};
            nodesUav.Format = DXGI_FORMAT_UNKNOWN;
            nodesUav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            nodesUav.Buffer.FirstElement = 0u;
            nodesUav.Buffer.NumElements = ng.ppllMaxNodes + 1u;
            nodesUav.Buffer.StructureByteStride = 16u;
            nodesUav.Buffer.CounterOffsetInBytes = 0u;
            nodesUav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;

            const D3D12_CPU_DESCRIPTOR_HANDLE cpuHead = unifiedSvCpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                rSlot,
                kUnifiedPostPassesBase + kUnifiedPpllOitOffset,
                0u);
            const D3D12_CPU_DESCRIPTOR_HANDLE cpuNodes = unifiedSvCpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                rSlot,
                kUnifiedPostPassesBase + kUnifiedPpllOitOffset,
                1u);
            dev->CreateUnorderedAccessView(ng.ppllHeadTexD3D12, nullptr, &headUav, cpuHead);
            dev->CreateUnorderedAccessView(ng.ppllNodesBufD3D12, nullptr, &nodesUav, cpuNodes);
            ng.ppllBoundUavHeadTex[rSlot] = ng.ppllHeadTexD3D12;
            ng.ppllBoundUavNodesBuf[rSlot] = ng.ppllNodesBufD3D12;
        }

        return true;
    }

    bool ensureDirectNativeWaveCMeshOutlinePsoLocked(ID3D12Device* dev) noexcept
    {
        auto& ng = nextGenState();
        if (!dev || ng.meshOutlinePsoInitFailed) return false;
        if (ng.meshOutlineRootSig && ng.meshOutlineWorldStdPso &&
            ng.meshOutlineWorldRevPso && ng.meshOutlineHudPso)
        {
            return true;
        }

        if (!ng.meshOutlineRootSig)
        {
            D3D12_ROOT_PARAMETER param = {};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            param.Constants.ShaderRegister = 0u;
            param.Constants.Num32BitValues = sizeof(WaveCMeshOutlineConstants) / 4u;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 1u;
            rsDesc.pParameters = &param;
            rsDesc.NumStaticSamplers = 0u;
            rsDesc.pStaticSamplers = nullptr;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_MeshOutlineRootSig", ng.meshOutlineRootSig))
            {
                ng.meshOutlinePsoInitFailed = true;
                return false;
            }
        }

        static constexpr char kWaveCMeshOutlineHlsl[] = R"(
cbuffer MeshOutlineCb : register(b0)
{
    row_major float4x4 gWorldOrClipMat;
    row_major float4x4 gViewProjMat;
    float4             gOutlineColor;
    float              gNdcPerPixelX;
    float              gNdcPerPixelY;
    float              gThicknessPx;
    uint               gReverseZ;
};

struct VSMeshOutlineIn
{
    float3 pos  : POSITION;
    float3 norm : NORMAL;
    float2 uv   : TEXCOORD0;
    float4 col  : COLOR0;
};

struct VSMeshOutlineOut
{
    float4 pos : SV_Position;
    float4 col : COLOR0;
};

VSMeshOutlineOut VSMeshOutlineWorld(VSMeshOutlineIn vin)
{
    VSMeshOutlineOut o;
    float4 posCamRel = mul(gWorldOrClipMat, float4(vin.pos, 1.0));
    float3 normCamRel = mul((float3x3)gWorldOrClipMat, vin.norm);
    float4 clipPos = mul(gViewProjMat, float4(posCamRel.xyz, 1.0));

    float4 normClip = mul(gViewProjMat, float4(normCamRel, 0.0));
    float2 dir2D = normClip.xy;
    float lenSq = dot(dir2D, dir2D);
    dir2D = (lenSq > 1e-8) ? (dir2D * rsqrt(lenSq)) : float2(0.0, 1.0);

    float wSafe = max(clipPos.w, 1e-4);
    float2 pixelStepNdc = float2(gNdcPerPixelX, gNdcPerPixelY) * max(gThicknessPx, 1.0);
    clipPos.xy += dir2D * pixelStepNdc * wSafe;

    // Push depth slightly behind the mesh's own resolved depth in uiDsv so interior pixels reject cleanly,
    // leaving a crisp 2px silhouette ring even on open single-sided rigged clothes/animesh!
    float zBias = 0.0018 * wSafe;
    if (gReverseZ != 0u)
    {
        clipPos.z = max(0.0, clipPos.z - zBias);
    }
    else
    {
        clipPos.z = min(wSafe, clipPos.z + zBias);
    }
    o.pos = clipPos;
    o.col = gOutlineColor;
    return o;
}

VSMeshOutlineOut VSMeshOutlineHud(VSMeshOutlineIn vin)
{
    VSMeshOutlineOut o;
    float4 clipPos = mul(gWorldOrClipMat, float4(vin.pos, 1.0));
    clipPos.z = clamp(clipPos.z, 0.05 * max(clipPos.w, 1.0), 0.95 * max(clipPos.w, 1.0));
    o.pos = clipPos;
    o.col = gOutlineColor;
    return o;
}

void emitHudThickEdge(
    float4 p0,
    float4 p1,
    float4 col,
    inout TriangleStream<VSMeshOutlineOut> strm)
{
    if (p0.w <= 1e-4 || p1.w <= 1e-4) return;
    float2 n0 = p0.xy / p0.w;
    float2 n1 = p1.xy / p1.w;
    float2 pxDelta = float2((n1.x - n0.x) / max(gNdcPerPixelX, 1e-6), (n1.y - n0.y) / max(gNdcPerPixelY, 1e-6));
    float pxLen = length(pxDelta);
    if (pxLen < 0.25) return;
    float2 perpPx = float2(-pxDelta.y, pxDelta.x) / pxLen;
    float2 halfWidthNdc = perpPx * float2(gNdcPerPixelX, gNdcPerPixelY) * (0.5 * max(gThicknessPx, 1.25));

    VSMeshOutlineOut v0, v1, v2, v3;
    v0.pos = float4((n0 - halfWidthNdc) * p0.w, p0.z, p0.w); v0.col = col;
    v1.pos = float4((n0 + halfWidthNdc) * p0.w, p0.z, p0.w); v1.col = col;
    v2.pos = float4((n1 - halfWidthNdc) * p1.w, p1.z, p1.w); v2.col = col;
    v3.pos = float4((n1 + halfWidthNdc) * p1.w, p1.z, p1.w); v3.col = col;
    strm.Append(v0);
    strm.Append(v1);
    strm.Append(v2);
    strm.Append(v3);
    strm.RestartStrip();
}

[maxvertexcount(12)]
void GSMeshOutlineHudWire(triangle VSMeshOutlineOut tri[3], inout TriangleStream<VSMeshOutlineOut> strm)
{
    emitHudThickEdge(tri[0].pos, tri[1].pos, tri[0].col, strm);
    emitHudThickEdge(tri[1].pos, tri[2].pos, tri[1].col, strm);
    emitHudThickEdge(tri[2].pos, tri[0].pos, tri[2].col, strm);
}

float4 PSMeshOutlineMain(VSMeshOutlineOut pin) : SV_Target
{
    float4 c = saturate(pin.col);
    // Premultiplied alpha for st.directPresentUiLayerD3D12
    return float4(c.rgb * c.a, c.a);
}
)";
        const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
        const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
        std::vector<std::uint8_t> worldVs, hudVs, hudGs, outPs;
        const std::size_t hlslLen = sizeof(kWaveCMeshOutlineHlsl) - 1u;
        if (!firedodoCompileD3D12HlslBytecode(
                dev, "wavec_mesh_outline_world_vs_v1", kWaveCMeshOutlineHlsl, hlslLen, "VSMeshOutlineWorld", "vs", true, worldVs) ||
            !firedodoCompileD3D12HlslBytecode(
                dev, "wavec_mesh_outline_hud_vs_v1", kWaveCMeshOutlineHlsl, hlslLen, "VSMeshOutlineHud", "vs", true, hudVs) ||
            !firedodoCompileD3D12HlslBytecode(
                dev, "wavec_mesh_outline_hud_gs_v1", kWaveCMeshOutlineHlsl, hlslLen, "GSMeshOutlineHudWire", "gs", true, hudGs) ||
            !firedodoCompileD3D12HlslBytecode(
                dev, "wavec_mesh_outline_ps_v1", kWaveCMeshOutlineHlsl, hlslLen, "PSMeshOutlineMain", "ps", true, outPs))
        {
            ng.meshOutlinePsoInitFailed = true;
            return false;
        }
        saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);

        const D3D12_INPUT_ELEMENT_DESC sceneInputElems[] = {
            {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, offsetof(D3D12NativeSceneVertex, position), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"NORMAL",   0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, offsetof(D3D12NativeSceneVertex, normal),   D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT,    0u, offsetof(D3D12NativeSceneVertex, uv),       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"COLOR",    0u, DXGI_FORMAT_R8G8B8A8_UNORM,  0u, offsetof(D3D12NativeSceneVertex, color),    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC oDesc = {};
        oDesc.pRootSignature = ng.meshOutlineRootSig;
        oDesc.InputLayout = {sceneInputElems, 4u};
        oDesc.VS = {worldVs.data(), worldVs.size()};
        oDesc.PS = {outPs.data(), outPs.size()};
        auto& ort0 = oDesc.BlendState.RenderTarget[0];
        ort0.BlendEnable = TRUE;
        ort0.SrcBlend = D3D12_BLEND_ONE;
        ort0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        ort0.BlendOp = D3D12_BLEND_OP_ADD;
        ort0.SrcBlendAlpha = D3D12_BLEND_ONE;
        ort0.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        ort0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        ort0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        oDesc.SampleMask = UINT_MAX;
        oDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        oDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        oDesc.RasterizerState.DepthClipEnable = TRUE;
        oDesc.DepthStencilState.DepthEnable = TRUE;
        oDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        oDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        oDesc.NumRenderTargets = 1u;
        oDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        oDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        oDesc.SampleDesc.Count = 1u;

        if (!ng.meshOutlineWorldStdPso)
        {
            oDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                    dev, L"ng_mesh_outline_world_std_pso_v1", oDesc, &ng.meshOutlineWorldStdPso)) ||
                !ng.meshOutlineWorldStdPso)
            {
                ng.meshOutlinePsoInitFailed = true;
                return false;
            }
        }
        if (!ng.meshOutlineWorldRevPso)
        {
            oDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
            if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                    dev, L"ng_mesh_outline_world_rev_pso_v1", oDesc, &ng.meshOutlineWorldRevPso)) ||
                !ng.meshOutlineWorldRevPso)
            {
                ng.meshOutlinePsoInitFailed = true;
                return false;
            }
        }
        if (!ng.meshOutlineHudPso)
        {
            oDesc.VS = {hudVs.data(), hudVs.size()};
            oDesc.GS = {hudGs.data(), hudGs.size()};
            oDesc.DepthStencilState.DepthEnable = FALSE;
            oDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                    dev, L"ng_mesh_outline_hud_pso_v1", oDesc, &ng.meshOutlineHudPso)) ||
                !ng.meshOutlineHudPso)
            {
                ng.meshOutlinePsoInitFailed = true;
                return false;
            }
        }
        return true;
    }

    bool ensureDirectNativeNextGenTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        U32 requiredPredDraws) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev || !st.directPresentDepthD3D12 || !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u || !ng.prepassRtvHeap ||
            width == 0u || height == 0u)
        {
            return false;
        }

        if (ng.targetsWidth != width || ng.targetsHeight != height)
        {
            if (ng.directPresentVelocityD3D12 || ng.directPresentThinGBufferD3D12 ||
                ng.directPresentPrimaryAlbedoD3D12 || ng.directPresentHiZPyramidD3D12)
            {
                const U64 pxCount = static_cast<U64>(ng.targetsWidth) * ng.targetsHeight;
                const U64 retireFence = st.directPresentFenceValue + 1u;
                auto pushOld = [&](ID3D12Resource*& r, U64 est) noexcept {
                    if (!r) return;
                    try { st.deferredReleaseQueue.push_back({r, retireFence, est}); }
                    catch (...) { r->Release(); }
                    r = nullptr;
                };
                pushOld(ng.directPresentVelocityD3D12, pxCount * 4u);
                pushOld(ng.directPresentThinGBufferD3D12, pxCount * 4u);
                pushOld(ng.directPresentPrimaryAlbedoD3D12, pxCount * 4u);
                pushOld(ng.directPresentHiZPyramidD3D12, (pxCount * 4u * 4u) / 3u);
            }
            ng.targetsWidth = 0u;
            ng.targetsHeight = 0u;
            ng.hiZMipCount = 0u;
            ng.renderedWorldTargetsValid = false;
            ng.rrGuideFrameSerial = 0u;
            ng.prevHiZPyramidValid = false;
            ng.indirectBoundHiZPyramid = nullptr;
            masterSrvCacheState().nextGenBoundDepthSrvRes = nullptr;
        }

        // Three pictures are on their way at a time, each with views of its own. While the surfaces are made anew without
        // a wait (dynamic resolution), only those of the picture being recorded can be written; the others follow.
        static std::array<bool, 3> sPyramidViewsWanted{}, sDepthViewWanted{};
        const auto mayWriteViews = [&](U32 s) noexcept {
            return !kept::store().on() || s == static_cast<U32>(st.directPresentFrameSerial % 3u);
        };

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        constexpr D3D12_RESOURCE_STATES kReadBoth =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        if (!ng.directPresentVelocityD3D12)
        {
            D3D12_RESOURCE_DESC velDesc = {};
            velDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            velDesc.Width = width;
            velDesc.Height = height;
            velDesc.DepthOrArraySize = 1;
            velDesc.MipLevels = 1;
            velDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
            velDesc.SampleDesc.Count = 1u;
            velDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE velClear = {};
            velClear.Format = DXGI_FORMAT_R16G16_FLOAT;
            velClear.Color[0] = 0.0f;
            velClear.Color[1] = 0.0f;
            velClear.Color[2] = 0.0f;
            velClear.Color[3] = 0.0f;
            if (FAILED(kept::createWorldSurface(
                    dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &velDesc, kReadBoth, &velClear,
                    &ng.directPresentVelocityD3D12)) ||
                !ng.directPresentVelocityD3D12)
            {
                return false;
            }
            (void)ng.directPresentVelocityD3D12->SetName(L"Firedodo_VelocityRT");
            setD3D12PageableResidencyPriorityMaximum(dev, ng.directPresentVelocityD3D12);
            D3D12_CPU_DESCRIPTOR_HANDLE rtv0 = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
            dev->CreateRenderTargetView(ng.directPresentVelocityD3D12, nullptr, rtv0);
        }

        if (!ng.directPresentThinGBufferD3D12)
        {
            D3D12_RESOURCE_DESC gbDesc = {};
            gbDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            gbDesc.Width = width;
            gbDesc.Height = height;
            gbDesc.DepthOrArraySize = 1;
            gbDesc.MipLevels = 1;
            gbDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
            gbDesc.SampleDesc.Count = 1u;
            gbDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE gbClear = {};
            gbClear.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
            gbClear.Color[0] = 0.5f;
            gbClear.Color[1] = 0.5f;
            gbClear.Color[2] = 1.0f;
            gbClear.Color[3] = 0.0f;
            if (FAILED(kept::createWorldSurface(
                    dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &gbDesc, kReadBoth, &gbClear,
                    &ng.directPresentThinGBufferD3D12)) ||
                !ng.directPresentThinGBufferD3D12)
            {
                return false;
            }
            (void)ng.directPresentThinGBufferD3D12->SetName(L"Firedodo_ThinGBufferRT");
            setD3D12PageableResidencyPriorityMaximum(dev, ng.directPresentThinGBufferD3D12);
            D3D12_CPU_DESCRIPTOR_HANDLE rtv1 = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
            rtv1.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
            dev->CreateRenderTargetView(ng.directPresentThinGBufferD3D12, nullptr, rtv1);
        }

        if (!ng.directPresentPrimaryAlbedoD3D12)
        {
            D3D12_RESOURCE_DESC albDesc = {};
            albDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            albDesc.Width = width;
            albDesc.Height = height;
            albDesc.DepthOrArraySize = 1;
            albDesc.MipLevels = 1;
            albDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            albDesc.SampleDesc.Count = 1u;
            albDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE albClear = {};
            albClear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            albClear.Color[0] = 0.0f;
            albClear.Color[1] = 0.0f;
            albClear.Color[2] = 0.0f;
            albClear.Color[3] = 0.0f;
            if (FAILED(kept::createWorldSurface(
                    dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &albDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, &albClear,
                    &ng.directPresentPrimaryAlbedoD3D12)) ||
                !ng.directPresentPrimaryAlbedoD3D12)
            {
                return false;
            }
            (void)ng.directPresentPrimaryAlbedoD3D12->SetName(L"Firedodo_PrimaryAlbedoGBufferRT");
            setD3D12PageableResidencyPriorityMaximum(dev, ng.directPresentPrimaryAlbedoD3D12);
            D3D12_CPU_DESCRIPTOR_HANDLE rtv2 = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
            rtv2.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
            dev->CreateRenderTargetView(ng.directPresentPrimaryAlbedoD3D12, nullptr, rtv2);
        }

        if (!ng.directPresentHiZPyramidD3D12)
        {
            U32 mips = 1u;
            for (U32 maxDim = std::max(width, height); maxDim > 1u && mips < kNextGenMaxHiZMips; maxDim >>= 1u)
            {
                ++mips;
            }
            D3D12_RESOURCE_DESC hizDesc = {};
            hizDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            hizDesc.Width = width;
            hizDesc.Height = height;
            hizDesc.DepthOrArraySize = 1;
            hizDesc.MipLevels = static_cast<UINT16>(mips);
            hizDesc.Format = DXGI_FORMAT_R32_FLOAT;
            hizDesc.SampleDesc.Count = 1u;
            hizDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defaultHeap, D3D12_HEAP_FLAG_NONE, &hizDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr,
                    &ng.directPresentHiZPyramidD3D12)) ||
                !ng.directPresentHiZPyramidD3D12)
            {
                return false;
            }
            (void)ng.directPresentHiZPyramidD3D12->SetName(L"Firedodo_HiZDepthPyramid");
            setD3D12PageableResidencyPriorityMaximum(dev, ng.directPresentHiZPyramidD3D12);
            ng.hiZMipCount = mips;
            sPyramidViewsWanted.fill(true);
        }
        for (U32 s = 0u; s < 3u; ++s)
        {
            if (sPyramidViewsWanted[s] && mayWriteViews(s))
            {
                sPyramidViewsWanted[s] = false;
                const U32 mips = ng.hiZMipCount;
                D3D12_SHADER_RESOURCE_VIEW_DESC fullSrv = {};
                fullSrv.Format = DXGI_FORMAT_R32_FLOAT;
                fullSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                fullSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                fullSrv.Texture2D.MostDetailedMip = 0u;
                fullSrv.Texture2D.MipLevels = mips;
                dev->CreateShaderResourceView(
                    ng.directPresentHiZPyramidD3D12, &fullSrv, nextGenSvCpuHandle(ng, s, 6u));

                for (U32 m = 0u; m < mips; ++m)
                {
                    D3D12_SHADER_RESOURCE_VIEW_DESC mipSrv = fullSrv;
                    mipSrv.Texture2D.MostDetailedMip = m;
                    mipSrv.Texture2D.MipLevels = 1u;
                    dev->CreateShaderResourceView(
                        ng.directPresentHiZPyramidD3D12, &mipSrv, nextGenSvCpuHandle(ng, s, 9u + m));

                    D3D12_UNORDERED_ACCESS_VIEW_DESC mipUav = {};
                    mipUav.Format = DXGI_FORMAT_R32_FLOAT;
                    mipUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    mipUav.Texture2D.MipSlice = m;
                    dev->CreateUnorderedAccessView(
                        ng.directPresentHiZPyramidD3D12, nullptr, &mipUav, nextGenSvCpuHandle(ng, s, 23u + m));
                }
            }
        }

        if (masterSrvCacheState().nextGenBoundDepthSrvRes != st.directPresentDepthD3D12)
        {
            masterSrvCacheState().nextGenBoundDepthSrvRes = st.directPresentDepthD3D12;
            sDepthViewWanted.fill(true);
        }
        for (U32 s = 0u; s < 3u; ++s)
        {
            if (sDepthViewWanted[s] && mayWriteViews(s))
            {
                sDepthViewWanted[s] = false;
                D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
                depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
                depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                depthSrv.Texture2D.MostDetailedMip = 0u;
                depthSrv.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(
                    st.directPresentDepthD3D12, &depthSrv, nextGenSvCpuHandle(ng, s, 5u));
            }
        }

        ng.targetsWidth = width;
        ng.targetsHeight = height;

        const U32 wantDraws = std::max<U32>(16384u, (requiredPredDraws + 4095u) & ~4095u);
        if (!ng.directPresentHiZPredicationDefault || ng.predicationCapDraws < wantDraws)
        {
            const U32 grownDraws = std::max<U32>(wantDraws, ng.predicationCapDraws * 2u);
            D3D12_RESOURCE_DESC predDesc = {};
            predDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            predDesc.Width = static_cast<UINT64>(grownDraws) * sizeof(U64);
            predDesc.Height = 1u;
            predDesc.DepthOrArraySize = 1;
            predDesc.MipLevels = 1;
            predDesc.Format = DXGI_FORMAT_UNKNOWN;
            predDesc.SampleDesc.Count = 1u;
            predDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            predDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            ID3D12Resource* newPred = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &predDesc,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newPred))) || !newPred)
            {
                return false;
            }
            (void)newPred->SetName(L"Firedodo_HiZPredicationBuffer");
            if (ng.directPresentHiZPredicationDefault)
            {
                const U64 retireFence = st.directPresentFenceValue + 1u;
                try
                {
                    st.deferredReleaseQueue.push_back(
                        {ng.directPresentHiZPredicationDefault,
                         retireFence,
                         static_cast<U64>(ng.predicationCapDraws) * sizeof(U64)});
                }
                catch (...)
                {
                    ng.directPresentHiZPredicationDefault->Release();
                }
            }
            ng.directPresentHiZPredicationDefault = newPred;
            ng.predicationCapDraws = grownDraws;
            masterSrvCacheState().nextGenPredicationInPredState = false;

            D3D12_UNORDERED_ACCESS_VIEW_DESC predUav = {};
            predUav.Format = DXGI_FORMAT_R32_TYPELESS;
            predUav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            predUav.Buffer.FirstElement = 0u;
            predUav.Buffer.NumElements = grownDraws * 2u;
            predUav.Buffer.StructureByteStride = 0u;
            predUav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            for (U32 s = 0u; s < 3u; ++s)
            {
                dev->CreateUnorderedAccessView(
                    ng.directPresentHiZPredicationDefault, nullptr, &predUav, nextGenSvCpuHandle(ng, s, 8u));
            }
        }

        return true;
    }

    bool ensureDirectNativeDlssReactiveMaskPipelineLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev || ng.dlssReactiveInitFailed)
        {
            return false;
        }
        if (ng.dlssReactiveCsRootSig && ng.dlssReactiveCsPso)
        {
            return true;
        }

        if (!ng.dlssReactiveCsRootSig)
        {
            D3D12_DESCRIPTOR_RANGE ranges[2] = {};
            ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            ranges[0].NumDescriptors = 3u; // t0 = gPreAlphaHdr, t1 = gPostAlphaHdr, t2 = gAlphaOptDepth
            ranges[0].BaseShaderRegister = 0u;
            ranges[0].RegisterSpace = 0u;
            ranges[0].OffsetInDescriptorsFromTableStart = 0u;

            ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            ranges[1].NumDescriptors = 2u; // u0 = gReactiveMaskOut, u1 = gTransparencyHintOut
            ranges[1].BaseShaderRegister = 0u;
            ranges[1].RegisterSpace = 0u;
            ranges[1].OffsetInDescriptorsFromTableStart = 3u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u; // b0
            params[0].Constants.RegisterSpace = 0u;
            params[0].Constants.Num32BitValues = 4u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 2u;
            params[1].DescriptorTable.pDescriptorRanges = ranges;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_DlssReactiveRootSig", ng.dlssReactiveCsRootSig))
            {
                ng.dlssReactiveInitFailed = true;
                return false;
            }
        }

        if (!ng.dlssReactiveCsPso)
        {
            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            const char* hlsl = firedodoGetDlssReactiveMaskComputeHlsl();
            const std::size_t hlslLen = hlsl ? std::strlen(hlsl) : 0u;
            if (!hlsl || hlslLen == 0u)
            {
                ng.dlssReactiveInitFailed = true;
                return false;
            }
            std::vector<std::uint8_t> csBytes;
            if (!firedodoCompileD3D12HlslBytecode(
                    dev, "dlss_reactive_mask_cs_v4", hlsl, hlslLen, "CSBuildDlssReactiveMask", "cs", true, csBytes))
            {
                ng.dlssReactiveInitFailed = true;
                return false;
            }
            saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);
            D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
            psoDesc.pRootSignature = ng.dlssReactiveCsRootSig;
            psoDesc.CS = {csBytes.data(), csBytes.size()};
            if (FAILED(::firedodoLoadOrCreateComputePso(
                    dev, L"dlss_reactive_mask_cs_v4", psoDesc, &ng.dlssReactiveCsPso)) ||
                !ng.dlssReactiveCsPso)
            {
                ng.dlssReactiveInitFailed = true;
                return false;
            }
        }

        return true;
    }

    bool ensureDirectNativeDlssReactiveMaskTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupDlssReactive;
        if (!dev || width == 0u || height == 0u || !ensureDirectNativeDlssReactiveMaskPipelineLocked(st))
        {
            return false;
        }

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;

        if (ng.dlssReactiveTargetsWidth != width || ng.dlssReactiveTargetsHeight != height)
        {
            const U64 oldPx = static_cast<U64>(ng.dlssReactiveTargetsWidth) * ng.dlssReactiveTargetsHeight;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            auto pushOld = [&](ID3D12Resource*& r, U64 est) noexcept {
                if (!r) return;
                try { st.deferredReleaseQueue.push_back({r, retireFence, est}); }
                catch (...) { r->Release(); }
                r = nullptr;
            };
            pushOld(ng.directPresentPreAlphaHdrD3D12, oldPx * 8u);
            pushOld(ng.directPresentDlssTransparencyHintD3D12, oldPx);
            ng.directTransientPool.retireSlot(
                firedodo_d3d12_render_graph::RgTransientSlot::DlssReactiveMask, deferFn, &deferCtx);
            ng.directPresentDlssReactiveMaskD3D12 = nullptr;
            ng.dlssReactiveTargetsWidth = 0u;
            ng.dlssReactiveTargetsHeight = 0u;
        }

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        if (!ng.directPresentPreAlphaHdrD3D12)
        {
            D3D12_RESOURCE_DESC preDesc = {};
            preDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            preDesc.Width = width;
            preDesc.Height = height;
            preDesc.DepthOrArraySize = 1;
            preDesc.MipLevels = 1;
            preDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            preDesc.SampleDesc.Count = 1u;
            preDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
            if (FAILED(kept::createWorldSurface(
                    dev, &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &preDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr,
                    &ng.directPresentPreAlphaHdrD3D12)) ||
                !ng.directPresentPreAlphaHdrD3D12)
            {
                return false;
            }
            (void)ng.directPresentPreAlphaHdrD3D12->SetName(L"Firedodo_PreAlphaHdrSnapshot");
            setD3D12PageableResidencyPriorityMaximum(dev, ng.directPresentPreAlphaHdrD3D12);
        }

        if (!ng.directPresentDlssTransparencyHintD3D12)
        {
            D3D12_RESOURCE_DESC transDesc = {};
            transDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            transDesc.Width = width;
            transDesc.Height = height;
            transDesc.DepthOrArraySize = 1;
            transDesc.MipLevels = 1;
            transDesc.Format = DXGI_FORMAT_R8_UNORM;
            transDesc.SampleDesc.Count = 1u;
            transDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (SUCCEEDED(kept::createWorldSurface(
                    dev, &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &transDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr,
                    &ng.directPresentDlssTransparencyHintD3D12)) &&
                ng.directPresentDlssTransparencyHintD3D12)
            {
                (void)ng.directPresentDlssTransparencyHintD3D12->SetName(L"Firedodo_DlssTransparencyHint");
                setD3D12PageableResidencyPriorityMaximum(dev, ng.directPresentDlssTransparencyHintD3D12);
            }
            else
            {
                ng.directPresentDlssTransparencyHintD3D12 = nullptr;
            }
        }

        D3D12_RESOURCE_DESC maskDesc = {};
        maskDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        maskDesc.Width = width;
        maskDesc.Height = height;
        maskDesc.DepthOrArraySize = 1;
        maskDesc.MipLevels = 1;
        maskDesc.Format = DXGI_FORMAT_R8_UNORM;
        maskDesc.SampleDesc.Count = 1u;
        maskDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_CLEAR_VALUE maskClear = {};
        maskClear.Format = DXGI_FORMAT_R8_UNORM;
        if (kept::store().together()) // the shared pool plans its surfaces later in the picture
        {
            ng.dlssReactiveTargetsWidth = width;
            ng.dlssReactiveTargetsHeight = height;
            return true;
        }
        ng.directPresentDlssReactiveMaskD3D12 = ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::DlssReactiveMask,
            maskDesc,
            &maskClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (!ng.directPresentDlssReactiveMaskD3D12)
        {
            return false;
        }

        ng.dlssReactiveTargetsWidth = width;
        ng.dlssReactiveTargetsHeight = height;
        return true;
    }

    bool ensureDirectNativeRrGuideTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupRrGuide;
        if (!dev || width == 0u || height == 0u)
        {
            return false;
        }
        if (ng.rrGuideTargetsWidth != width || ng.rrGuideTargetsHeight != height)
        {
            const U64 oldPx = static_cast<U64>(ng.rrGuideTargetsWidth) * ng.rrGuideTargetsHeight;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            auto pushOld = [&](ID3D12Resource*& r, U64 bpp) noexcept {
                if (!r) return;
                try { st.deferredReleaseQueue.push_back({r, retireFence, oldPx * bpp}); }
                catch (...) { r->Release(); }
                r = nullptr;
            };
            pushOld(ng.rrDiffuseAlbedoD3D12, 8u);
            pushOld(ng.rrSpecularAlbedoD3D12, 8u);
            pushOld(ng.rrNormalRoughnessD3D12, 8u);
            pushOld(ng.rrHitDistanceD3D12, 2u);
            ng.rrGuideTargetsWidth = 0u;
            ng.rrGuideTargetsHeight = 0u;
        }

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC guideDesc = {};
        guideDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        guideDesc.Width = width;
        guideDesc.Height = height;
        guideDesc.DepthOrArraySize = 1;
        guideDesc.MipLevels = 1;
        guideDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        guideDesc.SampleDesc.Count = 1u;
        guideDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        auto ensureGuideFmt = [&](ID3D12Resource*& slotRes, DXGI_FORMAT fmt, const wchar_t* debugName) noexcept -> bool {
            if (slotRes) return true;
            D3D12_RESOURCE_DESC d = guideDesc;
            d.Format = fmt;
            const bool ok = SUCCEEDED(kept::createWorldSurface(
                       dev, &defaultHeap,
                       D3D12_HEAP_FLAG_NONE,
                       &d,
                       D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                       nullptr,
                       &slotRes)) &&
                   slotRes != nullptr;
            if (ok && debugName) (void)slotRes->SetName(debugName);
            return ok;
        };
        if (!ensureGuideFmt(ng.rrDiffuseAlbedoD3D12, DXGI_FORMAT_R16G16B16A16_FLOAT, L"Firedodo_DlssRrDiffuseAlbedo") ||
            !ensureGuideFmt(ng.rrSpecularAlbedoD3D12, DXGI_FORMAT_R16G16B16A16_FLOAT, L"Firedodo_DlssRrSpecularAlbedo") ||
            !ensureGuideFmt(ng.rrNormalRoughnessD3D12, DXGI_FORMAT_R16G16B16A16_FLOAT, L"Firedodo_DlssRrNormalRoughness"))
        {
            return false;
        }
        // Optional R16_FLOAT specular hit-distance guide for DLSS-RR (non-fatal if OOM).
        (void)ensureGuideFmt(ng.rrHitDistanceD3D12, DXGI_FORMAT_R16_FLOAT, L"Firedodo_DlssRrHitDistance");

        ng.rrGuideTargetsWidth = width;
        ng.rrGuideTargetsHeight = height;
        return true;
    }

    bool createNativeComputeRootSigLocked(
        ID3D12Device* dev,
        U32 numConstants,
        U32 numSrvs,
        U32 numUavs,
        bool addLinearClampSampler,
        ID3D12RootSignature*& ioRootSig) noexcept
    {
        if (!dev)
        {
            return false;
        }
        if (!ioRootSig)
        {
            D3D12_DESCRIPTOR_RANGE ranges[2] = {};
            ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            ranges[0].NumDescriptors = numSrvs;
            ranges[0].BaseShaderRegister = 0u;
            ranges[0].OffsetInDescriptorsFromTableStart = 0u;
            ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            ranges[1].NumDescriptors = numUavs;
            ranges[1].BaseShaderRegister = 0u;
            ranges[1].OffsetInDescriptorsFromTableStart = numSrvs;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.Num32BitValues = numConstants;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 2u;
            params[1].DescriptorTable.pDescriptorRanges = ranges;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_STATIC_SAMPLER_DESC linearClamp = {};
            linearClamp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            linearClamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            linearClamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            linearClamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            linearClamp.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            linearClamp.MaxLOD = D3D12_FLOAT32_MAX;
            linearClamp.ShaderRegister = 0u;
            linearClamp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = addLinearClampSampler ? 1u : 0u;
            rsDesc.pStaticSamplers = addLinearClampSampler ? &linearClamp : nullptr;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_NextGenComputeRootSig", ioRootSig))
            {
                return false;
            }
        }
        return true;
    }

    static bool createNativeComputePso(
        ID3D12Device* dev,
        ID3D12RootSignature* rootSig,
        const char* cacheTag,
        const std::vector<std::uint8_t>& csBytes,
        ID3D12PipelineState*& ioPso) noexcept
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
        psoDesc.pRootSignature = rootSig;
        psoDesc.CS = {csBytes.data(), csBytes.size()};
        std::wstring psoLibName;
        if (cacheTag)
        {
            for (const char* p = cacheTag; *p != '\0'; ++p)
            {
                psoLibName.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*p)));
            }
        }
        if (FAILED(::firedodoLoadOrCreateComputePso(
                dev, psoLibName.empty() ? L"native_compute_pso_v1" : psoLibName.c_str(), psoDesc, &ioPso)) ||
            !ioPso)
        {
            return false;
        }
        return true;
    }

    bool compileAndCreateNativeComputePsoLocked(
        ID3D12Device* dev,
        ID3D12RootSignature* rootSig,
        const char* cacheTag,
        const char* hlslSrc,
        const char* entryPoint,
        ID3D12PipelineState*& ioPso) noexcept
    {
        if (ioPso)
        {
            return true;
        }
        if (!dev || !rootSig || !hlslSrc)
        {
            return false;
        }
        const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
        const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
        std::vector<std::uint8_t> csBytes;
        if (!firedodoCompileD3D12HlslBytecode(
                dev, cacheTag, hlslSrc, std::strlen(hlslSrc), entryPoint, "cs", true, csBytes))
        {
            return false;
        }
        saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);
        return createNativeComputePso(dev, rootSig, cacheTag, csBytes, ioPso);
    }

    bool compileAndCreateSm50ComputePsoLocked(
        ID3D12Device* dev,
        ID3D12RootSignature* rootSig,
        const char* cacheTag,
        const char* hlslSrc,
        const char* entryPoint,
        ID3D12PipelineState*& ioPso) noexcept
    {
        if (ioPso)
        {
            return true;
        }
        std::vector<std::uint8_t> csBytes;
        return dev && rootSig && compileDirectNativeHlslCached(cacheTag, hlslSrc, entryPoint, "cs_5_0", csBytes) &&
            createNativeComputePso(dev, rootSig, cacheTag, csBytes, ioPso);
    }

    bool ensureDirectNativeSkyVelocityPsoLocked(ID3D12Device* dev) noexcept
    {
        auto& ng = nextGenState();
        if (!dev || ng.skyVelocityPsoInitFailed)
        {
            return false;
        }
        if (ng.skyVelocityRootSig && ng.skyVelocityPso)
        {
            return true;
        }
        if (!ng.skyVelocityRootSig)
        {
            D3D12_ROOT_PARAMETER param = {};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            param.Constants.ShaderRegister = 0u;
            param.Constants.RegisterSpace = 0u;
            param.Constants.Num32BitValues = 20u; // row_major float4x4 + float4(vpW, vpH, farNdcZ, pad)
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 1u;
            rsDesc.pParameters = &param;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_SkyVelocityRootSig", ng.skyVelocityRootSig))
            {
                LL_WARNS("Firedodo") << "[FiredodoSkyVelocity] Init failed: CreateRootSignature (RS 1.1) failed." << LL_ENDL;
                ng.skyVelocityPsoInitFailed = true;
                return false;
            }
        }

        static constexpr char kSkyVelocityHlsl[] = R"(
cbuffer SkyVelocityCB : register(b0)
{
    row_major float4x4 gPrevClipFromCurrNdc;
    float2 gViewportPx;
    float  gFarNdcZ;
    float  gPad;
};

struct VSSkyVelOut
{
    float4 posCS : SV_Position;
    float2 ndc   : TEXCOORD0;
};

VSSkyVelOut VSSkyVelocityMain(uint vid : SV_VertexID)
{
    VSSkyVelOut o;
    const float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    o.posCS = float4(ndc, gFarNdcZ, 1.0f);
    o.ndc = ndc;
    return o;
}

float2 PSSkyVelocityMain(VSSkyVelOut pin) : SV_Target0
{
    const float4 prevClip = mul(gPrevClipFromCurrNdc, float4(pin.ndc, 0.5f, 1.0f));
    if (prevClip.w <= 1e-5f)
    {
        return float2(0.0f, 0.0f);
    }
    const float2 prevNdc = prevClip.xy / prevClip.w;
    float2 motionPx = (pin.ndc - prevNdc) * float2(0.5f, -0.5f) * gViewportPx;
    if (any(isnan(motionPx)) || any(isinf(motionPx)))
    {
        motionPx = float2(0.0f, 0.0f);
    }
    return motionPx;
}
)";
        const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
        const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
        std::vector<std::uint8_t> vsBytes, psBytes;
        const std::size_t hlslLen = sizeof(kSkyVelocityHlsl) - 1u;
        if (!firedodoCompileD3D12HlslBytecode(
                dev, "native_sky_velocity_vs_v1", kSkyVelocityHlsl, hlslLen, "VSSkyVelocityMain", "vs", true, vsBytes) ||
            !firedodoCompileD3D12HlslBytecode(
                dev, "native_sky_velocity_ps_v1", kSkyVelocityHlsl, hlslLen, "PSSkyVelocityMain", "ps", true, psBytes))
        {
            LL_WARNS("Firedodo") << "[FiredodoSkyVelocity] Init failed: HLSL bytecode compile error." << LL_ENDL;
            ng.skyVelocityPsoInitFailed = true;
            return false;
        }
        saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pDesc = {};
        pDesc.pRootSignature = ng.skyVelocityRootSig;
        pDesc.VS = {vsBytes.data(), vsBytes.size()};
        pDesc.PS = {psBytes.data(), psBytes.size()};
        auto& rt0 = pDesc.BlendState.RenderTarget[0];
        rt0.BlendEnable = FALSE;
        rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pDesc.SampleMask = UINT_MAX;
        pDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pDesc.RasterizerState.DepthClipEnable = FALSE;
        pDesc.DepthStencilState.DepthEnable = TRUE;
        pDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        pDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
        pDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pDesc.NumRenderTargets = 1u;
        pDesc.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
        pDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        pDesc.SampleDesc.Count = 1u;

        const HRESULT hrPso = ::firedodoLoadOrCreateGraphicsPso(
            dev, L"ng_sky_velocity_pso_v1", pDesc, &ng.skyVelocityPso);
        if (FAILED(hrPso) || !ng.skyVelocityPso)
        {
            LL_WARNS("Firedodo") << "[FiredodoSkyVelocity] Init failed: PSO create hr=0x"
                                 << std::hex << static_cast<unsigned long>(hrPso) << std::dec << LL_ENDL;
            ng.skyVelocityPsoInitFailed = true;
            return false;
        }
        return true;
    }

    bool ensureDirectNativeVrsTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupVrs;
        if (!dev || width == 0u || height == 0u || ng.vrsInitFailed)
        {
            return false;
        }
        const auto caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
        if (!caps.valid ||
            caps.variableShadingRateTier < static_cast<U32>(D3D12_VARIABLE_SHADING_RATE_TIER_2) ||
            caps.shadingRateImageTileSize < 4u)
        {
            ng.vrsInitFailed = true;
            return false;
        }
        const U32 tileSize = caps.shadingRateImageTileSize;
        if (!ng.vrsCsRootSig || !ng.vrsBuildSriPso || !ng.vrsDownsampleLumaPso)
        {
            const char* vrsHlsl = firedodoGetNativeVrsComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 4u, 2u, 2u, false, ng.vrsCsRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.vrsCsRootSig, "native_vrs_build_sri_cs_v1", vrsHlsl,
                    "CSVrsBuildShadingRateImageMain", ng.vrsBuildSriPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.vrsCsRootSig, "native_vrs_downsample_luma_cs_v2", vrsHlsl,
                    "CSVrsDownsampleHdrLumaMain", ng.vrsDownsampleLumaPso))
            {
                LL_WARNS("Firedodo") << "[FiredodoVRS] Init failed: compute root signature or PSO creation failed; Native VRS disabled for session." << LL_ENDL;
                ng.vrsInitFailed = true;
                return false;
            }
        }

        const U32 sriW = (width + tileSize - 1u) / tileSize;
        const U32 sriH = (height + tileSize - 1u) / tileSize;
        if (ng.vrsTargetsWidth != width || ng.vrsTargetsHeight != height || ng.vrsTileSize != tileSize)
        {
            const U64 retireFence = st.directPresentFenceValue + 1u;
            auto pushOld = [&](ID3D12Resource*& r, U64 est) noexcept {
                if (!r) return;
                try { st.deferredReleaseQueue.push_back({r, retireFence, est}); }
                catch (...) { r->Release(); }
                r = nullptr;
            };
            pushOld(ng.vrsShadingRateD3D12, static_cast<U64>(ng.vrsSriWidth) * ng.vrsSriHeight);
            pushOld(ng.vrsPrevLumaD3D12, static_cast<U64>(ng.vrsTargetsWidth) * ng.vrsTargetsHeight);
            ng.vrsTargetsWidth = 0u;
            ng.vrsTargetsHeight = 0u;
            ng.vrsSriWidth = 0u;
            ng.vrsSriHeight = 0u;
            ng.vrsTileSize = 0u;
            ng.vrsPrevLumaValid = false;
        }

        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defHeap.CreationNodeMask = 1u;
        defHeap.VisibleNodeMask = 1u;

        if (!ng.vrsShadingRateD3D12)
        {
            D3D12_RESOURCE_DESC sriDesc = {};
            sriDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            sriDesc.Width = sriW;
            sriDesc.Height = sriH;
            sriDesc.DepthOrArraySize = 1;
            sriDesc.MipLevels = 1;
            sriDesc.Format = DXGI_FORMAT_R8_UINT;
            sriDesc.SampleDesc.Count = 1u;
            sriDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &sriDesc, D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE,
                    nullptr, &ng.vrsShadingRateD3D12)) ||
                !ng.vrsShadingRateD3D12)
            {
                return false;
            }
            (void)ng.vrsShadingRateD3D12->SetName(L"Firedodo_VrsShadingRateImage");
        }
        if (!ng.vrsPrevLumaD3D12)
        {
            D3D12_RESOURCE_DESC lumaDesc = {};
            lumaDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            lumaDesc.Width = width;
            lumaDesc.Height = height;
            lumaDesc.DepthOrArraySize = 1;
            lumaDesc.MipLevels = 1;
            lumaDesc.Format = DXGI_FORMAT_R8_UNORM;
            lumaDesc.SampleDesc.Count = 1u;
            lumaDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &lumaDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.vrsPrevLumaD3D12)) ||
                !ng.vrsPrevLumaD3D12)
            {
                return false;
            }
            (void)ng.vrsPrevLumaD3D12->SetName(L"Firedodo_VrsPrevLuma");
        }

        ng.vrsTargetsWidth = width;
        ng.vrsTargetsHeight = height;
        ng.vrsSriWidth = sriW;
        ng.vrsSriHeight = sriH;
        ng.vrsTileSize = tileSize;
        return true;
    }

    bool ensureDirectNativeTaaTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupNativeTaa;
        if (!dev || width == 0u || height == 0u || ng.nativeTaaInitFailed)
        {
            return false;
        }
        if (!ng.nativeTaaRootSig || !ng.nativeTaaResolvePso)
        {
            const char* taaHlsl = firedodoGetNativeTaaResolveComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 12u, 5u, 2u, true, ng.nativeTaaRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.nativeTaaRootSig, "native_taa_resolve_cs_v3", taaHlsl,
                    "CSNativeTaaResolveMain", ng.nativeTaaResolvePso))
            {
                LL_WARNS("Firedodo") << "[FiredodoTAA] Init failed: compute root signature or PSO creation failed; Native TAA disabled for session." << LL_ENDL;
                ng.nativeTaaInitFailed = true;
                return false;
            }
        }

        if (ng.nativeTaaWidth != width || ng.nativeTaaHeight != height)
        {
            const U64 oldBytes = static_cast<U64>(ng.nativeTaaWidth) * ng.nativeTaaHeight * 8u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            for (auto& histRes : ng.nativeTaaHistoryD3D12)
            {
                if (!histRes) continue;
                try { st.deferredReleaseQueue.push_back({histRes, retireFence, oldBytes}); }
                catch (...) { histRes->Release(); }
                histRes = nullptr;
            }
            ng.nativeTaaWidth = 0u;
            ng.nativeTaaHeight = 0u;
            ng.nativeTaaPingPongIdx = 0u;
            ng.nativeTaaHistoryValid = false;
        }

        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defHeap.CreationNodeMask = 1u;
        defHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC histDesc = {};
        histDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        histDesc.Width = width;
        histDesc.Height = height;
        histDesc.DepthOrArraySize = 1;
        histDesc.MipLevels = 1;
        histDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        histDesc.SampleDesc.Count = 1u;
        histDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        for (U32 hi = 0u; hi < 2u; ++hi)
        {
            auto& histRes = ng.nativeTaaHistoryD3D12[hi];
            if (histRes) continue;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &histDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&histRes))) ||
                !histRes)
            {
                return false;
            }
            (void)histRes->SetName(hi == 0u ? L"Firedodo_NativeTaaHistory0" : L"Firedodo_NativeTaaHistory1");
        }

        ng.nativeTaaWidth = width;
        ng.nativeTaaHeight = height;
        return true;
    }

    bool ensureDirectNativeVolRaysTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupVolRays;
        if (!dev || fullWidth == 0u || fullHeight == 0u || ng.volRaysInitFailed)
        {
            return false;
        }
        if (!ng.volRaysRootSig || !ng.volRaysTracePso || !ng.volRaysCompositePso)
        {
            const char* volHlsl = firedodoGetNativeVolumetricRaysComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 12u, 2u, 2u, true, ng.volRaysRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.volRaysRootSig, "native_vol_rays_trace_cs_v3", volHlsl,
                    "CSVolumetricRaysHalfRes", ng.volRaysTracePso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.volRaysRootSig, "native_vol_rays_comp_cs_v3", volHlsl,
                    "CSVolumetricRaysComposite", ng.volRaysCompositePso))
            {
                LL_WARNS("Firedodo") << "[FiredodoVolRays] Init failed: compute root signature or PSO creation failed; Volumetric Rays disabled for session." << LL_ENDL;
                ng.volRaysInitFailed = true;
                return false;
            }
        }
        const U32 halfW = std::max<U32>(1u, fullWidth / 2u);
        const U32 halfH = std::max<U32>(1u, fullHeight / 2u);
        D3D12_RESOURCE_DESC halfDesc = {};
        halfDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        halfDesc.Width = halfW;
        halfDesc.Height = halfH;
        halfDesc.DepthOrArraySize = 1;
        halfDesc.MipLevels = 1;
        halfDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        halfDesc.SampleDesc.Count = 1u;
        halfDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;
        ng.volRaysHalfResD3D12 = ng.epilogueComputeTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::VolRaysHalfRes,
            halfDesc,
            nullptr,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (!ng.volRaysHalfResD3D12)
        {
            ng.volRaysWidth = 0u;
            ng.volRaysHeight = 0u;
            return false;
        }
        ng.volRaysWidth = halfW;
        ng.volRaysHeight = halfH;
        return true;
    }

    bool ensureDirectNativeSsgiTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupSsgi;
        if (!dev || fullWidth == 0u || fullHeight == 0u || ng.ssgiInitFailed)
        {
            return false;
        }
        if (!ng.ssgiRootSig ||
            !ng.ssgiTracePso || !ng.ssgiDenoisePso || !ng.ssgiDownsamplePrevPso || !ng.ssgiCompositePso)
        {
            const char* ssgiHlsl = firedodoGetNativeSsgiComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 28u, 6u, 2u, true, ng.ssgiRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssgiRootSig, "native_ssgi_trace_cs_v3", ssgiHlsl,
                    "CSSsgiTrace", ng.ssgiTracePso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssgiRootSig, "native_ssgi_denoise_cs_v3", ssgiHlsl,
                    "CSSsgiTemporalDenoise", ng.ssgiDenoisePso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssgiRootSig, "native_ssgi_downsample_cs_v2", ssgiHlsl,
                    "CSSsgiDownsamplePrevHdr", ng.ssgiDownsamplePrevPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssgiRootSig, "native_ssgi_comp_cs_v5", ssgiHlsl,
                    "CSSsgiComposite", ng.ssgiCompositePso))
            {
                LL_WARNS("Firedodo") << "[FiredodoSSGI] Init failed: compute root signature or PSO creation failed; SSGI disabled for session." << LL_ENDL;
                ng.ssgiInitFailed = true;
                return false;
            }
        }
        const U32 halfW = std::max<U32>(1u, fullWidth / 2u);
        const U32 halfH = std::max<U32>(1u, fullHeight / 2u);
        D3D12_RESOURCE_DESC halfDesc = {};
        halfDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        halfDesc.Width = halfW;
        halfDesc.Height = halfH;
        halfDesc.DepthOrArraySize = 1;
        halfDesc.MipLevels = 1;
        halfDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        halfDesc.SampleDesc.Count = 1u;
        halfDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;

        if (ng.ssgiWidth != halfW || ng.ssgiHeight != halfH ||
            !ng.ssgiPrevHdrD3D12 ||
            !ng.ssgiHistoryD3D12[0] || !ng.ssgiHistoryD3D12[1])
        {
            const U64 oldBytes = static_cast<U64>(ng.ssgiWidth) * ng.ssgiHeight * 8u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            if (ng.ssgiPrevHdrD3D12)
            {
                try { st.deferredReleaseQueue.push_back({ng.ssgiPrevHdrD3D12, retireFence, oldBytes}); }
                catch (...) { ng.ssgiPrevHdrD3D12->Release(); }
                ng.ssgiPrevHdrD3D12 = nullptr;
            }
            for (auto*& histRes : ng.ssgiHistoryD3D12)
            {
                if (histRes)
                {
                    try { st.deferredReleaseQueue.push_back({histRes, retireFence, oldBytes}); }
                    catch (...) { histRes->Release(); }
                    histRes = nullptr;
                }
            }
            ng.ssgiWidth = 0u;
            ng.ssgiHeight = 0u;
            ng.ssgiHistoryPingPongIdx = 0u;
            ng.ssgiPrevHdrValid = false;
            ng.ssgiHistoryValid = false;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC histDesc = halfDesc;
            histDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &histDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.ssgiPrevHdrD3D12, nullptr, true)) ||
                !ng.ssgiPrevHdrD3D12 ||
                FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &histDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.ssgiHistoryD3D12[0])) ||
                !ng.ssgiHistoryD3D12[0] ||
                FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &histDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.ssgiHistoryD3D12[1])) ||
                !ng.ssgiHistoryD3D12[1])
            {
                return false;
            }
            (void)ng.ssgiPrevHdrD3D12->SetName(L"Firedodo_SsgiPrevHdrHalfRes");
            (void)ng.ssgiHistoryD3D12[0]->SetName(L"Firedodo_SsgiHistory0");
            (void)ng.ssgiHistoryD3D12[1]->SetName(L"Firedodo_SsgiHistory1");
            ng.ssgiWidth = halfW;
            ng.ssgiHeight = halfH;
        }
        if (kept::store().together()) return true; // the shared pool plans its surfaces later in the picture
        ng.ssgiRawD3D12 = ng.epilogueComputeTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::SsgiRaw,
            halfDesc,
            nullptr,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (!ng.ssgiRawD3D12)
        {
            return false;
        }
        return true;
    }

    bool ensureDirectNativeDxrDenoiseReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupDxrDenoise;
        if (!dev || width == 0u || height == 0u || ng.dxrDenoiseInitFailed)
        {
            return false;
        }
        if (!ng.dxrDenoiseRootSig ||
            !ng.dxrDenoiseResetIndirectPso || !ng.dxrDenoiseTemporalPso ||
            !ng.dxrDenoiseAtrousPso || !ng.dxrDenoiseAtrousStep1LdsPso ||
            !ng.dxrDenoiseAtrousStep2LdsPso || !ng.dxrDenoiseFastCopyPso ||
            !ng.dxrDenoiseDispatchCmdSig)
        {
            const char* denoiseHlsl = firedodoGetDxrDenoiseHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 47u, 13u, 7u, true, ng.dxrDenoiseRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.dxrDenoiseRootSig, "dxr_denoise_reset_indirect_cs_v1", denoiseHlsl,
                    "CSDxrDenoiseResetIndirectMain", ng.dxrDenoiseResetIndirectPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.dxrDenoiseRootSig, "dxr_denoise_temporal_cs_v26", denoiseHlsl,
                    "CSDxrDenoiseTemporalMain", ng.dxrDenoiseTemporalPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.dxrDenoiseRootSig, "dxr_denoise_atrous_cs_v25", denoiseHlsl,
                    "CSDxrDenoiseAtrousMain", ng.dxrDenoiseAtrousPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.dxrDenoiseRootSig, "dxr_denoise_atrous_step1_lds_cs_v10", denoiseHlsl,
                    "CSDxrDenoiseAtrousStep1LdsMain", ng.dxrDenoiseAtrousStep1LdsPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.dxrDenoiseRootSig, "dxr_denoise_atrous_step2_lds_cs_v10", denoiseHlsl,
                    "CSDxrDenoiseAtrousStep2LdsMain", ng.dxrDenoiseAtrousStep2LdsPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.dxrDenoiseRootSig, "dxr_denoise_fast_copy_cs_v2", denoiseHlsl,
                    "CSDxrDenoiseFastCopyMain", ng.dxrDenoiseFastCopyPso))
            {
                LL_WARNS("Firedodo") << "[FiredodoDxrDenoise] Init failed: compute root signature or PSO creation failed." << LL_ENDL;
                ng.dxrDenoiseInitFailed = true;
                return false;
            }
            if (!ng.dxrDenoiseDispatchCmdSig)
            {
                D3D12_INDIRECT_ARGUMENT_DESC indArg = {};
                indArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
                D3D12_COMMAND_SIGNATURE_DESC cmdSigDesc = {};
                cmdSigDesc.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS);
                cmdSigDesc.NumArgumentDescs = 1u;
                cmdSigDesc.pArgumentDescs = &indArg;
                cmdSigDesc.NodeMask = 0u;
                if (FAILED(dev->CreateCommandSignature(
                        &cmdSigDesc, nullptr, __uuidof(ID3D12CommandSignature),
                        reinterpret_cast<void**>(&ng.dxrDenoiseDispatchCmdSig))) ||
                    !ng.dxrDenoiseDispatchCmdSig)
                {
                    LL_WARNS("Firedodo") << "[FiredodoDxrDenoise] Init failed: ExecuteIndirect Dispatch command signature creation failed." << LL_ENDL;
                    ng.dxrDenoiseInitFailed = true;
                    return false;
                }
            }
        }
        D3D12_RESOURCE_DESC colorDesc = {};
        colorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.DepthOrArraySize = 1;
        colorDesc.MipLevels = 1;
        colorDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        colorDesc.SampleDesc.Count = 1u;
        colorDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        D3D12_RESOURCE_DESC scratchDesc = colorDesc;
        scratchDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_CLEAR_VALUE scratchClear = {};
        scratchClear.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;

        if (ng.dxrDenoiseWidth != width || ng.dxrDenoiseHeight != height ||
            !ng.dxrDenoiseHistoryD3D12[0] || !ng.dxrDenoiseHistoryD3D12[1] ||
            !ng.dxrSpecFastHistD3D12[0] || !ng.dxrSpecFastHistD3D12[1] ||
            !ng.dxrSpecMomentsD3D12[0] || !ng.dxrSpecMomentsD3D12[1] ||
            !ng.dxrDiffHistoryD3D12[0] || !ng.dxrDiffHistoryD3D12[1] ||
            !ng.dxrDiffFastHistD3D12[0] || !ng.dxrDiffFastHistD3D12[1] ||
            !ng.dxrDiffMomentsD3D12[0] || !ng.dxrDiffMomentsD3D12[1] ||
            !ng.dxrDenoiseVarScratchD3D12[0] || !ng.dxrDenoiseVarScratchD3D12[1] ||
            !ng.dxrDiffOutScratch_D3D12 ||
            !ng.dxrDenoiseLinDepthD3D12[0] || !ng.dxrDenoiseLinDepthD3D12[1] ||
            !ng.dxrDenoiseTileClassD3D12[0] || !ng.dxrDenoiseTileClassD3D12[1] ||
            !ng.dxrDenoiseTileClassD3D12[2] || !ng.dxrDenoiseTileListsD3D12 ||
            !ng.dxrDenoiseIndirectArgsD3D12)
        {
            const U64 oldColorBytes = static_cast<U64>(ng.dxrDenoiseWidth) * ng.dxrDenoiseHeight * 8u;
            const U64 oldMomentsBytes = static_cast<U64>(ng.dxrDenoiseWidth) * ng.dxrDenoiseHeight * 4u;
            const U64 oldDepthBytes = static_cast<U64>(ng.dxrDenoiseWidth) * ng.dxrDenoiseHeight * 4u;
            const U64 oldTileClassBytes = static_cast<U64>(ng.dxrDenoiseTileGridW) * ng.dxrDenoiseTileGridH;
            const U64 oldTileListBytes = oldTileClassBytes * 12u * 4u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            auto retireRes = [&](ID3D12Resource*& res, U64 bytes) noexcept {
                if (!res) return;
                try { st.deferredReleaseQueue.push_back({res, retireFence, bytes}); }
                catch (...) { res->Release(); }
                res = nullptr;
            };
            retireRes(ng.dxrDenoiseHistoryD3D12[0], oldColorBytes);
            retireRes(ng.dxrDenoiseHistoryD3D12[1], oldColorBytes);
            retireRes(ng.dxrSpecFastHistD3D12[0], oldColorBytes);
            retireRes(ng.dxrSpecFastHistD3D12[1], oldColorBytes);
            retireRes(ng.dxrSpecMomentsD3D12[0], oldMomentsBytes);
            retireRes(ng.dxrSpecMomentsD3D12[1], oldMomentsBytes);
            retireRes(ng.dxrDiffHistoryD3D12[0], oldColorBytes);
            retireRes(ng.dxrDiffHistoryD3D12[1], oldColorBytes);
            retireRes(ng.dxrDiffFastHistD3D12[0], oldColorBytes);
            retireRes(ng.dxrDiffFastHistD3D12[1], oldColorBytes);
            retireRes(ng.dxrDiffMomentsD3D12[0], oldMomentsBytes);
            retireRes(ng.dxrDiffMomentsD3D12[1], oldMomentsBytes);
            retireRes(ng.dxrDenoiseVarScratchD3D12[0], oldMomentsBytes);
            retireRes(ng.dxrDenoiseVarScratchD3D12[1], oldMomentsBytes);
            retireRes(ng.dxrDiffOutScratch_D3D12, oldColorBytes);
            retireRes(ng.dxrDenoiseLinDepthD3D12[0], oldDepthBytes);
            retireRes(ng.dxrDenoiseLinDepthD3D12[1], oldDepthBytes);
            retireRes(ng.dxrDenoiseTileClassD3D12[0], oldTileClassBytes);
            retireRes(ng.dxrDenoiseTileClassD3D12[1], oldTileClassBytes);
            retireRes(ng.dxrDenoiseTileClassD3D12[2], oldTileClassBytes);
            retireRes(ng.dxrDenoiseTileListsD3D12, oldTileListBytes);
            retireRes(ng.dxrDenoiseIndirectArgsD3D12, 256u);
            ng.dxrDenoiseWidth = 0u;
            ng.dxrDenoiseHeight = 0u;
            ng.dxrDenoiseTileGridW = 0u;
            ng.dxrDenoiseTileGridH = 0u;
            ng.dxrDenoisePingPongIdx = 0u;
            ng.dxrDenoiseHistoryValid = false;
            ng.dlssRrFallbackToHandDenoise = false;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC depthDesc = colorDesc;
            depthDesc.Format = DXGI_FORMAT_R32_FLOAT;
            D3D12_RESOURCE_DESC momentsDesc = colorDesc;
            momentsDesc.Format = DXGI_FORMAT_R16G16_FLOAT;

            const U32 tileGridW = std::max<U32>(1u, (width + 7u) / 8u);
            const U32 tileGridH = std::max<U32>(1u, (height + 7u) / 8u);
            const U64 maxTiles = static_cast<U64>(tileGridW) * static_cast<U64>(tileGridH);
            D3D12_RESOURCE_DESC tileClassDesc = colorDesc;
            tileClassDesc.Width = tileGridW;
            tileClassDesc.Height = tileGridH;
            tileClassDesc.Format = DXGI_FORMAT_R8_UINT;

            auto allocTex = [&](const D3D12_RESOURCE_DESC& desc, ID3D12Resource*& outRes, const wchar_t* dbgName) noexcept -> bool {
                if (FAILED(kept::createWorldSurface(
                        dev, &defHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        nullptr, &outRes)) || !outRes)
                {
                    return false;
                }
                if (dbgName) (void)outRes->SetName(dbgName);
                return true;
            };
            auto allocBuf = [&](U64 byteWidth, D3D12_RESOURCE_STATES initState, ID3D12Resource*& outRes, const wchar_t* dbgName) noexcept -> bool {
                D3D12_RESOURCE_DESC bd = {};
                bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                bd.Width = std::max<U64>(byteWidth, 256u);
                bd.Height = 1u;
                bd.DepthOrArraySize = 1u;
                bd.MipLevels = 1u;
                bd.Format = DXGI_FORMAT_UNKNOWN;
                bd.SampleDesc.Count = 1u;
                bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                bd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(kept::createWorldSurface(
                        dev, &defHeap, D3D12_HEAP_FLAG_NONE, &bd, initState,
                        nullptr, &outRes)) || !outRes)
                {
                    return false;
                }
                if (dbgName) (void)outRes->SetName(dbgName);
                return true;
            };

            if (!allocTex(colorDesc,     ng.dxrDenoiseHistoryD3D12[0],   L"Firedodo_DxrReblurSpecHist0") ||
                !allocTex(colorDesc,     ng.dxrDenoiseHistoryD3D12[1],   L"Firedodo_DxrReblurSpecHist1") ||
                !allocTex(colorDesc,     ng.dxrSpecFastHistD3D12[0],     L"Firedodo_DxrReblurSpecFast0") ||
                !allocTex(colorDesc,     ng.dxrSpecFastHistD3D12[1],     L"Firedodo_DxrReblurSpecFast1") ||
                !allocTex(momentsDesc,   ng.dxrSpecMomentsD3D12[0],      L"Firedodo_DxrReblurSpecMoments0") ||
                !allocTex(momentsDesc,   ng.dxrSpecMomentsD3D12[1],      L"Firedodo_DxrReblurSpecMoments1") ||
                !allocTex(colorDesc,     ng.dxrDiffHistoryD3D12[0],      L"Firedodo_DxrReblurDiffHist0") ||
                !allocTex(colorDesc,     ng.dxrDiffHistoryD3D12[1],      L"Firedodo_DxrReblurDiffHist1") ||
                !allocTex(colorDesc,     ng.dxrDiffFastHistD3D12[0],     L"Firedodo_DxrReblurDiffFast0") ||
                !allocTex(colorDesc,     ng.dxrDiffFastHistD3D12[1],     L"Firedodo_DxrReblurDiffFast1") ||
                !allocTex(momentsDesc,   ng.dxrDiffMomentsD3D12[0],      L"Firedodo_DxrReblurDiffMoments0") ||
                !allocTex(momentsDesc,   ng.dxrDiffMomentsD3D12[1],      L"Firedodo_DxrReblurDiffMoments1") ||
                !allocTex(momentsDesc,   ng.dxrDenoiseVarScratchD3D12[0],L"Firedodo_DxrReblurVarScratch0") ||
                !allocTex(momentsDesc,   ng.dxrDenoiseVarScratchD3D12[1],L"Firedodo_DxrReblurVarScratch1") ||
                !allocTex(colorDesc,     ng.dxrDiffOutScratch_D3D12,     L"Firedodo_DxrReblurDiffOut") ||
                !allocTex(depthDesc,     ng.dxrDenoiseLinDepthD3D12[0],  L"Firedodo_DxrDenoiseLinDepth0") ||
                !allocTex(depthDesc,     ng.dxrDenoiseLinDepthD3D12[1],  L"Firedodo_DxrDenoiseLinDepth1") ||
                !allocTex(tileClassDesc, ng.dxrDenoiseTileClassD3D12[0], L"Firedodo_DxrReblurTileClassSpec") ||
                !allocTex(tileClassDesc, ng.dxrDenoiseTileClassD3D12[1], L"Firedodo_DxrReblurTileClassDiff") ||
                !allocTex(tileClassDesc, ng.dxrDenoiseTileClassD3D12[2], L"Firedodo_DxrReblurTileClassRestir") ||
                !allocBuf(maxTiles * 12u * 4u, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                          ng.dxrDenoiseTileListsD3D12, L"Firedodo_DxrReblurTileLists") ||
                !allocBuf(256u, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,
                          ng.dxrDenoiseIndirectArgsD3D12, L"Firedodo_DxrReblurIndirectArgs"))
            {
                return false;
            }
            ng.dxrDenoiseWidth = width;
            ng.dxrDenoiseHeight = height;
            ng.dxrDenoiseTileGridW = tileGridW;
            ng.dxrDenoiseTileGridH = tileGridH;
        }
        if (kept::store().together()) return true; // the shared pool plans its surfaces later in the picture
        ng.dxrDenoiseScratchA_D3D12 = ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchA,
            scratchDesc,
            &scratchClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        ng.dxrDenoiseScratchB_D3D12 = ng.directTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::DxrScratchB,
            scratchDesc,
            &scratchClear,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (!ng.dxrDenoiseScratchA_D3D12 || !ng.dxrDenoiseScratchB_D3D12)
        {
            return false;
        }
        return true;
    }

    void retireDirectNativeDxrRestirDenoiseTargetsLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept
    {
        auto& ng = nextGenState();
        const U64 oldColorBytes = static_cast<U64>(ng.dxrRestirDenoiseWidth) * ng.dxrRestirDenoiseHeight * 8u;
        const U64 oldMomentsBytes = static_cast<U64>(ng.dxrRestirDenoiseWidth) * ng.dxrRestirDenoiseHeight * 4u;
        const U64 retireFence = st.directPresentFenceValue + 1u;
        auto retireRes = [&](ID3D12Resource*& res, U64 bytes) noexcept {
            if (!res) return;
            if (st.directPresentDevice && st.directPresentFence != nullptr)
            {
                try { st.deferredReleaseQueue.push_back({res, retireFence, bytes}); }
                catch (...) { res->Release(); }
            }
            else
            {
                res->Release();
            }
            res = nullptr;
        };
        retireRes(ng.dxrRestirHistoryD3D12[0], oldColorBytes);
        retireRes(ng.dxrRestirHistoryD3D12[1], oldColorBytes);
        retireRes(ng.dxrRestirFastHistD3D12[0], oldColorBytes);
        retireRes(ng.dxrRestirFastHistD3D12[1], oldColorBytes);
        retireRes(ng.dxrRestirMomentsD3D12[0], oldMomentsBytes);
        retireRes(ng.dxrRestirMomentsD3D12[1], oldMomentsBytes);
        retireRes(ng.dxrRestirOutScratch_D3D12, oldColorBytes);
        ng.dxrRestirDenoiseWidth = 0u;
        ng.dxrRestirDenoiseHeight = 0u;
        ng.dxrRestirDenoiseHistoryValid = false;
    }

    bool ensureDirectNativeDxrRestirDenoiseReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupDxrDenoise;
        if (!dev || width == 0u || height == 0u || ng.dxrDenoiseInitFailed)
        {
            return false;
        }
        if (ng.dxrRestirDenoiseWidth == width && ng.dxrRestirDenoiseHeight == height &&
            ng.dxrRestirHistoryD3D12[0] && ng.dxrRestirHistoryD3D12[1] &&
            ng.dxrRestirFastHistD3D12[0] && ng.dxrRestirFastHistD3D12[1] &&
            ng.dxrRestirMomentsD3D12[0] && ng.dxrRestirMomentsD3D12[1] &&
            ng.dxrRestirOutScratch_D3D12)
        {
            return true;
        }
        if (ng.dxrRestirFailedWidth == width && ng.dxrRestirFailedHeight == height)
        {
            return false;
        }
        retireDirectNativeDxrRestirDenoiseTargetsLocked(st);

        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defHeap.CreationNodeMask = 1u;
        defHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC colorDesc = {};
        colorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.DepthOrArraySize = 1;
        colorDesc.MipLevels = 1;
        colorDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        colorDesc.SampleDesc.Count = 1u;
        colorDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        D3D12_RESOURCE_DESC momentsDesc = colorDesc;
        momentsDesc.Format = DXGI_FORMAT_R16G16_FLOAT;

        auto allocTex = [&](const D3D12_RESOURCE_DESC& desc, ID3D12Resource*& outRes, const wchar_t* dbgName) noexcept -> bool {
            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &outRes)) || !outRes)
            {
                return false;
            }
            if (dbgName) (void)outRes->SetName(dbgName);
            return true;
        };

        if (!allocTex(colorDesc,   ng.dxrRestirHistoryD3D12[0],  L"Firedodo_DxrReblurRestirHist0") ||
            !allocTex(colorDesc,   ng.dxrRestirHistoryD3D12[1],  L"Firedodo_DxrReblurRestirHist1") ||
            !allocTex(colorDesc,   ng.dxrRestirFastHistD3D12[0], L"Firedodo_DxrReblurRestirFast0") ||
            !allocTex(colorDesc,   ng.dxrRestirFastHistD3D12[1], L"Firedodo_DxrReblurRestirFast1") ||
            !allocTex(momentsDesc, ng.dxrRestirMomentsD3D12[0],  L"Firedodo_DxrReblurRestirMoments0") ||
            !allocTex(momentsDesc, ng.dxrRestirMomentsD3D12[1],  L"Firedodo_DxrReblurRestirMoments1") ||
            !allocTex(colorDesc,   ng.dxrRestirOutScratch_D3D12, L"Firedodo_DxrReblurRestirOut"))
        {
            retireDirectNativeDxrRestirDenoiseTargetsLocked(st);
            ng.dxrRestirFailedWidth = width;
            ng.dxrRestirFailedHeight = height;
            LL_WARNS("Firedodo") << "[D3D12DxrRestir] Failed to allocate ReSTIR temporal denoise targets ("
                << width << "x" << height << "); falling back to 1-pass async ReSTIR denoiser." << LL_ENDL;
            return false;
        }
        ng.dxrRestirDenoiseWidth = width;
        ng.dxrRestirDenoiseHeight = height;
        ng.dxrRestirFailedWidth = 0u;
        ng.dxrRestirFailedHeight = 0u;
        ng.dxrRestirDenoiseHistoryValid = false;
        return true;
    }

    bool ensureDirectNativeSsrTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupSsr;
        if (!dev || fullWidth == 0u || fullHeight == 0u || ng.ssrInitFailed)
        {
            return false;
        }
        if (!ng.ssrHiZRootSig || !ng.ssrRootSig ||
            !ng.ssrBuildHiZPso || !ng.ssrTracePso || !ng.ssrTemporalPso || !ng.ssrCompositePso)
        {
            const char* ssrHiZHlsl = firedodoGetNativeSsrMinHiZComputeHlsl();
            const char* ssrHlsl = firedodoGetNativeSsrComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 8u, 1u, 4u, false, ng.ssrHiZRootSig) ||
                !createNativeComputeRootSigLocked(
                    dev, 48u, 7u, 2u, true, ng.ssrRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssrHiZRootSig, "native_ssr_hiz_build_cs_v1", ssrHiZHlsl,
                    "CSSsrBuildMinHiZ", ng.ssrBuildHiZPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssrRootSig, "native_ssr_trace_cs_v6", ssrHlsl,
                    "CSSsrTrace", ng.ssrTracePso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssrRootSig, "native_ssr_temporal_cs_v1", ssrHlsl,
                    "CSSsrTemporalResolve", ng.ssrTemporalPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.ssrRootSig, "native_ssr_comp_cs_v7", ssrHlsl,
                    "CSSsrComposite", ng.ssrCompositePso))
            {
                LL_WARNS("Firedodo") << "[FiredodoSSR] Init failed: compute root signature or PSO creation failed; SSR disabled for session." << LL_ENDL;
                ng.ssrInitFailed = true;
                return false;
            }
        }
        const U32 halfW = std::max<U32>(1u, fullWidth / 2u);
        const U32 halfH = std::max<U32>(1u, fullHeight / 2u);
        // R96 (B8): Align 4-mip closest-Z Hi-Z pyramid to multiples of 8 so mip 0..3 divide evenly with zero odd-tail gaps.
        const U32 hiZW = std::max<U32>(8u, (halfW + 7u) & ~7u);
        const U32 hiZH = std::max<U32>(8u, (halfH + 7u) & ~7u);

        D3D12_RESOURCE_DESC halfDesc = {};
        halfDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        halfDesc.Width = halfW;
        halfDesc.Height = halfH;
        halfDesc.DepthOrArraySize = 1;
        halfDesc.MipLevels = 1;
        halfDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        halfDesc.SampleDesc.Count = 1u;
        halfDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
        firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
            (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                ? rgDeferReleaseToQueue
                : nullptr;
        const bool poolIsPlanned = !kept::store().together(); // while the size of the world changes it is not yet
        if (poolIsPlanned) ng.ssrHalfResD3D12 = ng.epilogueComputeTransientPool.ensureDynamicSlot(
            dev,
            firedodo_d3d12_render_graph::RgTransientSlot::SsrHalfRes,
            halfDesc,
            nullptr,
            firedodoCoreIsTransientAliasingEnabled(),
            deferFn,
            &deferCtx);
        if (poolIsPlanned && !ng.ssrHalfResD3D12)
        {
            ng.ssrWidth = 0u;
            ng.ssrHeight = 0u;
            ng.ssrHistoryValid = false;
            return false;
        }

        if (ng.ssrWidth != halfW || ng.ssrHeight != halfH ||
            ng.ssrMinHiZWidth != hiZW || ng.ssrMinHiZHeight != hiZH ||
            !ng.ssrHistoryD3D12[0] || !ng.ssrHistoryD3D12[1] || !ng.ssrMinHiZD3D12)
        {
            const U64 oldHalfBytes = static_cast<U64>(ng.ssrWidth) * ng.ssrHeight * 8u;
            const U64 oldHiZBytes = (static_cast<U64>(ng.ssrMinHiZWidth) * ng.ssrMinHiZHeight * 4u * 4u) / 3u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            auto retireRes = [&](ID3D12Resource*& res, U64 bytes) noexcept {
                if (!res) return;
                try { st.deferredReleaseQueue.push_back({res, retireFence, bytes}); }
                catch (...) { res->Release(); }
                res = nullptr;
            };
            retireRes(ng.ssrHistoryD3D12[0], oldHalfBytes);
            retireRes(ng.ssrHistoryD3D12[1], oldHalfBytes);
            retireRes(ng.ssrMinHiZD3D12, oldHiZBytes);
            ng.ssrWidth = 0u;
            ng.ssrHeight = 0u;
            ng.ssrMinHiZWidth = 0u;
            ng.ssrMinHiZHeight = 0u;
            ng.ssrHistoryPingPongIdx = 0u;
            ng.ssrHistoryValid = false;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC hiZDesc = {};
            hiZDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            hiZDesc.Width = hiZW;
            hiZDesc.Height = hiZH;
            hiZDesc.DepthOrArraySize = 1u;
            hiZDesc.MipLevels = 4u;
            hiZDesc.Format = DXGI_FORMAT_R32_FLOAT;
            hiZDesc.SampleDesc.Count = 1u;
            hiZDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &halfDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.ssrHistoryD3D12[0])) ||
                !ng.ssrHistoryD3D12[0] ||
                FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &halfDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.ssrHistoryD3D12[1])) ||
                !ng.ssrHistoryD3D12[1] ||
                FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &hiZDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.ssrMinHiZD3D12)) ||
                !ng.ssrMinHiZD3D12)
            {
                return false;
            }
            (void)ng.ssrHistoryD3D12[0]->SetName(L"Firedodo_SsrHistory0");
            (void)ng.ssrHistoryD3D12[1]->SetName(L"Firedodo_SsrHistory1");
            (void)ng.ssrMinHiZD3D12->SetName(L"Firedodo_SsrMinHiZ4Mip");
            ng.ssrMinHiZWidth = hiZW;
            ng.ssrMinHiZHeight = hiZH;
        }
        ng.ssrWidth = halfW;
        ng.ssrHeight = halfH;
        return true;
    }

    bool ensureDirectNativeContactShadowsReadyLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev)
        {
            return false;
        }
        if (ng.contactShadowsInitFailed)
        {
            return false;
        }
        if (!ng.contactShadowsRootSig || !ng.contactShadowsPso)
        {
            const char* csHlsl = firedodoGetNativeContactShadowsComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 40u, 4u, 1u, false, ng.contactShadowsRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.contactShadowsRootSig, "native_contact_shadows_cs_v6", csHlsl,
                    "CSContactShadowsMain", ng.contactShadowsPso))
            {
                ng.contactShadowsInitFailed = true;
                return false;
            }
        }
        return true;
    }

    bool ensureDirectNativeSkinSsssTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev || fullWidth == 0u || fullHeight == 0u)
        {
            return false;
        }
        if (ng.skinSsssInitFailed)
        {
            return false;
        }
        if (!ng.skinSsssRootSig || !ng.skinSsssHPso || !ng.skinSsssVPso)
        {
            const char* ssssHlsl = firedodoGetNativeSkinSeparableSssComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 24u, 6u, 2u, false, ng.skinSsssRootSig) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.skinSsssRootSig, "native_skin_ssss_h_cs_v3", ssssHlsl,
                    "CSSkinSeparableSssH", ng.skinSsssHPso) ||
                !compileAndCreateNativeComputePsoLocked(
                    dev, ng.skinSsssRootSig, "native_skin_ssss_v_cs_v3", ssssHlsl,
                    "CSSkinSeparableSssV", ng.skinSsssVPso))
            {
                ng.skinSsssInitFailed = true;
                return false;
            }
        }
        if (ng.skinSsssWidth != fullWidth || ng.skinSsssHeight != fullHeight || !ng.skinSsssScratchD3D12)
        {
            const U64 oldBytes = static_cast<U64>(ng.skinSsssWidth) * ng.skinSsssHeight * 8u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            if (ng.skinSsssScratchD3D12)
            {
                try { st.deferredReleaseQueue.push_back({ng.skinSsssScratchD3D12, retireFence, oldBytes}); }
                catch (...) { ng.skinSsssScratchD3D12->Release(); }
                ng.skinSsssScratchD3D12 = nullptr;
            }
            ng.skinSsssWidth = 0u;
            ng.skinSsssHeight = 0u;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = fullWidth;
            desc.Height = fullHeight;
            desc.DepthOrArraySize = 1u;
            desc.MipLevels = 1u;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1u;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON,
                    nullptr, &ng.skinSsssScratchD3D12)) ||
                !ng.skinSsssScratchD3D12)
            {
                return false;
            }
            (void)ng.skinSsssScratchD3D12->SetName(L"Firedodo_SkinSsssScratchHdr");
            ng.skinSsssWidth = fullWidth;
            ng.skinSsssHeight = fullHeight;
        }
        return true;
    }

    bool ensureDirectNativeSkinDirectSpecTargetLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev || fullWidth == 0u || fullHeight == 0u)
        {
            return false;
        }
        if (!ng.skinDirectSpecClearCpuHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC hd = {};
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            hd.NumDescriptors = 1u;
            hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &hd, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.skinDirectSpecClearCpuHeap))) ||
                !ng.skinDirectSpecClearCpuHeap)
            {
                ng.skinDirectSpecClearCpuHeap = nullptr;
                return false;
            }
            (void)ng.skinDirectSpecClearCpuHeap->SetName(L"Firedodo_SkinDirectSpecClearCpuHeap");
        }
        if (ng.skinDirectSpecWidth != fullWidth || ng.skinDirectSpecHeight != fullHeight ||
            !ng.skinDirectSpecOverlayD3D12)
        {
            const U64 oldBytes = static_cast<U64>(ng.skinDirectSpecWidth) * ng.skinDirectSpecHeight * 4u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            if (ng.skinDirectSpecOverlayD3D12)
            {
                try { st.deferredReleaseQueue.push_back({ng.skinDirectSpecOverlayD3D12, retireFence, oldBytes}); }
                catch (...) { ng.skinDirectSpecOverlayD3D12->Release(); }
                ng.skinDirectSpecOverlayD3D12 = nullptr;
            }
            ng.skinDirectSpecWidth = 0u;
            ng.skinDirectSpecHeight = 0u;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = fullWidth;
            desc.Height = fullHeight;
            desc.DepthOrArraySize = 1u;
            desc.MipLevels = 1u;
            desc.Format = DXGI_FORMAT_R11G11B10_FLOAT;
            desc.SampleDesc.Count = 1u;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.skinDirectSpecOverlayD3D12)) ||
                !ng.skinDirectSpecOverlayD3D12)
            {
                ng.skinDirectSpecOverlayD3D12 = nullptr;
                return false;
            }
            (void)ng.skinDirectSpecOverlayD3D12->SetName(L"Firedodo_SkinDirectSpecOverlay");
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
            uav.Format = DXGI_FORMAT_R11G11B10_FLOAT;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            dev->CreateUnorderedAccessView(
                ng.skinDirectSpecOverlayD3D12, nullptr, &uav,
                ng.skinDirectSpecClearCpuHeap->GetCPUDescriptorHandleForHeapStart());
            ng.skinDirectSpecWidth = fullWidth;
            ng.skinDirectSpecHeight = fullHeight;
        }
        return true;
    }

    void retireDirectNativeSkinDirectSpecTargetLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept
    {
        auto& ng = nextGenState();
        if (!ng.skinDirectSpecOverlayD3D12)
        {
            ng.skinDirectSpecWidth = 0u;
            ng.skinDirectSpecHeight = 0u;
            return;
        }
        const U64 oldBytes = static_cast<U64>(ng.skinDirectSpecWidth) * ng.skinDirectSpecHeight * 4u;
        const U64 retireFence = st.directPresentFenceValue + 1u;
        if (st.directPresentDevice && st.directPresentFence != nullptr)
        {
            try { st.deferredReleaseQueue.push_back({ng.skinDirectSpecOverlayD3D12, retireFence, oldBytes}); }
            catch (...) { ng.skinDirectSpecOverlayD3D12->Release(); }
        }
        else
        {
            ng.skinDirectSpecOverlayD3D12->Release();
        }
        ng.skinDirectSpecOverlayD3D12 = nullptr;
        ng.skinDirectSpecWidth = 0u;
        ng.skinDirectSpecHeight = 0u;
    }

    bool ensureDirectNativeRrSssGuideTargetLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupRrGuide;
        if (!dev || fullWidth == 0u || fullHeight == 0u)
        {
            return false;
        }
        if (ng.rrSssGuideWidth != fullWidth || ng.rrSssGuideHeight != fullHeight ||
            !ng.rrSssGuideD3D12)
        {
            const U64 oldBytes = static_cast<U64>(ng.rrSssGuideWidth) * ng.rrSssGuideHeight * 2u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            if (ng.rrSssGuideD3D12)
            {
                try { st.deferredReleaseQueue.push_back({ng.rrSssGuideD3D12, retireFence, oldBytes}); }
                catch (...) { ng.rrSssGuideD3D12->Release(); }
                ng.rrSssGuideD3D12 = nullptr;
            }
            ng.rrSssGuideWidth = 0u;
            ng.rrSssGuideHeight = 0u;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = fullWidth;
            desc.Height = fullHeight;
            desc.DepthOrArraySize = 1u;
            desc.MipLevels = 1u;
            desc.Format = DXGI_FORMAT_R16_FLOAT;
            desc.SampleDesc.Count = 1u;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.rrSssGuideD3D12)) ||
                !ng.rrSssGuideD3D12)
            {
                ng.rrSssGuideD3D12 = nullptr;
                return false;
            }
            (void)ng.rrSssGuideD3D12->SetName(L"Firedodo_DlssRrSssGuide");
            ng.rrSssGuideWidth = fullWidth;
            ng.rrSssGuideHeight = fullHeight;
        }
        return true;
    }

    bool ensureDirectNativeVolFogTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 fullWidth,
        U32 fullHeight) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        ng.activeTargetGroupsFrameMask |= DirectNativeNextGenState::kNgGroupVolFog;
        if (!dev || fullWidth == 0u || fullHeight == 0u)
        {
            return false;
        }
        if (ng.volFogInitFailed)
        {
            return false;
        }
        if (!ng.volFogRootSig || !ng.volFogTracePso || !ng.volFogAccumulatePso || !ng.volFogCompositePso)
        {
            const char* vfHlsl = firedodoGetNativeVolumetricFogComputeHlsl();
            if (!createNativeComputeRootSigLocked(
                    dev, 36u, 12u, 2u, true, ng.volFogRootSig))
            {
                ng.volFogInitFailed = true;
                return false;
            }
            if (!ensurePassPipelines(ng.volFogInitFailed, [&]() noexcept {
                    bool all = true;
                    const auto make = [&](const char* tag, const char* entry, ID3D12PipelineState*& pso) noexcept {
                        all &= compileAndCreateNativeComputePsoLocked(dev, ng.volFogRootSig, tag, vfHlsl, entry, pso);
                    };
                    make("native_volfog_half_cs_v15", "CSVolumetricFogHalfRes", ng.volFogTracePso);
                    make("native_volfog_accum_cs_v15", "CSVolumetricFogAccumulate", ng.volFogAccumulatePso);
                    make("native_volfog_comp_cs_v15", "CSVolumetricFogComposite", ng.volFogCompositePso);
                    return all;
                }))
            {
                return false;
            }
        }
        // R91 (B9 / Graphics 4.10): True 3D Froxel Volumetric Fog (160x90x64 FP16 Texture3D)
        // with temporal 3D ping-pong history + front-to-back integrated LUT bound on slot 8225u.
        constexpr U32 froxelW = DirectNativeNextGenState::kVolFogFroxelW;
        constexpr U32 froxelH = DirectNativeNextGenState::kVolFogFroxelH;
        constexpr U32 froxelD = DirectNativeNextGenState::kVolFogFroxelD;
        D3D12_RESOURCE_DESC froxelDesc = {};
        froxelDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        froxelDesc.Width = froxelW;
        froxelDesc.Height = froxelH;
        froxelDesc.DepthOrArraySize = static_cast<UINT16>(froxelD);
        froxelDesc.MipLevels = 1;
        froxelDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        froxelDesc.SampleDesc.Count = 1u;
        froxelDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        if (ng.volFogWidth != froxelW || ng.volFogHeight != froxelH || ng.volFogDepth != froxelD ||
            !ng.volFogHistoryD3D12[0] || !ng.volFogHistoryD3D12[1] || !ng.volFogFroxelIntegratedD3D12)
        {
            const U64 oldDepth = static_cast<U64>(std::max<U32>(1u, ng.volFogDepth));
            const U64 oldBytes = static_cast<U64>(ng.volFogWidth) * ng.volFogHeight * oldDepth * 8u;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            for (auto*& histRes : ng.volFogHistoryD3D12)
            {
                if (histRes)
                {
                    try { st.deferredReleaseQueue.push_back({histRes, retireFence, oldBytes}); }
                    catch (...) { histRes->Release(); }
                    histRes = nullptr;
                }
            }
            if (ng.volFogFroxelIntegratedD3D12)
            {
                try { st.deferredReleaseQueue.push_back({ng.volFogFroxelIntegratedD3D12, retireFence, oldBytes}); }
                catch (...) { ng.volFogFroxelIntegratedD3D12->Release(); }
                ng.volFogFroxelIntegratedD3D12 = nullptr;
            }
            ng.volFogHistoryPingPongIdx = 0u;
            ng.volFogHistoryValid = false;
            ng.volFogFroxelIntegratedValid = false;
            ng.lastBoundVolFogFroxel = nullptr;
            ng.lastBoundVolFogFroxelHeap = nullptr;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;
            constexpr D3D12_RESOURCE_STATES kIntegratedRestState =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &froxelDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.volFogHistoryD3D12[0]))) ||
                !ng.volFogHistoryD3D12[0] ||
                FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &froxelDesc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.volFogHistoryD3D12[1]))) ||
                !ng.volFogHistoryD3D12[1] ||
                FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &froxelDesc, kIntegratedRestState,
                    nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.volFogFroxelIntegratedD3D12))) ||
                !ng.volFogFroxelIntegratedD3D12)
            {
                ng.volFogWidth = 0u;
                ng.volFogHeight = 0u;
                ng.volFogDepth = 0u;
                return false;
            }
            (void)ng.volFogHistoryD3D12[0]->SetName(L"Firedodo_VolFogFroxelHist0_3D");
            (void)ng.volFogHistoryD3D12[1]->SetName(L"Firedodo_VolFogFroxelHist1_3D");
            (void)ng.volFogFroxelIntegratedD3D12->SetName(L"Firedodo_VolFogFroxelIntegrated_3D");
        }
        for (U32 si = 0u; si < 3u; ++si)
        {
            if (!ng.volFogCsmUpload[si])
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC cbDesc = {};
                cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                cbDesc.Width = 1024u; // VolFogCsmDataCpu
                cbDesc.Height = 1u;
                cbDesc.DepthOrArraySize = 1u;
                cbDesc.MipLevels = 1u;
                cbDesc.Format = DXGI_FORMAT_UNKNOWN;
                cbDesc.SampleDesc.Count = 1u;
                cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc, D3D12_RESOURCE_STATE_GENERIC_READ,
                        nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.volFogCsmUpload[si]))) ||
                    !ng.volFogCsmUpload[si])
                {
                    return false;
                }
                (void)ng.volFogCsmUpload[si]->SetName(L"Firedodo_VolFogCsmUpload");
                D3D12_RANGE zeroRead = {0u, 0u};
                if (FAILED(ng.volFogCsmUpload[si]->Map(0u, &zeroRead, &ng.volFogCsmMapped[si])) ||
                    !ng.volFogCsmMapped[si])
                {
                    ng.volFogCsmUpload[si]->Release();
                    ng.volFogCsmUpload[si] = nullptr;
                    return false;
                }
            }
        }
        if (st.directPresentSrvMasterHeap && st.directPresentSrvDescriptorSize > 0u &&
            (ng.lastBoundVolFogFroxel != ng.volFogFroxelIntegratedD3D12 ||
             ng.lastBoundVolFogFroxelHeap != st.directPresentSrvMasterHeap))
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC froxelSrv = {};
            froxelSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            froxelSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            froxelSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            froxelSrv.Texture3D.MostDetailedMip = 0u;
            froxelSrv.Texture3D.MipLevels = 1u;
            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeVolFogFroxelSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(ng.volFogFroxelIntegratedD3D12, &froxelSrv, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeVolFogFroxelSrvSlot);
            ng.lastBoundVolFogFroxel = ng.volFogFroxelIntegratedD3D12;
            ng.lastBoundVolFogFroxelHeap = st.directPresentSrvMasterHeap;
        }
        ng.volFogWidth = froxelW;
        ng.volFogHeight = froxelH;
        ng.volFogDepth = froxelD;
        return true;
    }

    bool ensureDirectNativeScreenShadowTargetsLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 renderW,
        U32 renderH) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev || renderW == 0u || renderH == 0u ||
            !st.directPresentSrvMasterHeap || st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        if (ng.screenShadowInitFailed)
        {
            return false;
        }

        if (!ng.screenShadowRootSig)
        {
            D3D12_DESCRIPTOR_RANGE ranges[3] = {};
            ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            ranges[0].NumDescriptors = 7u; // t0..t6 (t6 = prev-frame linear depth for geometric disocclusion)
            ranges[0].BaseShaderRegister = 0u;
            ranges[0].OffsetInDescriptorsFromTableStart = 0u;
            ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            ranges[1].NumDescriptors = 2u; // u0=shadowMask, u1=curLinDepth
            ranges[1].BaseShaderRegister = 0u;
            ranges[1].OffsetInDescriptorsFromTableStart = 7u;
            ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            ranges[2].NumDescriptors = 1u; // t7=primary albedo, whose alpha tells avatars from the rest
            ranges[2].BaseShaderRegister = 7u;
            ranges[2].OffsetInDescriptorsFromTableStart = 9u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.Num32BitValues = 8u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 3u;
            params[1].DescriptorTable.pDescriptorRanges = ranges;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_STATIC_SAMPLER_DESC samplers[2] = {};
            samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
            samplers[0].ShaderRegister = 0u;
            samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            samplers[1].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
            samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
            samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
            samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
            samplers[1].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
            samplers[1].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            samplers[1].MaxLOD = D3D12_FLOAT32_MAX;
            samplers[1].ShaderRegister = 1u;
            samplers[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 2u;
            rsDesc.pStaticSamplers = samplers;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_ScreenShadowRootSig", ng.screenShadowRootSig))
            {
                ng.screenShadowInitFailed = true;
                return false;
            }
        }

        if (!ng.screenShadowPso)
        {
            const char* ssHlsl = firedodoGetScreenSpaceSunShadowComputeHlsl();
            if (!compileAndCreateNativeComputePsoLocked(
                    dev, ng.screenShadowRootSig, "native_screen_sun_shadow_cs_v19", ssHlsl,
                    "CSScreenSpaceSunShadowMaskMain", ng.screenShadowPso))
            {
                ng.screenShadowInitFailed = true;
                return false;
            }
        }

        if (!ng.screenShadowMaskTex || !ng.screenShadowLinDepthTex[0] || !ng.screenShadowLinDepthTex[1] ||
            ng.screenShadowMaskW != renderW || ng.screenShadowMaskH != renderH)
        {
            const U64 oldBytes = static_cast<U64>(ng.screenShadowMaskW) * ng.screenShadowMaskH;
            const U64 retireFence = st.directPresentFenceValue + 1u;
            auto retireTex = [&](ID3D12Resource*& res, U64 bytes) noexcept {
                if (res)
                {
                    try { st.deferredReleaseQueue.push_back({res, retireFence, bytes}); }
                    catch (...) { res->Release(); }
                    res = nullptr;
                }
            };
            retireTex(ng.screenShadowMaskTex, oldBytes);
            retireTex(ng.screenShadowLinDepthTex[0], oldBytes * 4u);
            retireTex(ng.screenShadowLinDepthTex[1], oldBytes * 4u);
            ng.screenShadowLinDepthPingPongIdx = 0u;
            ng.screenShadowLinDepthValid = false;
            ng.screenShadowMaskW = 0u;
            ng.screenShadowMaskH = 0u;
            ng.lastBoundScreenShadowMask = nullptr;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC maskDesc = {};
            maskDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            maskDesc.Width = renderW;
            maskDesc.Height = renderH;
            maskDesc.DepthOrArraySize = 1u;
            maskDesc.MipLevels = 1u;
            maskDesc.Format = DXGI_FORMAT_R8_UNORM;
            maskDesc.SampleDesc.Count = 1u;
            maskDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            if (FAILED(kept::createWorldSurface(
                    dev, &defHeap, D3D12_HEAP_FLAG_NONE, &maskDesc,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    nullptr, &ng.screenShadowMaskTex)) ||
                !ng.screenShadowMaskTex)
            {
                return false;
            }
            (void)ng.screenShadowMaskTex->SetName(L"Firedodo_ScreenSpaceSunShadowMask");

            D3D12_RESOURCE_DESC linDepthDesc = maskDesc;
            linDepthDesc.Format = DXGI_FORMAT_R32_FLOAT;
            for (U32 li = 0u; li < 2u; ++li)
            {
                if (FAILED(kept::createWorldSurface(
                        dev, &defHeap, D3D12_HEAP_FLAG_NONE, &linDepthDesc,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        nullptr, &ng.screenShadowLinDepthTex[li])) ||
                    !ng.screenShadowLinDepthTex[li])
                {
                    retireTex(ng.screenShadowMaskTex, static_cast<U64>(renderW) * renderH);
                    retireTex(ng.screenShadowLinDepthTex[0], static_cast<U64>(renderW) * renderH * 4u);
                    retireTex(ng.screenShadowLinDepthTex[1], static_cast<U64>(renderW) * renderH * 4u);
                    return false;
                }
                (void)ng.screenShadowLinDepthTex[li]->SetName(
                    li == 0u ? L"Firedodo_ScreenShadowLinDepth0" : L"Firedodo_ScreenShadowLinDepth1");
            }
            ng.screenShadowMaskW = renderW;
            ng.screenShadowMaskH = renderH;
        }

        for (U32 si = 0u; si < 3u; ++si)
        {
            if (!ng.screenShadowCbUpload[si])
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC cbDesc = {};
                cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                cbDesc.Width = 512u;
                cbDesc.Height = 1u;
                cbDesc.DepthOrArraySize = 1u;
                cbDesc.MipLevels = 1u;
                cbDesc.Format = DXGI_FORMAT_UNKNOWN;
                cbDesc.SampleDesc.Count = 1u;
                cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc, D3D12_RESOURCE_STATE_GENERIC_READ,
                        nullptr, __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&ng.screenShadowCbUpload[si]))) ||
                    !ng.screenShadowCbUpload[si])
                {
                    return false;
                }
                (void)ng.screenShadowCbUpload[si]->SetName(L"Firedodo_ScreenShadowCbUpload");
                D3D12_RANGE zeroRead = {0u, 0u};
                if (FAILED(ng.screenShadowCbUpload[si]->Map(0u, &zeroRead, &ng.screenShadowCbMapped[si])) ||
                    !ng.screenShadowCbMapped[si])
                {
                    ng.screenShadowCbUpload[si]->Release();
                    ng.screenShadowCbUpload[si] = nullptr;
                    return false;
                }
            }
        }

        if (ng.lastBoundScreenShadowMask != ng.screenShadowMaskTex ||
            ng.lastBoundScreenShadowMaskHeap != st.directPresentSrvMasterHeap)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R8_UNORM;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;
            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeScreenShadowMaskSrvSlot) *
                static_cast<SIZE_T>(st.directPresentSrvDescriptorSize);
            dev->CreateShaderResourceView(ng.screenShadowMaskTex, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeScreenShadowMaskSrvSlot);
            ng.lastBoundScreenShadowMask = ng.screenShadowMaskTex;
            ng.lastBoundScreenShadowMaskHeap = st.directPresentSrvMasterHeap;
        }
        return true;
    }

    bool ensureDirectNativeMultiProbeCubeArraysLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 radDim,
        U32 radMips,
        DXGI_FORMAT radFmt,
        U32 irrDim,
        U32 irrMips,
        DXGI_FORMAT irrFmt) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        if (!dev || !st.directPresentSrvMasterHeap || st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        const U32 safeRadDim = std::clamp<U32>(radDim, 16u, 512u);
        const U32 safeRadMips = std::clamp<U32>(radMips, 1u, 10u);
        const DXGI_FORMAT safeRadFmt =
            (radFmt != DXGI_FORMAT_UNKNOWN) ? radFmt : DXGI_FORMAT_R11G11B10_FLOAT;
        const U32 safeIrrDim = std::clamp<U32>(irrDim, 8u, 256u);
        const U32 safeIrrMips = std::clamp<U32>(irrMips, 1u, 8u);
        const DXGI_FORMAT safeIrrFmt =
            (irrFmt != DXGI_FORMAT_UNKNOWN) ? irrFmt : DXGI_FORMAT_R11G11B10_FLOAT;

        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defHeap.CreationNodeMask = 1u;
        defHeap.VisibleNodeMask = 1u;

        bool rebindArraySrvs = (ng.lastBoundMultiProbeArrayHeap != st.directPresentSrvMasterHeap);
        const U64 retireFence = st.directPresentFenceValue + 1u;

        if (!ng.multiProbeRadCubeArrayD3D12 ||
            ng.multiProbeRadArrayDim != safeRadDim ||
            ng.multiProbeRadArrayMips != safeRadMips ||
            ng.multiProbeRadArrayFmt != safeRadFmt)
        {
            if (ng.multiProbeRadCubeArrayD3D12)
            {
                const U64 radBpp = (ng.multiProbeRadArrayFmt == DXGI_FORMAT_R16G16B16A16_FLOAT) ? 8u : 4u;
                const U64 oldBytes = static_cast<U64>(ng.multiProbeRadArrayDim) * ng.multiProbeRadArrayDim *
                    6u * kDirectNativeMaxLocalProbeCubes * radBpp;
                try { st.deferredReleaseQueue.push_back({ng.multiProbeRadCubeArrayD3D12, retireFence, oldBytes}); }
                catch (...) { ng.multiProbeRadCubeArrayD3D12->Release(); }
                ng.multiProbeRadCubeArrayD3D12 = nullptr;
            }
            ng.multiProbeRadArrayDim = 0u;
            ng.multiProbeRadArrayMips = 0u;
            ng.multiProbeRadArrayFmt = DXGI_FORMAT_UNKNOWN;
            masterSrvCacheState().lastBoundMultiProbeRadRes.fill(nullptr);
            masterSrvCacheState().lastBoundMultiProbeRadGen.fill(0u);

            D3D12_RESOURCE_DESC arrDesc = {};
            arrDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            arrDesc.Width = safeRadDim;
            arrDesc.Height = safeRadDim;
            arrDesc.DepthOrArraySize = static_cast<UINT16>(kDirectNativeMaxLocalProbeCubes * 6u);
            arrDesc.MipLevels = static_cast<UINT16>(safeRadMips);
            arrDesc.Format = safeRadFmt;
            arrDesc.SampleDesc.Count = 1u;
            arrDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &arrDesc,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    nullptr, __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&ng.multiProbeRadCubeArrayD3D12))) ||
                !ng.multiProbeRadCubeArrayD3D12)
            {
                return false;
            }
            (void)ng.multiProbeRadCubeArrayD3D12->SetName(L"Firedodo_LocalProbeRadCubeArray16");
            ng.multiProbeRadArrayDim = safeRadDim;
            ng.multiProbeRadArrayMips = safeRadMips;
            ng.multiProbeRadArrayFmt = safeRadFmt;
            rebindArraySrvs = true;
        }

        if (!ng.multiProbeIrrCubeArrayD3D12 ||
            ng.multiProbeIrrArrayDim != safeIrrDim ||
            ng.multiProbeIrrArrayMips != safeIrrMips ||
            ng.multiProbeIrrArrayFmt != safeIrrFmt)
        {
            if (ng.multiProbeIrrCubeArrayD3D12)
            {
                const U64 irrBpp = (ng.multiProbeIrrArrayFmt == DXGI_FORMAT_R16G16B16A16_FLOAT) ? 8u : 4u;
                const U64 oldBytes = static_cast<U64>(ng.multiProbeIrrArrayDim) * ng.multiProbeIrrArrayDim *
                    6u * kDirectNativeMaxLocalProbeCubes * irrBpp;
                try { st.deferredReleaseQueue.push_back({ng.multiProbeIrrCubeArrayD3D12, retireFence, oldBytes}); }
                catch (...) { ng.multiProbeIrrCubeArrayD3D12->Release(); }
                ng.multiProbeIrrCubeArrayD3D12 = nullptr;
            }
            ng.multiProbeIrrArrayDim = 0u;
            ng.multiProbeIrrArrayMips = 0u;
            ng.multiProbeIrrArrayFmt = DXGI_FORMAT_UNKNOWN;
            masterSrvCacheState().lastBoundMultiProbeIrrRes.fill(nullptr);
            masterSrvCacheState().lastBoundMultiProbeIrrGen.fill(0u);

            D3D12_RESOURCE_DESC arrDesc = {};
            arrDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            arrDesc.Width = safeIrrDim;
            arrDesc.Height = safeIrrDim;
            arrDesc.DepthOrArraySize = static_cast<UINT16>(kDirectNativeMaxLocalProbeCubes * 6u);
            arrDesc.MipLevels = static_cast<UINT16>(safeIrrMips);
            arrDesc.Format = safeIrrFmt;
            arrDesc.SampleDesc.Count = 1u;
            arrDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &arrDesc,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    nullptr, __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&ng.multiProbeIrrCubeArrayD3D12))) ||
                !ng.multiProbeIrrCubeArrayD3D12)
            {
                return false;
            }
            (void)ng.multiProbeIrrCubeArrayD3D12->SetName(L"Firedodo_LocalProbeIrrCubeArray16");
            ng.multiProbeIrrArrayDim = safeIrrDim;
            ng.multiProbeIrrArrayMips = safeIrrMips;
            ng.multiProbeIrrArrayFmt = safeIrrFmt;
            rebindArraySrvs = true;
        }

        constexpr UINT64 kMetaBytes = sizeof(FiredodoGpuLocalProbeMeta) * kDirectNativeMaxLocalProbeCubes;
        static_assert(kMetaBytes == 1024u, "16-probe metadata buffer must be 1024 bytes");
        for (U32 si = 0u; si < 3u; ++si)
        {
            if (!ng.multiProbeMetaUpload[si])
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC bufDesc = {};
                bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                bufDesc.Width = kMetaBytes;
                bufDesc.Height = 1u;
                bufDesc.DepthOrArraySize = 1u;
                bufDesc.MipLevels = 1u;
                bufDesc.Format = DXGI_FORMAT_UNKNOWN;
                bufDesc.SampleDesc.Count = 1u;
                bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ,
                        nullptr, __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&ng.multiProbeMetaUpload[si]))) ||
                    !ng.multiProbeMetaUpload[si])
                {
                    return false;
                }
                (void)ng.multiProbeMetaUpload[si]->SetName(L"Firedodo_LocalProbeMetaUpload16");
                D3D12_RANGE zeroRead = {0u, 0u};
                if (FAILED(ng.multiProbeMetaUpload[si]->Map(0u, &zeroRead, &ng.multiProbeMetaMapped[si])) ||
                    !ng.multiProbeMetaMapped[si])
                {
                    ng.multiProbeMetaUpload[si]->Release();
                    ng.multiProbeMetaUpload[si] = nullptr;
                    return false;
                }
            }
        }

        if (rebindArraySrvs)
        {
            D3D12_CPU_DESCRIPTOR_HANDLE baseMaster =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            auto cpuAt = [&](U32 idx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                D3D12_CPU_DESCRIPTOR_HANDLE h = baseMaster;
                h.ptr += static_cast<SIZE_T>(idx) * static_cast<SIZE_T>(st.directPresentSrvDescriptorSize);
                return h;
            };

            D3D12_SHADER_RESOURCE_VIEW_DESC radArrSrv = {};
            radArrSrv.Format = ng.multiProbeRadArrayFmt;
            radArrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            radArrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            radArrSrv.TextureCubeArray.MostDetailedMip = 0u;
            radArrSrv.TextureCubeArray.MipLevels = ng.multiProbeRadArrayMips;
            radArrSrv.TextureCubeArray.First2DArrayFace = 0u;
            radArrSrv.TextureCubeArray.NumCubes = kDirectNativeMaxLocalProbeCubes;
            dev->CreateShaderResourceView(
                ng.multiProbeRadCubeArrayD3D12, &radArrSrv, cpuAt(kDirectNativeMultiProbeRadArraySrvSlot));
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeMultiProbeRadArraySrvSlot);

            D3D12_SHADER_RESOURCE_VIEW_DESC irrArrSrv = {};
            irrArrSrv.Format = ng.multiProbeIrrArrayFmt;
            irrArrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            irrArrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            irrArrSrv.TextureCubeArray.MostDetailedMip = 0u;
            irrArrSrv.TextureCubeArray.MipLevels = ng.multiProbeIrrArrayMips;
            irrArrSrv.TextureCubeArray.First2DArrayFace = 0u;
            irrArrSrv.TextureCubeArray.NumCubes = kDirectNativeMaxLocalProbeCubes;
            dev->CreateShaderResourceView(
                ng.multiProbeIrrCubeArrayD3D12, &irrArrSrv, cpuAt(kDirectNativeMultiProbeIrrArraySrvSlot));
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeMultiProbeIrrArraySrvSlot);

            ng.lastBoundMultiProbeArrayHeap = st.directPresentSrvMasterHeap;
        }
        return true;
    }

} // namespace firedodo_d3d12_cutover
