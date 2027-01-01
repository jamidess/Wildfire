// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_shadows.cpp
 * @brief DirectNativePresentRecorder shadow pass, bindless cmdList setup, and static shadow cache evaluation (M3e).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_present_recorder_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_static_instancing_internal.h"
#include "firedodo_d3d12_pos_shadow_vb_internal.h"
#include "firedodo_d3d12_shadow_opt_internal.h"
#include "firedodo_d3d12_shadow_view_part_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"

namespace firedodo_d3d12_cutover
{
    extern bool firedodoGetRenderFrameMirrorReceiverPortal(bool& outHasVisibleReceiver, float outNdcRect[4]) noexcept;

    void DirectNativePresentRecorder::prepareShadowCastersAndRtvSetup()
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
    pendingStaticShadowSliceCommit = {};
    pendingStaticShadowHitMask = 0u;
    pendingStaticShadowHash = {};
    pendingStaticShadowMaskedTexHash = {};
    pendingStaticShadowOpaqueCount = {};
    pendingStaticShadowMaskedCount = {};
    csmCanUseStaticShadowCache = false;
    csmCurOpaqueStaticCount = {};
    csmCurMaskedStaticCount = {};
    csmSliceCacheHit = {};
    csmSliceHitMask = 0u;
    csmMissCascades = {};
    csmNumCacheMissSlices = 0u;
    curStaticShadowVb =
        staticBuffersReady ? staticArenaBatch.plannedVb : st.directPresentStaticVertexDefault;
    curStaticShadowIb =
        staticBuffersReady ? staticArenaBatch.plannedIb : st.directPresentStaticIndexDefault;
    curStaticShadowArenaGen = staticBuffersReady
        ? pktStaticArenaGeneration
        : ((st.staticArenaUploadedGen == pktStaticArenaGeneration) ? pktStaticArenaGeneration : 0u);
    csmDeferredInitClearMask = 0u;
    csmDynamicOverlayCascadeMask = 0u;
    csmStaticCopyCascadeMask = 0x0Fu;

    projCanUseStaticShadowCache = false;
    projSliceCacheHit = {};
    projSliceHasDynamicCasters = {};
    pendingProjShadowSliceCommit = {};
    pendingProjShadowMeta = {};


    shadowsToRecord =
        !zeroGlStartupOrDisconnected && csmShadowDetailEnabled;
    csmCpuTraceStorage.reset();
    csmCpuTrace = nullptr;
    if (probeScene && shadowsToRecord)
    {
        static const bool profileCsmCpu = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_CSM_CPU_RECORD");
            return value && std::strcmp(value, "1") == 0;
        }();
        if (profileCsmCpu) csmCpuTrace = &csmCpuTraceStorage.emplace();
    }
    projShadowsToRecord =
        !zeroGlStartupOrDisconnected &&
        (activeProjectorShadowCount > 0u) &&
        nextGenState().projectorShadowDepthD3D12 != nullptr &&
        nextGenState().projectorShadowDsvHeap != nullptr &&
        st.directPresentShadowPso != nullptr;
    if (!projShadowsToRecord && st.directPresentFrameCbvMapped[slot])
    {
        auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        mappedCb->shadowParams[3] = 0.0f;
        mappedCb->punctualAndWaveBCounts[3] &= ~kWaveCFlagProjectorShadowsActive;
        mappedCb->waterCausticsAndShadowDetailParams[2] = 0.0f;
    }
    if (sStaticProjectorShadowCache.boundDevice &&
        sStaticProjectorShadowCache.boundDevice != st.directPresentDevice)
    {
        sStaticProjectorShadowCache.release();
    }
    if (projShadowsToRecord && !sStaticProjectorShadowCache.cacheDepthD3D12)
    {
        sStaticProjectorShadowCache.release(true);
        D3D12_HEAP_PROPERTIES prHeap = {};
        prHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        prHeap.CreationNodeMask = 1u;
        prHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC prDesc = {};
        prDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        prDesc.Width = kDirectNativeProjectorShadowMapDim;
        prDesc.Height = kDirectNativeProjectorShadowMapDim;
        prDesc.DepthOrArraySize = static_cast<UINT16>(kDirectNativeProjectorShadowSlotCount);
        prDesc.MipLevels = 1u;
        prDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        prDesc.SampleDesc.Count = 1u;
        prDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        prDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE prClear = {};
        prClear.Format = DXGI_FORMAT_D32_FLOAT;
        prClear.DepthStencil.Depth = 1.0f;
        prClear.DepthStencil.Stencil = 0u;

        ID3D12Resource* prCacheTex = nullptr;
        if (SUCCEEDED(st.directPresentDevice->CreateCommittedResource(
                &prHeap,
                D3D12_HEAP_FLAG_NONE,
                &prDesc,
                D3D12_RESOURCE_STATE_COPY_SOURCE,
                &prClear,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&prCacheTex))) &&
            prCacheTex)
        {
            (void)prCacheTex->SetName(L"Firedodo_StaticProjectorShadowCache");
            setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, prCacheTex);
            sStaticProjectorShadowCache.boundDevice = st.directPresentDevice;
            sStaticProjectorShadowCache.cacheDepthD3D12 = prCacheTex;
        }
    }
    if (shadowsToRecord &&
        (!sStaticShadowCache.directPresentStaticShadowCacheD3D12 ||
         !sStaticShadowCache.dsvHeap ||
         sStaticShadowCache.directPresentStaticShadowCacheD3D12->GetDesc().Width != activeShadowDim))
    {
        sStaticShadowCache.release(true);
        D3D12_HEAP_PROPERTIES shHeap = {};
        shHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        shHeap.CreationNodeMask = 1u;
        shHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC shDesc = {};
        shDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        shDesc.Width = activeShadowDim;
        shDesc.Height = activeShadowDim;
        shDesc.DepthOrArraySize = static_cast<UINT16>(kDirectNativeCsmCascadeCount);
        shDesc.MipLevels = 1;
        shDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        shDesc.SampleDesc.Count = 1u;
        shDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        shDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE shClear = {};
        shClear.Format = DXGI_FORMAT_D32_FLOAT;
        shClear.DepthStencil.Depth = 1.0f;
        shClear.DepthStencil.Stencil = 0u;

        ID3D12Resource* cacheTex = nullptr;
        if (SUCCEEDED(st.directPresentDevice->CreateCommittedResource(
                &shHeap,
                D3D12_HEAP_FLAG_NONE,
                shDesc.Width > 0u ? &shDesc : &shDesc,
                D3D12_RESOURCE_STATE_COPY_SOURCE,
                &shClear,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&cacheTex))) &&
            cacheTex)
        {
            (void)cacheTex->SetName(L"Firedodo_StaticCsmShadowCacheArray");
            D3D12_DESCRIPTOR_HEAP_DESC shDsvHeapDesc = {};
            shDsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            shDsvHeapDesc.NumDescriptors = kDirectNativeCsmCascadeCount;
            shDsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            ID3D12DescriptorHeap* shDsvHeap = nullptr;
            if (SUCCEEDED(st.directPresentDevice->CreateDescriptorHeap(
                    &shDsvHeapDesc,
                    __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&shDsvHeap))) &&
                shDsvHeap)
            {
                (void)shDsvHeap->SetName(L"Firedodo_StaticCsmShadowCacheDsvHeap");
                const U32 shDsvStride =
                    st.directPresentDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
                for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                {
                    D3D12_DEPTH_STENCIL_VIEW_DESC shDsvDesc = {};
                    shDsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
                    shDsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                    shDsvDesc.Flags = D3D12_DSV_FLAG_NONE;
                    shDsvDesc.Texture2DArray.MipSlice = 0u;
                    shDsvDesc.Texture2DArray.FirstArraySlice = ci;
                    shDsvDesc.Texture2DArray.ArraySize = 1u;
                    D3D12_CPU_DESCRIPTOR_HANDLE hDsv = shDsvHeap->GetCPUDescriptorHandleForHeapStart();
                    hDsv.ptr += static_cast<SIZE_T>(ci) * shDsvStride;
                    st.directPresentDevice->CreateDepthStencilView(cacheTex, &shDsvDesc, hDsv);
                }
                setD3D12PageableResidencyPriorityMaximum(st.directPresentDevice, cacheTex);
                sStaticShadowCache.directPresentStaticShadowCacheD3D12 = cacheTex;
                sStaticShadowCache.dsvHeap = shDsvHeap;
            }
            else
            {
                if (shDsvHeap) shDsvHeap->Release();
                cacheTex->Release();
            }
        }
    }

    rtv = st.directPresentRtvHeap->GetCPUDescriptorHandleForHeapStart();
    dsv = st.directPresentDsvHeap->GetCPUDescriptorHandleForHeapStart();
    uiDsv = dsv;
    if (st.directPresentUiDepthD3D12 != nullptr)
    {
        uiDsv.ptr += static_cast<SIZE_T>(2u) * st.directPresentDsvDescriptorSize;
    }
    worldRtv = directPresentWorldRtv(
        st.directPresentDevice, st.directPresentRtvHeap, hdrWorldColor || sdrWorldColor);

    worldVpW = zeroGlStartupOrDisconnected ? width : renderW;
    worldVpH = zeroGlStartupOrDisconnected ? height : renderH;

    vpDesc = {};
    vpDesc.TopLeftX = 0.0f;
    vpDesc.TopLeftY = 0.0f;
    vpDesc.Width = static_cast<float>(worldVpW);
    vpDesc.Height = static_cast<float>(worldVpH);
    vpDesc.MinDepth = 0.0f;
    vpDesc.MaxDepth = 1.0f;

    fullScissor = {0, 0, static_cast<LONG>(worldVpW), static_cast<LONG>(worldVpH)};

    outputVpDesc = {};
    outputVpDesc.TopLeftX = 0.0f;
    outputVpDesc.TopLeftY = 0.0f;
    outputVpDesc.Width = static_cast<float>(width);
    outputVpDesc.Height = static_cast<float>(height);
    outputVpDesc.MinDepth = 0.0f;
    outputVpDesc.MaxDepth = 1.0f;

    outputScissor = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};

    unjitteredViewProj = pktViewProjMatrix;
    unjitteredInvViewProj = pktInvViewProjMatrix;
    frameJitterPixels = pktJitterPixels;

    jitterNdcX = 0.0f;
    jitterNdcY = 0.0f;
    if ((dlssPreparedThisFrame || fsr3PreparedThisFrame) && pktSettings.renderCameraJitter)
    {
        const double scaleX = static_cast<double>(width) / static_cast<double>(std::max<U32>(1u, renderW));
        const double scaleY = static_cast<double>(height) / static_cast<double>(std::max<U32>(1u, renderH));
        // Phase 1 (F13): NVIDIA DLSS-RR Integration Guide recommends >= 32 jitter phases when RR is active.
        const bool rrJitterActive =
            dlssPreparedThisFrame &&
            pktSettings.renderDirectXRaytracing &&
            pktSettings.renderDlssRayReconstruction &&
            firedodoIsStagedDlssRrRuntimeAvailable();
        const long minJitterPhases = rrJitterActive ? 32l : 16l;
        const U32 phaseCount = static_cast<U32>(
            std::clamp<long>(std::lround(8.0 * scaleX * scaleY), minJitterPhases, 64l));
        const U32 jitterPhaseIndex = static_cast<U32>((st.directPresentFrameSerial % phaseCount) + 1u);
        frameJitterPixels = computeHalton23SubpixelJitterDirectPhase(jitterPhaseIndex);
        jitterNdcX = (2.0f * frameJitterPixels[0]) / static_cast<float>(std::max<U32>(1u, renderW));
        jitterNdcY = (-2.0f * frameJitterPixels[1]) / static_cast<float>(std::max<U32>(1u, renderH));
    }
    else if (nativeTaaActiveThisFrame)
    {
        // R78 (C3): Verify TAA compute pipeline and targets are ready BEFORE applying subpixel jitter
        // so a failed TAA resolve never leaves the user with an un-resolved jittering image.
        const bool taaResolveReady =
            st.directPresentWorldHdrD3D12 != nullptr &&
            st.directPresentWorldHdrUpscaledD3D12 != nullptr &&
            st.directPresentSrvHeap != nullptr &&
            st.directPresentSrvDescriptorSize != 0u &&
            ensureDirectNativeTaaTargetsLocked(st, width, height) &&
            ng.nativeTaaRootSig != nullptr &&
            ng.nativeTaaResolvePso != nullptr;
        if (taaResolveReady)
        {
            const double taaScaleX = static_cast<double>(width) / static_cast<double>(std::max<U32>(1u, renderW));
            const double taaScaleY = static_cast<double>(height) / static_cast<double>(std::max<U32>(1u, renderH));
            const U32 taaPhaseCount = static_cast<U32>(
                std::clamp<long>(std::lround(8.0 * taaScaleX * taaScaleY), 8l, 32l));
            const U32 jitterPhaseIndex = static_cast<U32>((st.directPresentFrameSerial % taaPhaseCount) + 1u);
            frameJitterPixels = computeHalton23SubpixelJitterDirectPhase(jitterPhaseIndex);
            jitterNdcX = (2.0f * frameJitterPixels[0]) / static_cast<float>(std::max<U32>(1u, renderW));
            jitterNdcY = (-2.0f * frameJitterPixels[1]) / static_cast<float>(std::max<U32>(1u, renderH));
        }
        else
        {
            nativeTaaActiveThisFrame = false;
            ng.nativeTaaHistoryValid = false;
            frameJitterPixels = {0.0f, 0.0f};
        }
    }
    else
    {
        frameJitterPixels = {0.0f, 0.0f};
    }
    if (activePktSlot)
    {
        activePktSlot->jitterPixels = frameJitterPixels;
        std::lock_guard<std::mutex> stLock(st.mutex);
        st.jitterPixels = frameJitterPixels;
    }
    else
    {
        st.jitterPixels = frameJitterPixels;
    }

    rasterViewProj = unjitteredViewProj;
    rasterInvViewProj = unjitteredInvViewProj;
    planarMirrorJitteredViewProj = pktPlanarMirrorVp;
    if (jitterNdcX != 0.0f || jitterNdcY != 0.0f)
    {
        for (std::size_t col = 0u; col < 4u; ++col)
        {
            rasterViewProj[0u + col] += jitterNdcX * unjitteredViewProj[12u + col];
            rasterViewProj[4u + col] += jitterNdcY * unjitteredViewProj[12u + col];
            planarMirrorJitteredViewProj[0u + col] += jitterNdcX * pktPlanarMirrorVp[12u + col];
            planarMirrorJitteredViewProj[4u + col] += jitterNdcY * pktPlanarMirrorVp[12u + col];
        }
        if (!invertMatrix4x4RowMajor(rasterViewProj, rasterInvViewProj))
        {
            rasterInvViewProj = unjitteredInvViewProj;
        }
    }
    if (st.directPresentFrameCbvMapped[slot])
    {
        auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        mappedCb->planarMirrorViewProj = planarMirrorJitteredViewProj;
    }

    legacyAlphaNearGeometry = legacyAlphaNearGeometryEnabled() &&
        !reverseMainDepthPrepass && st.directPresentWorldStarted &&
        usingPrimarySceneDraws;



    bindlessActiveThisFrame = false;
    indirectActiveThisFrame = false;
    persistentSceneActiveThisFrame = false;
    persistentSceneDrawCount32 = 0u;
    recordedGpuSceneUpdatesThisFrame = false;
    const auto& fallbackPersistentMetaVec = firedodo_d3d12_gpu_scene::mainThreadStagedDrawPersistentMeta();
    persistentMetaPtr = activePktSlot
        ? (!activePktSlot->drawPersistentMeta.empty() ? activePktSlot->drawPersistentMeta.data() : nullptr)
        : (!fallbackPersistentMetaVec.empty() ? fallbackPersistentMetaVec.data() : nullptr);
    persistentMetaCount = activePktSlot
        ? activePktSlot->drawPersistentMeta.size()
        : fallbackPersistentMetaVec.size();
    const float rawLodFactor = activePktSlot
        ? activePktSlot->volumeLodFactor
        : firedodo_d3d12_gpu_scene::mainThreadStagedVolumeLodFactor();
    activeVolumeLodFactor = (std::isfinite(rawLodFactor) && rawLodFactor > 0.0f) ? rawLodFactor : 1.0f;
    activeDrawsTotalCount = activeDrawsRef.size();
    sceneDrawViews = {};
    pbrAuthoredMaskSceneFlag = pbrAuthoredMaskTrialEnabled();
    mainImpostorBillboardCount = 0u;
    shadowImpostorBillboardCount = 0u;
    ng.impostorBakesLastFrame.store(0u, std::memory_order_relaxed);
    ng.impostorSoftAlphaDrawsBakedLastFrame.store(0u, std::memory_order_relaxed);
    ng.impostorBillboardsDrawnLastFrame.store(0u, std::memory_order_relaxed);
    ng.impostorShadowBillboardsDrawnLastFrame.store(0u, std::memory_order_relaxed);
    staticCsmBatches = {};
    staticCsmNearMaskedTextureSlots = {};
    staticCsmIndirectArgs = nullptr;
    profileStaticCsmIndirect = staticCsmIndirectProfilingEnabled();
    csmPrepareMs = 0.0;
    }

    void DirectNativePresentRecorder::noteSubmittedWorldSlotLocal(WorkerSceneRecordStats& ls, U32 srvSlot, U8 roleMask) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (!submittedWorldTextures) return;
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
        if (wi >= kDirectNativeWorldTexSlotCount) return;
        if ((roleMask & D3D12WorldTextureUseSample::Normal) != 0u)
        {
            setWorldSlotBit(ls.usedNormalSlotBits, wi);
        }
        if ((roleMask & D3D12WorldTextureUseSample::Other) != 0u)
        {
            setWorldSlotBit(ls.usedOtherSlotBits, wi);
        }
    }

    bool DirectNativePresentRecorder::checkWorldSlotFullChannelsLocal(U32 wi, WorkerSceneRecordStats& ls) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (wi >= kDirectNativeWorldTexSlotCount) return false;
        if (testWorldSlotBit(slotNeedsFullChannelsUpgradeBits, wi))
        {
            setWorldSlotBit(ls.roleUpgradeBits, wi);
        }
        return testWorldSlotBit(slotNonBc5BindableBits, wi);
    }

    U32 DirectNativePresentRecorder::resolveReadyWorldTexSlotLocal(
        U32 slotVal,
        U32 fallbackSlot,
        bool fullChannels,
        WorkerSceneRecordStats& ls) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotVal);
        if (wi < kDirectNativeWorldTexSlotCount)
        {
            if (!testWorldSlotBit(slotPacketValidBits, wi))
            {
                ++ls.textureKeyRejectChecks;
                return fallbackSlot;
            }
            if ((!fullChannels || checkWorldSlotFullChannelsLocal(wi, ls)) &&
                testWorldSlotBit(slotExtentReadyBits, wi))
            {
                noteWorldTexUploadReferencedForAsyncSync(wi);
                return slotVal;
            }
            return fallbackSlot;
        }
        if (slotVal < kDirectNativeWorldTexBaseSlot && slotVal != 4u && slotVal != 5u)
        {
            return slotVal;
        }
        return fallbackSlot;
    }

    void DirectNativePresentRecorder::initSceneGraphicsCmdListState(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        bool bindMainWorldRtv,
        std::array<float, 4>& ioEmissiveRgb) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        recList->SetGraphicsRootSignature(st.directPresentRootSig);
        ioEmissiveRgb = {};
        if (pbrEmissiveRgb)
        {
            recList->SetGraphicsRoot32BitConstants(8u, 4u, ioEmissiveRgb.data(), 0u);
        }
        if (st.directPresentFrameCbvUpload[slot])
        {
            recList->SetGraphicsRootConstantBufferView(
                3u, st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
        }
        recList->SetGraphicsRootDescriptorTable(2u, srvGpuHandle(5u));
        recList->SetGraphicsRootDescriptorTable(4u, defaultWhiteSrv);
        recList->SetGraphicsRootDescriptorTable(5u, defaultWhiteSrv);
        recList->SetGraphicsRootDescriptorTable(6u, defaultWhiteSrv);
        recList->SetGraphicsRootDescriptorTable(7u, srvGpuHandle(kDirectNativeLocalProbeSrvSlot));
        ls.rootDescTableCalls += 5u;
        if (bindMainWorldRtv)
        {
            recList->OMSetRenderTargets(1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &dsv);
            recList->RSSetViewports(1u, &vpDesc);
            recList->RSSetScissorRects(1u, &fullScissor);
        }
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }

    void DirectNativePresentRecorder::recordTimestamp2AndMainTargetClear(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        bool bindShadowTableAndWorldRtv) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (st.directPresentTimestampQueryHeap)
        {
            const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
            recList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 2u);
            recList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 8u);
            recList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 9u);
            recList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 10u);
            recList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 11u);
            recList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 12u);
            noteDirectNativeTimestampMask(
                st,
                slot,
                (1u << 2u) | (1u << 8u) | (1u << 9u) | (1u << 10u) | (1u << 11u) | (1u << 12u));
        }
        if (bindShadowTableAndWorldRtv)
        {
            recList->SetGraphicsRootDescriptorTable(2u, srvGpuHandle(5u));
            ++ls.rootDescTableCalls;
        }
        auto runPrimaryTargetClear = [&](ID3D12GraphicsCommandList* cl) noexcept {
            if (hdrWorldColor && !zeroGlStartupOrDisconnected && st.directPresentWorldHdrD3D12)
            {
                cl->ClearRenderTargetView(worldRtv, kDirectPresentHdrWorldClear, 0u, nullptr);
            }
            else
            {
                cl->ClearRenderTargetView(
                    rtv,
                    zeroGlStartupOrDisconnected ? kZeroGlStartupClear : kDirectPresentSkyClear,
                    0u,
                    nullptr);
            }
            cl->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, mainDepthClear, 0u, 0u, nullptr);
            if (bindShadowTableAndWorldRtv)
            {
                cl->OMSetRenderTargets(1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &dsv);
                cl->RSSetViewports(1u, &vpDesc);
                cl->RSSetScissorRects(1u, &fullScissor);
            }
        };
        if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
        {
            using namespace firedodo_d3d12_render_graph;
            static thread_local FiredodoRenderGraph sPrimaryClearRg{};
            sPrimaryClearRg.reset();

            RgResourceDesc tgtDesc{};
            tgtDesc.name = "DirectPresentTarget";
            tgtDesc.resource = st.directPresentTargetD3D12;
            tgtDesc.initialAccess = RgResourceAccess::Common;
            tgtDesc.finalAccess = RgResourceAccess::RenderTarget;
            tgtDesc.isPersistentHistory = true;
            tgtDesc.isAliasEligible = false;
            const std::uint32_t rTgt = sPrimaryClearRg.declareResource(tgtDesc);

            const RgPassAccess rtAcc[1] = {{rTgt, RgResourceAccess::RenderTarget}};
            auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runPrimaryTargetClear)>(raw))(cl);
            };
            (void)sPrimaryClearRg.addPass(
                "Main_PrimaryTargetClear", RgQueueKind::Direct, rtAcc, 1u, tramp, &runPrimaryTargetClear);
            if (sPrimaryClearRg.compile(false))
            {
                sPrimaryClearRg.execute(
                    recList, false,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgShadowExec.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(1u, std::memory_order_relaxed);
            }
        }
        else
        {
            D3D12_RESOURCE_BARRIER targetToRt = {};
            targetToRt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            targetToRt.Transition.pResource = st.directPresentTargetD3D12;
            targetToRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            targetToRt.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
            targetToRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            recList->ResourceBarrier(1u, &targetToRt);
            ++ls.resourceBarrierCalls;
            ++ls.resourceTransitionsCount;
            runPrimaryTargetClear(recList);
        }
    }

    float DirectNativePresentRecorder::computeShadowMaskCutoff(const D3D12NativeMeshDrawItem& draw) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (draw.pipelineKind == 2u)
        {
            if ((draw.materialFlags & 128u) != 0u)
            {
                return std::max(draw.texCoordScaleBias[2], 0.55f);
            }
            return (draw.texCoordScaleBias[2] > 0.01f) ? draw.texCoordScaleBias[2] : 0.35f;
        }
        return draw.texCoordScaleBias[2];
    }

    U32 DirectNativePresentRecorder::makeBindlessPassModeFlags(U32 passMode) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        U32 f = (passMode & 0xFFu);
        if (reverseMainDepthPrepass) f |= 256u;
        if (pbrAuthoredMaskSceneFlag) f |= 512u;
        if (capturedIblReady) f |= 1024u;
        if (pbrEmissiveRgb) f |= 2048u;
        if (persistentSceneActiveThisFrame) f |= firedodo_d3d12_gpu_scene::kBindlessPassFlagWorldSpacePackets;
        return f;
    }

    ID3D12Resource* DirectNativePresentRecorder::activeDrawPacketBuffer() noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        return (persistentSceneActiveThisFrame && ng.gpuSceneDrawPacketsDefault)
            ? ng.gpuSceneDrawPacketsDefault
            : ng.gpuDrawPacketDefault;
    }

    ID3D12Resource* DirectNativePresentRecorder::activeCullBoundsBuffer() noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        return (persistentSceneActiveThisFrame && ng.gpuSceneCullBoundsDefault)
            ? ng.gpuSceneCullBoundsDefault
            : ng.gpuCullBoundsDefault;
    }

    void DirectNativePresentRecorder::bindBindlessGraphicsSceneState(
        ID3D12GraphicsCommandList* recList,
        U32 passMode,
        bool bindMainWorldRtv) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        recList->SetGraphicsRootSignature(ng.bindlessSceneRootSig);
        const U32 pushInit[4] = {
            0u, srvFrameDescriptorBase, makeBindlessPassModeFlags(passMode), activeSamplerBankBase};
        recList->SetGraphicsRoot32BitConstants(0u, 4u, pushInit, 0u);
        if (st.directPresentFrameCbvUpload[slot])
        {
            recList->SetGraphicsRootConstantBufferView(
                1u, st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
        }
        const D3D12_GPU_VIRTUAL_ADDRESS passCbGpuVa =
            ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress();
        recList->SetGraphicsRootConstantBufferView(2u, passCbGpuVa);
        if (ID3D12Resource* const pktBuf = activeDrawPacketBuffer())
        {
            recList->SetGraphicsRootShaderResourceView(3u, pktBuf->GetGPUVirtualAddress());
        }
        recList->SetGraphicsRootShaderResourceView(
            4u,
            gpuSkinBatch.plannedSkinnedPrevPos
                ? gpuSkinBatch.plannedSkinnedPrevPos->GetGPUVirtualAddress()
                : passCbGpuVa);
        if (bindMainWorldRtv)
        {
            recList->OMSetRenderTargets(1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &dsv);
            recList->RSSetViewports(1u, &vpDesc);
            recList->RSSetScissorRects(1u, &fullScissor);
        }
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }

    void DirectNativePresentRecorder::emitImpostorBillboardsOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        ID3D12PipelineState* bbPso,
        U32 passMode,
        U32 firstInstOffset,
        U32 instCount,
        bool isShadowPass) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (!bindlessActiveThisFrame ||
            !bbPso ||
            instCount == 0u ||
            !ng.impostorBillboardInstUpload[slot])
        {
            return;
        }
        recList->SetPipelineState(bbPso);
        ++ls.psoSwitchCount;
        recList->IASetVertexBuffers(0u, 1u, nullptr);
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        recList->SetGraphicsRootShaderResourceView(
            3u, ng.impostorBillboardInstUpload[slot]->GetGPUVirtualAddress());
        const U32 bbPush[4] = {
            firstInstOffset,
            srvFrameDescriptorBase,
            makeBindlessPassModeFlags(passMode) & ~firedodo_d3d12_gpu_scene::kBindlessPassFlagWorldSpacePackets,
            activeSamplerBankBase};
        recList->SetGraphicsRoot32BitConstants(0u, 4u, bbPush, 0u);
        recList->DrawInstanced(6u, instCount, 0u, 0u);
        ++ls.drawInstancedCount;
        if (isShadowPass)
        {
            ++ls.shadowDrawCount;
        }
        else
        {
            ++ls.threeDDrawCalls;
        }
        if (ID3D12Resource* const pktBuf = activeDrawPacketBuffer())
        {
            recList->SetGraphicsRootShaderResourceView(3u, pktBuf->GetGPUVirtualAddress());
        }
    }

    D3D12_CPU_DESCRIPTOR_HANDLE DirectNativePresentRecorder::shadowDsvForCascade(U32 ci) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        D3D12_CPU_DESCRIPTOR_HANDLE h = st.directPresentDsvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(shadowCascadeDsvSlotIndex(ci)) * st.directPresentDsvDescriptorSize;
        return h;
    }

    void DirectNativePresentRecorder::recordShadowDrawsForModesOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        bool& boundBindlessOnList,
        int minArenaMode,
        int maxArenaMode,
        U32 ci,
        U32 extraBindlessPassFlags,
        bool countDynamicOverlay) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (!sceneBuffersReady || ci >= kDirectNativeCsmCascadeCount) return;
        const bool pbrAuthoredMask = pbrAuthoredMaskSceneFlag;
        const auto& cascadeVp = st.csmViewProj[ci];
        constexpr UINT64 kPassCbStrideGpu =
            static_cast<UINT64>((sizeof(FiredodoBindlessPassFrameCB) + 255u) & ~std::size_t{255u});
        if (bindlessActiveThisFrame)
        {
            const auto csmRecordStart = profileStaticCsmIndirect
                ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (!boundBindlessOnList)
            {
                bindBindlessGraphicsSceneState(recList, 2u, false);
                boundBindlessOnList = true;
            }
            const U32 shModeFlags = makeBindlessPassModeFlags(2u) | extraBindlessPassFlags;
            recList->SetGraphicsRoot32BitConstants(0u, 1u, &shModeFlags, 2u);
            recList->SetGraphicsRootConstantBufferView(
                2u,
                ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress() +
                    static_cast<UINT64>(1u + ci) * kPassCbStrideGpu);
            // Round 58 (Gap G13): bind 12 B position-only static shadow VB for opaque static draws (-66.7% fetch).
            D3D12_VERTEX_BUFFER_VIEW staticPosVbvLocal = {};
            const D3D12_VERTEX_BUFFER_VIEW* staticPosVbvPtr = nullptr;
            if (staticBuffersReady && firedodo_d3d12_pos_shadow_vb::posOnlyShadowVbEnabled())
            {
                if (staticArenaBatchStorage && staticArenaBatchStorage->posVbvReady)
                {
                    staticPosVbvLocal = staticArenaBatchStorage->posVbv;
                    staticPosVbvPtr = &staticPosVbvLocal;
                }
                else if (!staticArenaBatchStorage && ng.directPresentStaticPosVertexDefault && staticVbv.SizeInBytes > 0u)
                {
                    const U32 reqPosBytes =
                        (staticVbv.SizeInBytes / static_cast<U32>(sizeof(D3D12NativeSceneVertex))) *
                        firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes;
                    if (reqPosBytes > 0u && reqPosBytes <= ng.directPresentStaticPosVertexCapBytes)
                    {
                        staticPosVbvLocal.BufferLocation = ng.directPresentStaticPosVertexDefault->GetGPUVirtualAddress();
                        staticPosVbvLocal.SizeInBytes = reqPosBytes;
                        staticPosVbvLocal.StrideInBytes = firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes;
                        staticPosVbvPtr = &staticPosVbvLocal;
                    }
                }
            }
            if (gpuCsmIndirectActiveThisFrame)
            {
                if (csmIndEngine.hasDispatchedCurrentFrame())
                {
                    bool pipeStatsSh0 = false;
                    const U32 psQueryIdx =
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame + 0u;
                    if (ci == 0u &&
                        st.directPresentPipeStatsCaptureThisFrame &&
                        st.directPresentPipeStatsQueryHeap &&
                        (st.directPresentPipeStatsWrittenMasks[slot].fetch_or(1u << 0u, std::memory_order_acq_rel) & (1u << 0u)) == 0u)
                    {
                        recList->BeginQuery(st.directPresentPipeStatsQueryHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, psQueryIdx);
                        pipeStatsSh0 = true;
                    }
                    firedodo_d3d12_csm_indirect::CsmIndirectRecordStats recStats{};
                    csmIndEngine.recordCascadeExecuteIndirect(
                        {recList, ng.bindlessIndirectCmdSig, ng.bindlessShadowPso, ng.bindlessShadowAlphaMaskPso,
                         &staticVbv, &staticIbv, &dynamicVbv, &dynamicIbv, &gpuSkinnedVbv, &gpuRiggedIbv,
                         staticBuffersReady, dynamicBuffersReady, gpuSkinnedBuffersReady,
                         ci, minArenaMode, maxArenaMode, countDynamicOverlay,
                         csmGpuDigest.lanePsoCounts,
                         csmGpuDigest.hasPerCascadeStats ? csmGpuDigest.lanePsoCascadeCounts : nullptr,
                         ng.opaqueBackCullActive ? ng.bindlessShadowDoubleSidedPso : nullptr,
                         staticPosVbvPtr},
                        recStats);
                    if (ng.opaqueBackCullActive && maxArenaMode >= 1 &&
                        !indirectDoubleSidedStaticOis.empty() &&
                        ng.bindlessShadowDoubleSidedPso && staticBuffersReady &&
                        sceneDrawViews.sortedOpaquePtr && sceneDrawViews.drawToPacketIdxPtr)
                    {
                        recList->SetPipelineState(ng.bindlessShadowDoubleSidedPso);
                        recList->IASetVertexBuffers(0u, 1u, staticPosVbvPtr ? staticPosVbvPtr : &staticVbv);
                        if (staticPosVbvPtr)
                        {
                            firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowBinds.fetch_add(1u, std::memory_order_relaxed);
                        }
                        recList->IASetIndexBuffer(&staticIbv);
                        ++ls.psoSwitchCount;
                        const std::size_t dsShCount = indirectDoubleSidedStaticOis.size();
                        const bool dsShInstOn = firedodo_d3d12_static_instancing::staticInstancingEnabled();
                        for (std::size_t dsi = 0u; dsi < dsShCount; ++dsi)
                        {
                            const U32 oi = indirectDoubleSidedStaticOis[dsi];
                            if (oi >= sceneDrawViews.sortedOpaqueCount) continue;
                            const U32 di = sceneDrawViews.sortedOpaquePtr[oi].di;
                            if (di >= activeDrawsTotalCount || di >= sceneDrawViews.drawToPacketIdxCount) continue;
                            const U32 pktIdx = sceneDrawViews.drawToPacketIdxPtr[di];
                            if (pktIdx == 0xFFFFFFFFu) continue;
                            const auto& draw = activeDrawsRef[di];
                            if (!draw.useStaticArena || (draw.materialFlags & (kMatFlagUnlitFullbright | kSceneRiggedNoShadowFlag)) != 0u) continue;
                            const bool useShadowIb = draw.shadowIndexCount >= 3u;
                            const U32 effIdxCnt = useShadowIb ? draw.shadowIndexCount : draw.indexCount;
                            const U32 effFirstIdx = useShadowIb ? draw.shadowFirstIndex : draw.firstIndex;
                            U32 instCount = 1u;
                            if (dsShInstOn)
                            {
                                while (dsi + instCount < dsShCount &&
                                       instCount < firedodo_d3d12_static_instancing::kMaxStaticInstanceRunCpu)
                                {
                                    const U32 nxtOi = indirectDoubleSidedStaticOis[dsi + instCount];
                                    if (nxtOi >= sceneDrawViews.sortedOpaqueCount) break;
                                    const U32 nxtDi = sceneDrawViews.sortedOpaquePtr[nxtOi].di;
                                    if (nxtDi >= activeDrawsTotalCount || nxtDi >= sceneDrawViews.drawToPacketIdxCount) break;
                                    const U32 nxtPkt = sceneDrawViews.drawToPacketIdxPtr[nxtDi];
                                    const auto& nxtDraw = activeDrawsRef[nxtDi];
                                    if (!nxtDraw.useStaticArena || (nxtDraw.materialFlags & (kMatFlagUnlitFullbright | kSceneRiggedNoShadowFlag)) != 0u) break;
                                    const bool nxtUseShIb = nxtDraw.shadowIndexCount >= 3u;
                                    const U32 nxtIdxCnt = nxtUseShIb ? nxtDraw.shadowIndexCount : nxtDraw.indexCount;
                                    const U32 nxtFirstIdx = nxtUseShIb ? nxtDraw.shadowFirstIndex : nxtDraw.firstIndex;
                                    if (!firedodo_d3d12_static_instancing::canExtendDirectStaticRun(
                                            pktIdx, instCount, effIdxCnt, effFirstIdx, draw.baseVertex,
                                            nxtPkt, nxtIdxCnt, nxtFirstIdx, nxtDraw.baseVertex))
                                    {
                                        break;
                                    }
                                    ++instCount;
                                }
                                if (instCount > 1u)
                                {
                                    firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                                    firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.shadowDirectMergedDraws.fetch_add(instCount - 1u, std::memory_order_relaxed);
                                    dsi += static_cast<std::size_t>(instCount - 1u);
                                }
                            }
                            recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                            recList->DrawIndexedInstanced(
                                effIdxCnt,
                                instCount,
                                effFirstIdx,
                                draw.baseVertex,
                                0u);
                            ++ls.drawIndexedCount;
                            ls.shadowDrawCount += instCount;
                        }
                    }
                    if (pipeStatsSh0)
                    {
                        recList->EndQuery(st.directPresentPipeStatsQueryHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, psQueryIdx);
                    }
                    firedodo_d3d12_csm_indirect::mergeCsmRecordStats(ls, recStats);
                }
                if (profileStaticCsmIndirect)
                    ls.csmDrawRecordMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - csmRecordStart).count();
                return;
            }
            ID3D12PipelineState* currentShadowPso = nullptr;
            int boundShadowArenaMode = -1;
            for (int shadowPassKind = 0; shadowPassKind < 2; ++shadowPassKind)
            {
                const bool isAlphaMaskShadow = (shadowPassKind == 1);
                ID3D12PipelineState* targetShadowPso = isAlphaMaskShadow
                    ? ng.bindlessShadowAlphaMaskPso
                    : ng.bindlessShadowPso;
                if (!targetShadowPso) continue;

                for (int targetArenaMode = maxArenaMode; targetArenaMode >= minArenaMode; --targetArenaMode)
                {
                    const bool wantStatic = (targetArenaMode == 1);
                    const U32* const shadowIndexPtr = isAlphaMaskShadow
                        ? (wantStatic ? sceneDrawViews.staticMaskedShadowCascadePtr[ci] : sceneDrawViews.dynamicMaskedShadowCascadePtr[ci])
                        : (wantStatic ? sceneDrawViews.staticOpaqueShadowCascadePtr[ci] : sceneDrawViews.dynamicOpaqueShadowCascadePtr[ci]);
                    const std::size_t shadowIndexCount = isAlphaMaskShadow
                        ? (wantStatic ? sceneDrawViews.staticMaskedShadowCascadeCount[ci] : sceneDrawViews.dynamicMaskedShadowCascadeCount[ci])
                        : (wantStatic ? sceneDrawViews.staticOpaqueShadowCascadeCount[ci] : sceneDrawViews.dynamicOpaqueShadowCascadeCount[ci]);
                    if (!shadowIndexPtr || shadowIndexCount == 0u) continue;

                    if (currentShadowPso != targetShadowPso)
                    {
                        recList->SetPipelineState(targetShadowPso);
                        currentShadowPso = targetShadowPso;
                        ++ls.psoSwitchCount;
                    }

                    const StaticCsmIndirectBatch& batch = staticCsmBatches[ci][shadowPassKind];
                    if (wantStatic && staticCsmIndirectArgs && batch.commandCount != 0u)
                    {
                        const bool usePosVbvHere = (!isAlphaMaskShadow && staticPosVbvPtr != nullptr);
                        const int wantBindKey = usePosVbvHere ? 3 : 1;
                        if (boundShadowArenaMode != wantBindKey)
                        {
                            recList->IASetVertexBuffers(0u, 1u, usePosVbvHere ? staticPosVbvPtr : &staticVbv);
                            recList->IASetIndexBuffer(&staticIbv);
                            boundShadowArenaMode = wantBindKey;
                            if (usePosVbvHere)
                            {
                                firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowBinds.fetch_add(1u, std::memory_order_relaxed);
                            }
                        }
                        recList->ExecuteIndirect(
                            ng.bindlessIndirectCmdSig,
                            batch.commandCount,
                            staticCsmIndirectArgs,
                            batch.byteOffset,
                            nullptr,
                            0u);
                        ++ls.csmStaticIndirectBatches;
                        ls.csmStaticIndirectDraws += batch.commandCount;
                        ls.shadowDrawCount += batch.commandCount;
                        if (countDynamicOverlay) ls.csmDynamicOverlayDraws += batch.commandCount;
                        if (isAlphaMaskShadow && ci == 0u && submittedWorldTextures)
                        {
                            for (std::size_t word = 0u; word < kWorldBitWords; ++word)
                            {
                                ls.usedOtherSlotBits[word] |= staticCsmNearMaskedTextureSlots[word];
                            }
                        }
                        continue;
                    }

                    for (std::size_t si = 0u; si < shadowIndexCount; ++si)
                    {
                        const U32 di = shadowIndexPtr[si];
                        if (di >= activeDrawsTotalCount) continue;
                        const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                            ? sceneDrawViews.drawToPacketIdxPtr[di]
                            : 0xFFFFFFFFu;
                        if (pktIdx == 0xFFFFFFFFu) continue;
                        const auto& draw = activeDrawsRef[di];
                        const int actualShadowArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                            ? 2
                            : (draw.useStaticArena ? 1 : 0);
                        if (actualShadowArena == 2 && !gpuSkinnedBuffersReady) continue;
                        if (actualShadowArena == 1 && !staticBuffersReady) continue;
                        if (actualShadowArena == 0 && !dynamicBuffersReady) continue;
                        ID3D12PipelineState* drawShadowPso = targetShadowPso;
                        if (!isAlphaMaskShadow && ng.opaqueBackCullActive &&
                            (draw.opaqueDoubleSidedOrMirrored || actualShadowArena == 2) &&
                            ng.bindlessShadowDoubleSidedPso)
                        {
                            drawShadowPso = ng.bindlessShadowDoubleSidedPso;
                        }
                        if (currentShadowPso != drawShadowPso)
                        {
                            recList->SetPipelineState(drawShadowPso);
                            currentShadowPso = drawShadowPso;
                            ++ls.psoSwitchCount;
                        }
                        const bool usePosVbvDir = (actualShadowArena == 1 && !isAlphaMaskShadow && staticPosVbvPtr != nullptr);
                        const int wantDirBindKey = usePosVbvDir ? 3 : actualShadowArena;
                        if (boundShadowArenaMode != wantDirBindKey)
                        {
                            const D3D12_VERTEX_BUFFER_VIEW* shVbv = (actualShadowArena == 2)
                                ? &gpuSkinnedVbv
                                : (actualShadowArena == 1 ? (usePosVbvDir ? staticPosVbvPtr : &staticVbv) : &dynamicVbv);
                            const D3D12_INDEX_BUFFER_VIEW* shIbv = (actualShadowArena == 2)
                                ? &gpuRiggedIbv
                                : (actualShadowArena == 1 ? &staticIbv : &dynamicIbv);
                            recList->IASetVertexBuffers(0u, 1u, shVbv);
                            recList->IASetIndexBuffer(shIbv);
                            boundShadowArenaMode = wantDirBindKey;
                            if (usePosVbvDir)
                            {
                                firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowBinds.fetch_add(1u, std::memory_order_relaxed);
                            }
                        }
                        recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                        if (isAlphaMaskShadow && ci == 0u)
                        {
                            noteSubmittedWorldSlotLocal(
                                ls, draw.textureSlot, D3D12WorldTextureUseSample::Other);
                        }
                        const bool useShadowIb = !isAlphaMaskShadow && draw.shadowIndexCount >= 3u;
                        const U32 effIdxCnt = useShadowIb ? draw.shadowIndexCount : draw.indexCount;
                        const U32 effFirstIdx = useShadowIb ? draw.shadowFirstIndex : draw.firstIndex;
                        U32 instCount = 1u;
                        if (actualShadowArena == 1 && firedodo_d3d12_static_instancing::staticInstancingEnabled())
                        {
                            while (si + instCount < shadowIndexCount &&
                                   instCount < firedodo_d3d12_static_instancing::kMaxStaticInstanceRunCpu)
                            {
                                const U32 nxtDi = shadowIndexPtr[si + instCount];
                                if (nxtDi >= activeDrawsTotalCount) break;
                                const U32 nxtPkt = (sceneDrawViews.drawToPacketIdxPtr && nxtDi < sceneDrawViews.drawToPacketIdxCount)
                                    ? sceneDrawViews.drawToPacketIdxPtr[nxtDi]
                                    : 0xFFFFFFFFu;
                                const auto& nxtDraw = activeDrawsRef[nxtDi];
                                const int nxtArena = ((nxtDraw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                                    ? 2
                                    : (nxtDraw.useStaticArena ? 1 : 0);
                                if (nxtArena != 1) break;
                                ID3D12PipelineState* nxtPso = targetShadowPso;
                                if (!isAlphaMaskShadow && ng.opaqueBackCullActive &&
                                    nxtDraw.opaqueDoubleSidedOrMirrored && ng.bindlessShadowDoubleSidedPso)
                                {
                                    nxtPso = ng.bindlessShadowDoubleSidedPso;
                                }
                                if (nxtPso != drawShadowPso) break;
                                const bool nxtUseShIb = !isAlphaMaskShadow && nxtDraw.shadowIndexCount >= 3u;
                                const U32 nxtIdxCnt = nxtUseShIb ? nxtDraw.shadowIndexCount : nxtDraw.indexCount;
                                const U32 nxtFirstIdx = nxtUseShIb ? nxtDraw.shadowFirstIndex : nxtDraw.firstIndex;
                                if (!firedodo_d3d12_static_instancing::canExtendDirectStaticRun(
                                        pktIdx, instCount, effIdxCnt, effFirstIdx, draw.baseVertex,
                                        nxtPkt, nxtIdxCnt, nxtFirstIdx, nxtDraw.baseVertex))
                                {
                                    break;
                                }
                                if (isAlphaMaskShadow && ci == 0u)
                                {
                                    noteSubmittedWorldSlotLocal(
                                        ls, nxtDraw.textureSlot, D3D12WorldTextureUseSample::Other);
                                }
                                ++instCount;
                            }
                            if (instCount > 1u)
                            {
                                firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                                firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.shadowDirectMergedDraws.fetch_add(instCount - 1u, std::memory_order_relaxed);
                                si += static_cast<std::size_t>(instCount - 1u);
                            }
                        }
                        recList->DrawIndexedInstanced(
                            effIdxCnt,
                            instCount,
                            effFirstIdx,
                            draw.baseVertex,
                            0u);
                        ++ls.drawIndexedCount;
                        ls.shadowDrawCount += instCount;
                        if (countDynamicOverlay) ls.csmDynamicOverlayDraws += instCount;
                    }
                }
            }
            if (profileStaticCsmIndirect)
            {
                ls.csmDrawRecordMs += std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - csmRecordStart).count();
            }
            return;
        }
        ID3D12PipelineState* currentShadowPso = nullptr;
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        int boundShadowArenaMode = -1;
        bool hasLastShadowWorldMat = false;
        std::array<float, 16> lastShadowWorldMat{};
        U32 lastShadowTexSlot = 0xFFFFFFFFu;
        float lastShadowMaskAlpha = -1.0f;
        float lastShadowMaskCutoff = -1.0f;
        float lastShadowMaskFlags = -1.0f;
        for (int shadowPassKind = 0; shadowPassKind < 2; ++shadowPassKind)
        {
            const bool isAlphaMaskShadow = (shadowPassKind == 1);
            ID3D12PipelineState* targetShadowPso = isAlphaMaskShadow
                ? st.directPresentShadowAlphaMaskPso
                : st.directPresentShadowPso;
            if (!targetShadowPso) continue;

            for (int targetArenaMode = maxArenaMode; targetArenaMode >= minArenaMode; --targetArenaMode)
            {
                const bool wantStatic = (targetArenaMode == 1);
                const U32* const shadowIndexPtr = isAlphaMaskShadow
                    ? (wantStatic ? sceneDrawViews.staticMaskedShadowCascadePtr[ci] : sceneDrawViews.dynamicMaskedShadowCascadePtr[ci])
                    : (wantStatic ? sceneDrawViews.staticOpaqueShadowCascadePtr[ci] : sceneDrawViews.dynamicOpaqueShadowCascadePtr[ci]);
                const std::size_t shadowIndexCount = isAlphaMaskShadow
                    ? (wantStatic ? sceneDrawViews.staticMaskedShadowCascadeCount[ci] : sceneDrawViews.dynamicMaskedShadowCascadeCount[ci])
                    : (wantStatic ? sceneDrawViews.staticOpaqueShadowCascadeCount[ci] : sceneDrawViews.dynamicOpaqueShadowCascadeCount[ci]);
                if (!shadowIndexPtr || shadowIndexCount == 0u) continue;

                if (currentShadowPso != targetShadowPso)
                {
                    recList->SetPipelineState(targetShadowPso);
                    currentShadowPso = targetShadowPso;
                    ++ls.psoSwitchCount;
                }

                for (std::size_t si = 0u; si < shadowIndexCount; ++si)
                {
                    const U32 di = shadowIndexPtr[si];
                    if (di >= activeDrawsTotalCount) continue;
                    const auto& draw = activeDrawsRef[di];
                    const int actualShadowArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                        ? 2
                        : (draw.useStaticArena ? 1 : 0);
                    if (actualShadowArena == 2 && !gpuSkinnedBuffersReady) continue;
                    if (actualShadowArena == 1 && !staticBuffersReady) continue;
                    if (actualShadowArena == 0 && !dynamicBuffersReady) continue;
                    if (boundShadowArenaMode != actualShadowArena)
                    {
                        const D3D12_VERTEX_BUFFER_VIEW* shVbv = (actualShadowArena == 2)
                            ? &gpuSkinnedVbv
                            : (actualShadowArena == 1 ? &staticVbv : &dynamicVbv);
                        const D3D12_INDEX_BUFFER_VIEW* shIbv = (actualShadowArena == 2)
                            ? &gpuRiggedIbv
                            : (actualShadowArena == 1 ? &staticIbv : &dynamicIbv);
                        recList->IASetVertexBuffers(0u, 1u, shVbv);
                        recList->IASetIndexBuffer(shIbv);
                        boundShadowArenaMode = actualShadowArena;
                    }
                    const U32 boundShadowTexSlot = draw.textureSlot;

                    if (!hasLastShadowWorldMat ||
                        draw.worldMatrixCamRel[3] != lastShadowWorldMat[3] ||
                        draw.worldMatrixCamRel[7] != lastShadowWorldMat[7] ||
                        draw.worldMatrixCamRel[11] != lastShadowWorldMat[11] ||
                        std::memcmp(
                            draw.worldMatrixCamRel.data(),
                            lastShadowWorldMat.data(),
                            12u * sizeof(float)) != 0)
                    {
                        const auto shadowMvp =
                            multiplyViewProjByAffineWorld4x4(cascadeVp, draw.worldMatrixCamRel);
                        recList->SetGraphicsRoot32BitConstants(0u, 16u, shadowMvp.data(), 0u);
                        lastShadowWorldMat = draw.worldMatrixCamRel;
                        hasLastShadowWorldMat = true;
                    }
                    if (isAlphaMaskShadow)
                    {
                        if (boundShadowTexSlot != lastShadowTexSlot)
                        {
                            recList->SetGraphicsRootDescriptorTable(1u, srvGpuHandle(boundShadowTexSlot));
                            lastShadowTexSlot = boundShadowTexSlot;
                            ++ls.rootDescTableCalls;
                        }
                        else
                        {
                            ++ls.redundantDescTableSkipped;
                        }
                        const float curMaskAlpha = draw.baseColor[3];
                        const float curMaskCutoff = computeShadowMaskCutoff(draw);
                        if (curMaskAlpha != lastShadowMaskAlpha)
                        {
                            recList->SetGraphicsRoot32BitConstants(0u, 1u, &curMaskAlpha, 43u);
                            lastShadowMaskAlpha = curMaskAlpha;
                        }
                        if (curMaskCutoff != lastShadowMaskCutoff)
                        {
                            recList->SetGraphicsRoot32BitConstants(0u, 1u, &curMaskCutoff, 50u);
                            lastShadowMaskCutoff = curMaskCutoff;
                        }
                        if (pbrAuthoredMask)
                        {
                            const float flags = (draw.pipelineKind == 1u)
                                ? static_cast<float>(draw.materialFlags & kPbrAuthoredMask)
                                : 0.0f;
                            if (flags != lastShadowMaskFlags)
                            {
                                recList->SetGraphicsRoot32BitConstants(0u, 1u, &flags, 51u);
                                lastShadowMaskFlags = flags;
                            }
                        }
                        if (ci == 0u)
                        {
                            noteSubmittedWorldSlotLocal(
                                ls, boundShadowTexSlot, D3D12WorldTextureUseSample::Other);
                        }
                    }
                    const bool useShadowIb = !isAlphaMaskShadow && draw.shadowIndexCount >= 3u;
                    recList->DrawIndexedInstanced(
                        useShadowIb ? draw.shadowIndexCount : draw.indexCount,
                        1u,
                        useShadowIb ? draw.shadowFirstIndex : draw.firstIndex,
                        draw.baseVertex,
                        0u);
                    ++ls.drawIndexedCount;
                    ++ls.shadowDrawCount;
                    if (countDynamicOverlay) ++ls.csmDynamicOverlayDraws;
                }
            }
        }
    }

    void DirectNativePresentRecorder::recordSingleStaticShadowCascadeBakeOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        U32 ci,
        CsmCpuTrace::Task* tracedTask) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (!shadowsToRecord || !csmCanUseStaticShadowCache || ci >= kDirectNativeCsmStaticCacheCascadeCount)
        {
            return;
        }
        ScopedCsmCpuRecord csmRecord(csmCpuTrace, tracedTask, ls);
        D3D12ScopedPixEvent pixShadowBake(recList, L"Pass_ShadowCSM_StaticSlice");
        const bool hasStaticCasters =
            (csmCurOpaqueStaticCount[ci] > 0u || csmCurMaskedStaticCount[ci] > 0u);
        if (!bindlessActiveThisFrame && hasStaticCasters)
        {
            std::array<float, 4> shEmissive{};
            initSceneGraphicsCmdListState(recList, ls, false, shEmissive);
        }
        const U32 cacheDsvStride = sStaticShadowCache.dsvHeap
            ? st.directPresentDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV)
            : 0u;
        D3D12_CPU_DESCRIPTOR_HANDLE cacheDsv = sStaticShadowCache.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        cacheDsv.ptr += static_cast<SIZE_T>(ci) * cacheDsvStride;

        D3D12_RESOURCE_BARRIER sliceBar = {};
        sliceBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        sliceBar.Transition.pResource = sStaticShadowCache.directPresentStaticShadowCacheD3D12;
        sliceBar.Transition.Subresource = ci;
        sliceBar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        sliceBar.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        recList->ResourceBarrier(1u, &sliceBar);
        ++ls.resourceBarrierCalls;
        ++ls.resourceTransitionsCount;

        recList->ClearDepthStencilView(cacheDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
        bool boundBindlessLocal = false;
        if (hasStaticCasters)
        {
            const D3D12_VIEWPORT shadowVp = {
                0.0f, 0.0f,
                static_cast<float>(activeShadowDim),
                static_cast<float>(activeShadowDim),
                0.0f, 1.0f};
            const D3D12_RECT shadowScissor = {
                0, 0,
                static_cast<LONG>(activeShadowDim),
                static_cast<LONG>(activeShadowDim)};
            recList->OMSetRenderTargets(0u, nullptr, FALSE, &cacheDsv);
            recList->RSSetViewports(1u, &shadowVp);
            recList->RSSetScissorRects(1u, &shadowScissor);
            recordShadowDrawsForModesOnList(
                recList, ls, boundBindlessLocal, 1, 1, ci, kBindlessPassFlagStaticShadowCastersOnly, false);
        }

        sliceBar.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        sliceBar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        recList->ResourceBarrier(1u, &sliceBar);
        ++ls.resourceBarrierCalls;
        ++ls.resourceTransitionsCount;

        if (boundBindlessLocal && ng.bindlessPassCbUpload[slot])
        {
            recList->SetGraphicsRootConstantBufferView(
                2u, ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
        }
    }

    void DirectNativePresentRecorder::recordShadowPassAndClear(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        bool freshWorkerCmdList,
        bool splitStaticCsmAcrossWorkers,
        U32 assignedStaticMissCascade,
        CsmCpuTrace::Task* tracedTask) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
        if (freshWorkerCmdList && (!bindlessActiveThisFrame || (!shadowsToRecord && !projShadowsToRecord && !planarMirrorTargetsReadyThisFrame)))
        {
            std::array<float, 4> shEmissive{};
            initSceneGraphicsCmdListState(recList, ls, false, shEmissive);
        }
        bool boundBindlessOnList = false;
        if (shadowsToRecord)
        {
            ScopedCsmCpuRecord csmRecord(csmCpuTrace, tracedTask, ls);
            D3D12ScopedPixEvent pixShadowScope(recList, L"Pass_ShadowCSM");
            const U32 cacheDsvStride = sStaticShadowCache.dsvHeap
                ? st.directPresentDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV)
                : 0u;
            auto cacheDsvForCascade = [&](U32 ci) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                D3D12_CPU_DESCRIPTOR_HANDLE h = sStaticShadowCache.dsvHeap->GetCPUDescriptorHandleForHeapStart();
                h.ptr += static_cast<SIZE_T>(ci) * cacheDsvStride;
                return h;
            };

            D3D12_VIEWPORT shadowVp = {};
            shadowVp.TopLeftX = 0.0f;
            shadowVp.TopLeftY = 0.0f;
            shadowVp.Width = static_cast<float>(activeShadowDim);
            shadowVp.Height = static_cast<float>(activeShadowDim);
            shadowVp.MinDepth = 0.0f;
            shadowVp.MaxDepth = 1.0f;

            D3D12_RECT shadowScissor = {
                0, 0,
                static_cast<LONG>(activeShadowDim),
                static_cast<LONG>(activeShadowDim)};

            constexpr UINT64 kPassCbStrideGpu =
                static_cast<UINT64>((sizeof(FiredodoBindlessPassFrameCB) + 255u) & ~std::size_t{255u});

            auto emitShadowImpostorCasters = [&](U32 ci, bool countDynamicOverlay) noexcept {
                if (!bindlessActiveThisFrame ||
                    shadowImpostorBillboardCount == 0u ||
                    !ng.impostorBillboardShadowPso ||
                    ci == 0u)
                {
                    return;
                }
                if (!boundBindlessOnList)
                {
                    bindBindlessGraphicsSceneState(recList, 2u, false);
                    boundBindlessOnList = true;
                }
                recList->SetGraphicsRootConstantBufferView(
                    2u,
                    ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress() +
                        static_cast<UINT64>(1u + ci) * kPassCbStrideGpu);
                emitImpostorBillboardsOnList(
                    recList,
                    ls,
                    ng.impostorBillboardShadowPso,
                    2u,
                    mainImpostorBillboardCount,
                    shadowImpostorBillboardCount,
                    true);
                if (countDynamicOverlay) ++ls.csmDynamicOverlayDraws;
            };

            const bool hasShadowImpostorCasters =
                bindlessActiveThisFrame &&
                shadowImpostorBillboardCount > 0u &&
                ng.impostorBillboardShadowPso != nullptr;
            const bool hasDynamicShadowCasters =
                (sceneBuffersReady &&
                 (sceneDrawViews.dynamicOpaqueShadowCount > 0u || sceneDrawViews.dynamicMaskedShadowCount > 0u ||
                  csmGpuDigest.lateStaticCount > 0u ||
                  (gpuCsmIndirectActiveThisFrame && csmGpuDigest.dynamicOverlayCount() > 0u))) ||
                hasShadowImpostorCasters;

            if (csmCanUseStaticShadowCache)
            {
                if (splitStaticCsmAcrossWorkers)
                {
                    if (assignedStaticMissCascade < kDirectNativeCsmStaticCacheCascadeCount)
                    {
                        D3D12_RESOURCE_BARRIER sliceBar = {};
                        sliceBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        sliceBar.Transition.pResource = sStaticShadowCache.directPresentStaticShadowCacheD3D12;
                        sliceBar.Transition.Subresource = assignedStaticMissCascade;
                        sliceBar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                        sliceBar.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                        recList->ResourceBarrier(1u, &sliceBar);
                        ++ls.resourceBarrierCalls;
                        ++ls.resourceTransitionsCount;

                        const D3D12_CPU_DESCRIPTOR_HANDLE cacheDsv = cacheDsvForCascade(assignedStaticMissCascade);
                        recList->ClearDepthStencilView(cacheDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
                        if (csmCurOpaqueStaticCount[assignedStaticMissCascade] > 0u ||
                            csmCurMaskedStaticCount[assignedStaticMissCascade] > 0u)
                        {
                            recList->OMSetRenderTargets(0u, nullptr, FALSE, &cacheDsv);
                            recList->RSSetViewports(1u, &shadowVp);
                            recList->RSSetScissorRects(1u, &shadowScissor);
                            recordShadowDrawsForModesOnList(
                                recList,
                                ls,
                                boundBindlessOnList,
                                1,
                                1,
                                assignedStaticMissCascade,
                                kBindlessPassFlagStaticShadowCastersOnly,
                                false);
                        }

                        sliceBar.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                        sliceBar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                        recList->ResourceBarrier(1u, &sliceBar);
                        ++ls.resourceBarrierCalls;
                        ++ls.resourceTransitionsCount;
                    }
                }
                else if (csmNumCacheMissSlices > 0u)
                {
                    D3D12_RESOURCE_BARRIER cacheDwBars[kDirectNativeCsmStaticCacheCascadeCount] = {};
                    for (U32 bi = 0u; bi < csmNumCacheMissSlices; ++bi)
                    {
                        cacheDwBars[bi].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        cacheDwBars[bi].Transition.pResource =
                            sStaticShadowCache.directPresentStaticShadowCacheD3D12;
                        cacheDwBars[bi].Transition.Subresource = csmMissCascades[bi];
                        cacheDwBars[bi].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                        cacheDwBars[bi].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    }
                    recList->ResourceBarrier(csmNumCacheMissSlices, cacheDwBars);
                    ++ls.resourceBarrierCalls;
                    ls.resourceTransitionsCount += csmNumCacheMissSlices;

                    for (U32 bi = 0u; bi < csmNumCacheMissSlices; ++bi)
                    {
                        const U32 ci = csmMissCascades[bi];
                        const D3D12_CPU_DESCRIPTOR_HANDLE cacheDsv = cacheDsvForCascade(ci);
                        recList->ClearDepthStencilView(cacheDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
                        if (csmCurOpaqueStaticCount[ci] > 0u || csmCurMaskedStaticCount[ci] > 0u)
                        {
                            recList->OMSetRenderTargets(0u, nullptr, FALSE, &cacheDsv);
                            recList->RSSetViewports(1u, &shadowVp);
                            recList->RSSetScissorRects(1u, &shadowScissor);
                            recordShadowDrawsForModesOnList(
                                recList,
                                ls,
                                boundBindlessOnList,
                                1,
                                1,
                                ci,
                                kBindlessPassFlagStaticShadowCastersOnly,
                                false);
                        }
                    }

                    for (U32 bi = 0u; bi < csmNumCacheMissSlices; ++bi)
                    {
                        cacheDwBars[bi].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                        cacheDwBars[bi].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                    }
                    recList->ResourceBarrier(csmNumCacheMissSlices, cacheDwBars);
                    ++ls.resourceBarrierCalls;
                    ls.resourceTransitionsCount += csmNumCacheMissSlices;
                }

                if (csmSliceHitMask != 0u && submittedWorldTextures && sceneBuffersReady)
                {
                    for (std::size_t si = 0u; si < sceneDrawViews.staticMaskedShadowCount; ++si)
                    {
                        const U32 di = sceneDrawViews.staticMaskedShadowPtr[si];
                        if (di >= activeDrawsTotalCount) continue;
                        noteSubmittedWorldSlotLocal(
                            ls,
                            activeDrawsRef[di].textureSlot,
                            D3D12WorldTextureUseSample::Other);
                    }
                }

                if (csmDeferredInitClearMask != 0u)
                {
                    D3D12_RESOURCE_BARRIER initClearBars[kDirectNativeCsmStaticCacheCascadeCount] = {};
                    U32 initClearCount = 0u;
                    for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
                    {
                        if ((csmDeferredInitClearMask & static_cast<U8>(1u << ci)) == 0u) continue;
                        initClearBars[initClearCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        initClearBars[initClearCount].Transition.pResource = sStaticShadowCache.directPresentStaticShadowCacheD3D12;
                        initClearBars[initClearCount].Transition.Subresource = ci;
                        initClearBars[initClearCount].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                        initClearBars[initClearCount].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                        ++initClearCount;
                    }
                    if (initClearCount > 0u)
                    {
                        recList->ResourceBarrier(initClearCount, initClearBars);
                        ++ls.resourceBarrierCalls;
                        ls.resourceTransitionsCount += initClearCount;
                        for (U32 bi = 0u; bi < initClearCount; ++bi)
                        {
                            recList->ClearDepthStencilView(
                                cacheDsvForCascade(initClearBars[bi].Transition.Subresource),
                                D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
                            initClearBars[bi].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                            initClearBars[bi].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                        }
                        recList->ResourceBarrier(initClearCount, initClearBars);
                        ++ls.resourceBarrierCalls;
                        ls.resourceTransitionsCount += initClearCount;
                    }
                }

                // Transition dirty/dynamic CSM slices -> COPY_DEST and seed from static cache (skip static-only C2..C3 copies)
                D3D12_RESOURCE_BARRIER shBars[kDirectNativeCsmCascadeCount] = {};
                U32 shCopyCount = 0u;
                for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                {
                    if ((csmStaticCopyCascadeMask & static_cast<U8>(1u << ci)) == 0u) continue;
                    shBars[shCopyCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    shBars[shCopyCount].Transition.pResource = st.directPresentShadowDepthD3D12;
                    shBars[shCopyCount].Transition.Subresource = ci;
                    shBars[shCopyCount].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    shBars[shCopyCount].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                    ++shCopyCount;
                }
                if (shCopyCount > 0u)
                {
                    recList->ResourceBarrier(shCopyCount, shBars);
                    ++ls.resourceBarrierCalls;
                    ls.resourceTransitionsCount += shCopyCount;

                    for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                    {
                        if ((csmStaticCopyCascadeMask & static_cast<U8>(1u << ci)) == 0u) continue;
                        D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                        dstLoc.pResource = st.directPresentShadowDepthD3D12;
                        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                        dstLoc.SubresourceIndex = ci;

                        D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                        srcLoc.pResource = sStaticShadowCache.directPresentStaticShadowCacheD3D12;
                        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                        srcLoc.SubresourceIndex = ci;

                        recList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
                    }

                    const U8 activeDynMask = hasDynamicShadowCasters
                        ? (csmDynamicOverlayCascadeMask & csmStaticCopyCascadeMask)
                        : 0u;
                    U32 postCopyCount = 0u;
                    for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                    {
                        if ((csmStaticCopyCascadeMask & static_cast<U8>(1u << ci)) == 0u) continue;
                        shBars[postCopyCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        shBars[postCopyCount].Transition.pResource = st.directPresentShadowDepthD3D12;
                        shBars[postCopyCount].Transition.Subresource = ci;
                        shBars[postCopyCount].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                        shBars[postCopyCount].Transition.StateAfter =
                            ((activeDynMask & static_cast<U8>(1u << ci)) != 0u)
                                ? D3D12_RESOURCE_STATE_DEPTH_WRITE
                                : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                        ++postCopyCount;
                    }
                    if (postCopyCount > 0u)
                    {
                        recList->ResourceBarrier(postCopyCount, shBars);
                        ++ls.resourceBarrierCalls;
                        ls.resourceTransitionsCount += postCopyCount;
                    }

                    if (activeDynMask != 0u)
                    {
                        // Path tracing on Full: what moves is drawn only where a map is read in this frame, that is
                        // where the camera or the flat mirror sees. The stored maps under it are always whole, and
                        // the next frame starts from them again.
                        const bool onlyWhereRead = firedodoGetActiveDxrQualityTier() >= 3u;
                        const std::array<float, 16>* const mapReaders[2] = {
                            &rasterViewProj, &planarMirrorJitteredViewProj};
                        const std::size_t mapReaderCount = planarMirrorTargetsReadyThisFrame ? 2u : 1u;
                        for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                        {
                            if ((activeDynMask & static_cast<U8>(1u << ci)) == 0u) continue;
                            D3D12_RECT overlayScissor = shadowScissor;
                            if (onlyWhereRead)
                            {
                                auto part = firedodo_d3d12_shadow_view_part::partSeenBy(
                                    st.csmViewProj[ci], ci, activeShadowDim, mapReaders, mapReaderCount);
                                if (activePktSlot != nullptr)
                                {
                                    // The fog finds its place in the maps with the matrices that came with the
                                    // scene, and those are from an earlier frame.
                                    part.include(firedodo_d3d12_shadow_view_part::partSeenBy(
                                        activePktSlot->csmViewProj[ci], ci, activeShadowDim, mapReaders, 1u));
                                }
                                if (part.empty()) continue;
                                overlayScissor = {part.left, part.top, part.right, part.bottom};
                            }
                            const D3D12_CPU_DESCRIPTOR_HANDLE shDsv = shadowDsvForCascade(ci);
                            recList->OMSetRenderTargets(0u, nullptr, FALSE, &shDsv);
                            recList->RSSetViewports(1u, &shadowVp);
                            recList->RSSetScissorRects(1u, &overlayScissor);
                            // No caster filter here: the lists also hold the still casters that the
                            // stored map lacks, and nothing that is in it.
                            recordShadowDrawsForModesOnList(
                                recList,
                                ls,
                                boundBindlessOnList,
                                0,
                                0,
                                ci,
                                0u,
                                true);
                            emitShadowImpostorCasters(ci, true);
                        }

                        U32 dynDoneCount = 0u;
                        for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                        {
                            if ((activeDynMask & static_cast<U8>(1u << ci)) == 0u) continue;
                            shBars[dynDoneCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            shBars[dynDoneCount].Transition.pResource = st.directPresentShadowDepthD3D12;
                            shBars[dynDoneCount].Transition.Subresource = ci;
                            shBars[dynDoneCount].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                            shBars[dynDoneCount].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                            ++dynDoneCount;
                        }
                        if (dynDoneCount > 0u)
                        {
                            recList->ResourceBarrier(dynDoneCount, shBars);
                            ++ls.resourceBarrierCalls;
                            ls.resourceTransitionsCount += dynDoneCount;
                        }
                    }
                }
            }
            else
            {
                auto runAllCsmCascades = [&](ID3D12GraphicsCommandList* cl) noexcept {
                    for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                    {
                        const D3D12_CPU_DESCRIPTOR_HANDLE shDsv = shadowDsvForCascade(ci);
                        cl->ClearDepthStencilView(shDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
                        cl->OMSetRenderTargets(0u, nullptr, FALSE, &shDsv);
                        cl->RSSetViewports(1u, &shadowVp);
                        cl->RSSetScissorRects(1u, &shadowScissor);
                        recordShadowDrawsForModesOnList(
                            cl, ls, boundBindlessOnList, 0, 1, ci, 0u, false);
                        emitShadowImpostorCasters(ci, false);
                    }
                };
                if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
                {
                    using namespace firedodo_d3d12_render_graph;
                    static thread_local FiredodoRenderGraph sCsmAllRg{};
                    sCsmAllRg.reset();

                    RgResourceDesc shDesc{};
                    shDesc.name = "ShadowCsmDepthAll";
                    shDesc.resource = st.directPresentShadowDepthD3D12;
                    shDesc.initialAccess = RgResourceAccess::ShaderReadPS;
                    shDesc.finalAccess = RgResourceAccess::ShaderReadPS;
                    shDesc.isPersistentHistory = true;
                    shDesc.isAliasEligible = false;
                    const std::uint32_t rSh = sCsmAllRg.declareResource(shDesc);

                    const RgPassAccess dwAcc[1] = {{rSh, RgResourceAccess::DepthWrite}};
                    const RgPassAccess srvAcc[1] = {{rSh, RgResourceAccess::ShaderReadPS}};
                    auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                        (*static_cast<decltype(&runAllCsmCascades)>(raw))(cl);
                    };
                    const std::uint32_t pSh = sCsmAllRg.addPass(
                        "Main_ShadowCsmAllCascades", RgQueueKind::Direct, dwAcc, 1u, tramp, &runAllCsmCascades);
                    const std::uint32_t pFin = sCsmAllRg.addPass(
                        "Main_ShadowCsmAllCascadesFinalize", RgQueueKind::Direct, srvAcc, 1u, nullptr, nullptr);
                    sCsmAllRg.addDependency(pSh, pFin);
                    if (sCsmAllRg.compile(false))
                    {
                        sCsmAllRg.execute(
                            recList, false,
                            &ls.resourceBarrierCalls,
                            &ls.resourceTransitionsCount);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgShadowExec.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                    }
                }
                else
                {
                    D3D12_RESOURCE_BARRIER shadowBar = {};
                    shadowBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    shadowBar.Transition.pResource = st.directPresentShadowDepthD3D12;
                    shadowBar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    shadowBar.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    shadowBar.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    recList->ResourceBarrier(1u, &shadowBar);
                    ++ls.resourceBarrierCalls;
                    ++ls.resourceTransitionsCount;

                    runAllCsmCascades(recList);

                    shadowBar.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    shadowBar.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    recList->ResourceBarrier(1u, &shadowBar);
                    ++ls.resourceBarrierCalls;
                    ++ls.resourceTransitionsCount;
                }
            }
            if (boundBindlessOnList && ng.bindlessPassCbUpload[slot])
            {
                recList->SetGraphicsRootConstantBufferView(
                    2u, ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
            }
            ng.wave2bCsmCascadeCountLastFrame.store(
                kDirectNativeCsmCascadeCount, std::memory_order_relaxed);
            ++ls.shadowPassesRecorded;
        }
        else
        {
            ng.wave2bCsmCascadeCountLastFrame.store(0u, std::memory_order_relaxed);
        }

        if (projShadowsToRecord)
        {
            D3D12ScopedPixEvent pixProjShadowScope(recList, L"Pass_ProjectorShadows");
            constexpr D3D12_RESOURCE_STATES kProjSrvState =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            const D3D12_VIEWPORT projVp = {
                0.0f, 0.0f,
                static_cast<float>(kDirectNativeProjectorShadowMapDim),
                static_cast<float>(kDirectNativeProjectorShadowMapDim),
                0.0f, 1.0f};
            const D3D12_RECT projScissor = {
                0, 0,
                static_cast<LONG>(kDirectNativeProjectorShadowMapDim),
                static_cast<LONG>(kDirectNativeProjectorShadowMapDim)};
            const U32 projDsvStride =
                st.directPresentDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            constexpr UINT64 kPassCbStrideProj =
                static_cast<UINT64>((sizeof(FiredodoBindlessPassFrameCB) + 255u) & ~std::size_t{255u});

            if (bindlessActiveThisFrame)
            {
                if (!boundBindlessOnList)
                {
                    bindBindlessGraphicsSceneState(recList, 2u, false);
                    boundBindlessOnList = true;
                }
                const U32 projShFlags = makeBindlessPassModeFlags(2u);
                recList->SetGraphicsRoot32BitConstants(0u, 1u, &projShFlags, 2u);
            }

            auto emitProjectorShadowCasterRange = [&](
                U32 pi,
                int maxArenaMode,
                int minArenaMode,
                const std::array<ProjFrustumPlane, 6>& projPlanes) noexcept
            {
                const auto& sp = st.projectorShadowSphereCamRel[pi];
                if (bindlessActiveThisFrame)
                {
                    recList->SetGraphicsRootConstantBufferView(
                        2u,
                        ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress() +
                            static_cast<UINT64>(8u + pi) * kPassCbStrideProj);
                    ID3D12PipelineState* curProjPso = nullptr;
                    int curProjArena = -1;
                    for (int shadowPassKind = 0; shadowPassKind < 2; ++shadowPassKind)
                    {
                        const bool isAlphaMaskShadow = (shadowPassKind == 1);
                        ID3D12PipelineState* targetPso = isAlphaMaskShadow
                            ? ng.bindlessShadowAlphaMaskPso
                            : ng.bindlessShadowPso;
                        if (!targetPso) continue;
                        for (int targetArenaMode = maxArenaMode; targetArenaMode >= minArenaMode; --targetArenaMode)
                        {
                            const bool wantStatic = (targetArenaMode == 1);
                            const U32* const shadowIndexPtr = isAlphaMaskShadow
                                ? (wantStatic ? sceneDrawViews.staticMaskedShadowPtr : sceneDrawViews.dynamicMaskedShadowPtr)
                                : (wantStatic ? sceneDrawViews.staticOpaqueShadowPtr : sceneDrawViews.dynamicOpaqueShadowPtr);
                            const std::size_t shadowIndexCount = isAlphaMaskShadow
                                ? (wantStatic ? sceneDrawViews.staticMaskedShadowCount : sceneDrawViews.dynamicMaskedShadowCount)
                                : (wantStatic ? sceneDrawViews.staticOpaqueShadowCount : sceneDrawViews.dynamicOpaqueShadowCount);
                            if (!shadowIndexPtr || shadowIndexCount == 0u) continue;
                            if (curProjPso != targetPso)
                            {
                                recList->SetPipelineState(targetPso);
                                curProjPso = targetPso;
                                ++ls.psoSwitchCount;
                            }
                            for (std::size_t si = 0u; si < shadowIndexCount; ++si)
                            {
                                const U32 di = shadowIndexPtr[si];
                                if (di >= activeDrawsTotalCount) continue;
                                const auto& draw = activeDrawsRef[di];
                                if (!drawOverlapsProjectorFrustum(draw, sp, projPlanes)) continue;
                                const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                                    ? sceneDrawViews.drawToPacketIdxPtr[di]
                                    : 0xFFFFFFFFu;
                                if (pktIdx == 0xFFFFFFFFu) continue;
                                const int actualArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                                    ? 2
                                    : (draw.useStaticArena ? 1 : 0);
                                if (actualArena == 2 && !gpuSkinnedBuffersReady) continue;
                                if (actualArena == 1 && !staticBuffersReady) continue;
                                if (actualArena == 0 && !dynamicBuffersReady) continue;
                                ID3D12PipelineState* drawProjPso = targetPso;
                                if (!isAlphaMaskShadow && ng.opaqueBackCullActive &&
                                    (draw.opaqueDoubleSidedOrMirrored || actualArena == 2) &&
                                    ng.bindlessShadowDoubleSidedPso)
                                {
                                    drawProjPso = ng.bindlessShadowDoubleSidedPso;
                                }
                                if (curProjPso != drawProjPso)
                                {
                                    recList->SetPipelineState(drawProjPso);
                                    curProjPso = drawProjPso;
                                    ++ls.psoSwitchCount;
                                }
                                if (curProjArena != actualArena)
                                {
                                    recList->IASetVertexBuffers(
                                        0u, 1u,
                                        (actualArena == 2) ? &gpuSkinnedVbv : (actualArena == 1 ? &staticVbv : &dynamicVbv));
                                    recList->IASetIndexBuffer(
                                        (actualArena == 2) ? &gpuRiggedIbv : (actualArena == 1 ? &staticIbv : &dynamicIbv));
                                    curProjArena = actualArena;
                                }
                                recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                                const bool useShadowIb = !isAlphaMaskShadow && draw.shadowIndexCount >= 3u;
                                recList->DrawIndexedInstanced(
                                    useShadowIb ? draw.shadowIndexCount : draw.indexCount,
                                    1u,
                                    useShadowIb ? draw.shadowFirstIndex : draw.firstIndex,
                                    draw.baseVertex, 0u);
                                ++ls.drawIndexedCount;
                                ++ls.shadowDrawCount;
                            }
                        }
                    }
                }
                else
                {
                    ID3D12PipelineState* curProjPso = nullptr;
                    int curProjArena = -1;
                    U32 lastProjTexSlot = 0xFFFFFFFFu;
                    float lastProjAlpha = -1.0f;
                    float lastProjCutoff = -1.0f;
                    float lastProjFlags = -1.0f;
                    recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    for (int shadowPassKind = 0; shadowPassKind < 2; ++shadowPassKind)
                    {
                        const bool isAlphaMaskShadow = (shadowPassKind == 1);
                        ID3D12PipelineState* targetPso = isAlphaMaskShadow
                            ? st.directPresentShadowAlphaMaskPso
                            : st.directPresentShadowPso;
                        if (!targetPso) continue;
                        for (int targetArenaMode = maxArenaMode; targetArenaMode >= minArenaMode; --targetArenaMode)
                        {
                            const bool wantStatic = (targetArenaMode == 1);
                            const U32* const shadowIndexPtr = isAlphaMaskShadow
                                ? (wantStatic ? sceneDrawViews.staticMaskedShadowPtr : sceneDrawViews.dynamicMaskedShadowPtr)
                                : (wantStatic ? sceneDrawViews.staticOpaqueShadowPtr : sceneDrawViews.dynamicOpaqueShadowPtr);
                            const std::size_t shadowIndexCount = isAlphaMaskShadow
                                ? (wantStatic ? sceneDrawViews.staticMaskedShadowCount : sceneDrawViews.dynamicMaskedShadowCount)
                                : (wantStatic ? sceneDrawViews.staticOpaqueShadowCount : sceneDrawViews.dynamicOpaqueShadowCount);
                            if (!shadowIndexPtr || shadowIndexCount == 0u) continue;
                            if (curProjPso != targetPso)
                            {
                                recList->SetPipelineState(targetPso);
                                curProjPso = targetPso;
                                ++ls.psoSwitchCount;
                            }
                            for (std::size_t si = 0u; si < shadowIndexCount; ++si)
                            {
                                const U32 di = shadowIndexPtr[si];
                                if (di >= activeDrawsTotalCount) continue;
                                const auto& draw = activeDrawsRef[di];
                                if (!drawOverlapsProjectorFrustum(draw, sp, projPlanes)) continue;
                                const int actualArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                                    ? 2
                                    : (draw.useStaticArena ? 1 : 0);
                                if (actualArena == 2 && !gpuSkinnedBuffersReady) continue;
                                if (actualArena == 1 && !staticBuffersReady) continue;
                                if (actualArena == 0 && !dynamicBuffersReady) continue;
                                if (curProjArena != actualArena)
                                {
                                    recList->IASetVertexBuffers(
                                        0u, 1u,
                                        (actualArena == 2) ? &gpuSkinnedVbv : (actualArena == 1 ? &staticVbv : &dynamicVbv));
                                    recList->IASetIndexBuffer(
                                        (actualArena == 2) ? &gpuRiggedIbv : (actualArena == 1 ? &staticIbv : &dynamicIbv));
                                    curProjArena = actualArena;
                                }
                                const auto projMvp = multiplyViewProjByAffineWorld4x4(
                                    pktProjectorViewProjs[pi], draw.worldMatrixCamRel);
                                recList->SetGraphicsRoot32BitConstants(0u, 16u, projMvp.data(), 0u);
                                if (isAlphaMaskShadow)
                                {
                                    if (draw.textureSlot != lastProjTexSlot)
                                    {
                                        recList->SetGraphicsRootDescriptorTable(1u, srvGpuHandle(draw.textureSlot));
                                        lastProjTexSlot = draw.textureSlot;
                                        ++ls.rootDescTableCalls;
                                    }
                                    const float curMaskAlpha = draw.baseColor[3];
                                    const float curMaskCutoff = computeShadowMaskCutoff(draw);
                                    if (curMaskAlpha != lastProjAlpha)
                                    {
                                        recList->SetGraphicsRoot32BitConstants(0u, 1u, &curMaskAlpha, 43u);
                                        lastProjAlpha = curMaskAlpha;
                                    }
                                    if (curMaskCutoff != lastProjCutoff)
                                    {
                                        recList->SetGraphicsRoot32BitConstants(0u, 1u, &curMaskCutoff, 50u);
                                        lastProjCutoff = curMaskCutoff;
                                    }
                                    if (pbrAuthoredMaskSceneFlag)
                                    {
                                        const float flags = (draw.pipelineKind == 1u)
                                            ? static_cast<float>(draw.materialFlags & kPbrAuthoredMask)
                                            : 0.0f;
                                        if (flags != lastProjFlags)
                                        {
                                            recList->SetGraphicsRoot32BitConstants(0u, 1u, &flags, 51u);
                                            lastProjFlags = flags;
                                        }
                                    }
                                }
                                const bool useShadowIb = !isAlphaMaskShadow && draw.shadowIndexCount >= 3u;
                                recList->DrawIndexedInstanced(
                                    useShadowIb ? draw.shadowIndexCount : draw.indexCount,
                                    1u,
                                    useShadowIb ? draw.shadowFirstIndex : draw.firstIndex,
                                    draw.baseVertex, 0u);
                                ++ls.drawIndexedCount;
                                ++ls.shadowDrawCount;
                            }
                        }
                    }
                }
            };

            if (projCanUseStaticShadowCache && sStaticProjectorShadowCache.cacheDepthD3D12 != nullptr)
            {
                ID3D12Resource* const cacheTex = sStaticProjectorShadowCache.cacheDepthD3D12;
                std::array<D3D12_RESOURCE_STATES, kDirectNativeProjectorShadowSlotCount> projSubStates{};
                std::array<D3D12_RESOURCE_STATES, kDirectNativeProjectorShadowSlotCount> cacheSubStates{};
                projSubStates.fill(kProjSrvState);
                cacheSubStates.fill(D3D12_RESOURCE_STATE_COPY_SOURCE);

                auto transitionProjSub = [&](
                    ID3D12Resource* res,
                    U32 subIdx,
                    D3D12_RESOURCE_STATES& curState,
                    D3D12_RESOURCE_STATES dstState) noexcept
                {
                    if (!res || curState == dstState) return;
                    D3D12_RESOURCE_BARRIER bar = {};
                    bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    bar.Transition.pResource = res;
                    bar.Transition.Subresource = subIdx;
                    bar.Transition.StateBefore = curState;
                    bar.Transition.StateAfter = dstState;
                    recList->ResourceBarrier(1u, &bar);
                    curState = dstState;
                    ++ls.resourceBarrierCalls;
                    ++ls.resourceTransitionsCount;
                };

                for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
                {
                    D3D12_CPU_DESCRIPTOR_HANDLE projDsv =
                        ng.projectorShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
                    projDsv.ptr += static_cast<SIZE_T>(pi) * projDsvStride;
                    const auto projPlanes = buildProjectorFrustumPlanes(st.projectorShadowViewProj[pi]);

                    if (projSliceCacheHit[pi])
                    {
                        transitionProjSub(
                            ng.projectorShadowDepthD3D12, pi, projSubStates[pi], D3D12_RESOURCE_STATE_COPY_DEST);
                        transitionProjSub(
                            cacheTex, pi, cacheSubStates[pi], D3D12_RESOURCE_STATE_COPY_SOURCE);
                        D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                        dstLoc.pResource = ng.projectorShadowDepthD3D12;
                        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                        dstLoc.SubresourceIndex = pi;
                        D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                        srcLoc.pResource = cacheTex;
                        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                        srcLoc.SubresourceIndex = pi;
                        recList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);

                        if (sceneBuffersReady && projSliceHasDynamicCasters[pi])
                        {
                            transitionProjSub(
                                ng.projectorShadowDepthD3D12, pi, projSubStates[pi], D3D12_RESOURCE_STATE_DEPTH_WRITE);
                            recList->OMSetRenderTargets(0u, nullptr, FALSE, &projDsv);
                            recList->RSSetViewports(1u, &projVp);
                            recList->RSSetScissorRects(1u, &projScissor);
                            emitProjectorShadowCasterRange(pi, 0, 0, projPlanes);
                        }
                        transitionProjSub(ng.projectorShadowDepthD3D12, pi, projSubStates[pi], kProjSrvState);
                    }
                    else
                    {
                        transitionProjSub(
                            ng.projectorShadowDepthD3D12, pi, projSubStates[pi], D3D12_RESOURCE_STATE_DEPTH_WRITE);
                        recList->ClearDepthStencilView(projDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
                        recList->OMSetRenderTargets(0u, nullptr, FALSE, &projDsv);
                        recList->RSSetViewports(1u, &projVp);
                        recList->RSSetScissorRects(1u, &projScissor);
                        if (sceneBuffersReady)
                        {
                            emitProjectorShadowCasterRange(pi, 1, 1, projPlanes);
                            transitionProjSub(
                                ng.projectorShadowDepthD3D12, pi, projSubStates[pi], D3D12_RESOURCE_STATE_COPY_SOURCE);
                            transitionProjSub(
                                cacheTex, pi, cacheSubStates[pi], D3D12_RESOURCE_STATE_COPY_DEST);
                            D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                            dstLoc.pResource = cacheTex;
                            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                            dstLoc.SubresourceIndex = pi;
                            D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                            srcLoc.pResource = ng.projectorShadowDepthD3D12;
                            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                            srcLoc.SubresourceIndex = pi;
                            recList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
                            transitionProjSub(
                                cacheTex, pi, cacheSubStates[pi], D3D12_RESOURCE_STATE_COPY_SOURCE);

                            if (projSliceHasDynamicCasters[pi])
                            {
                                transitionProjSub(
                                    ng.projectorShadowDepthD3D12, pi, projSubStates[pi], D3D12_RESOURCE_STATE_DEPTH_WRITE);
                                recList->OMSetRenderTargets(0u, nullptr, FALSE, &projDsv);
                                recList->RSSetViewports(1u, &projVp);
                                recList->RSSetScissorRects(1u, &projScissor);
                                emitProjectorShadowCasterRange(pi, 0, 0, projPlanes);
                            }
                        }
                        transitionProjSub(ng.projectorShadowDepthD3D12, pi, projSubStates[pi], kProjSrvState);
                    }
                }

                for (U32 pi = 0u; pi < kDirectNativeProjectorShadowSlotCount; ++pi)
                {
                    transitionProjSub(ng.projectorShadowDepthD3D12, pi, projSubStates[pi], kProjSrvState);
                    transitionProjSub(cacheTex, pi, cacheSubStates[pi], D3D12_RESOURCE_STATE_COPY_SOURCE);
                }
                if (boundBindlessOnList && ng.bindlessPassCbUpload[slot])
                {
                    recList->SetGraphicsRootConstantBufferView(
                        2u, ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
                }
                ++ls.shadowPassesRecorded;
            }
            else
            {
                auto runAllProjectorShadows = [&](ID3D12GraphicsCommandList* cl) noexcept {
                    for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
                    {
                        D3D12_CPU_DESCRIPTOR_HANDLE projDsv =
                            ng.projectorShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
                        projDsv.ptr += static_cast<SIZE_T>(pi) * projDsvStride;
                        cl->ClearDepthStencilView(projDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
                        cl->OMSetRenderTargets(0u, nullptr, FALSE, &projDsv);
                        cl->RSSetViewports(1u, &projVp);
                        cl->RSSetScissorRects(1u, &projScissor);
                        if (sceneBuffersReady)
                        {
                            const auto projPlanes = buildProjectorFrustumPlanes(st.projectorShadowViewProj[pi]);
                            emitProjectorShadowCasterRange(pi, 1, 0, projPlanes);
                        }
                    }

                    if (boundBindlessOnList && ng.bindlessPassCbUpload[slot])
                    {
                        cl->SetGraphicsRootConstantBufferView(
                            2u, ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
                    }
                };
                if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
                {
                    using namespace firedodo_d3d12_render_graph;
                    static thread_local FiredodoRenderGraph sProjShRg{};
                    sProjShRg.reset();

                    RgResourceDesc projDesc{};
                    projDesc.name = "ProjectorShadowDepthAll";
                    projDesc.resource = ng.projectorShadowDepthD3D12;
                    projDesc.initialAccess = RgResourceAccess::ShaderReadAll;
                    projDesc.finalAccess = RgResourceAccess::ShaderReadAll;
                    projDesc.isPersistentHistory = true;
                    projDesc.isAliasEligible = false;
                    const std::uint32_t rProj = sProjShRg.declareResource(projDesc);

                    const RgPassAccess dwAcc[1] = {{rProj, RgResourceAccess::DepthWrite}};
                    const RgPassAccess srvAcc[1] = {{rProj, RgResourceAccess::ShaderReadAll}};
                    auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                        (*static_cast<decltype(&runAllProjectorShadows)>(raw))(cl);
                    };
                    const std::uint32_t pProj = sProjShRg.addPass(
                        "Main_ShadowProjectorsAll", RgQueueKind::Direct, dwAcc, 1u, tramp, &runAllProjectorShadows);
                    const std::uint32_t pFin = sProjShRg.addPass(
                        "Main_ShadowProjectorsAllFinalize", RgQueueKind::Direct, srvAcc, 1u, nullptr, nullptr);
                    sProjShRg.addDependency(pProj, pFin);
                    if (sProjShRg.compile(false))
                    {
                        sProjShRg.execute(
                            recList, false,
                            &ls.resourceBarrierCalls,
                            &ls.resourceTransitionsCount);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgShadowExec.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                    }
                }
                else
                {
                    D3D12_RESOURCE_BARRIER projBar = {};
                    projBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    projBar.Transition.pResource = ng.projectorShadowDepthD3D12;
                    projBar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    projBar.Transition.StateBefore = kProjSrvState;
                    projBar.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    recList->ResourceBarrier(1u, &projBar);
                    ++ls.resourceBarrierCalls;
                    ++ls.resourceTransitionsCount;

                    runAllProjectorShadows(recList);

                    projBar.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    projBar.Transition.StateAfter = kProjSrvState;
                    recList->ResourceBarrier(1u, &projBar);
                    ++ls.resourceBarrierCalls;
                    ++ls.resourceTransitionsCount;
                }
                ++ls.shadowPassesRecorded;
            }
        }

        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 15u);
            noteDirectNativeTimestampMask(st, slot, 1u << 15u);
        }

        // Wave B 3.6: Planar Hero Mirror Pass (renders reflected opaque + sky into half-res R16G16B16A16_FLOAT RT at 8217u)
        bool mirrorHasVisibleReceiver = true;
        float mirrorPortalNdc[4] = {-1.0f, 1.0f, -1.0f, 1.0f};
        if (planarMirrorTargetsReadyThisFrame)
        {
            bool portalHasVis = true;
            if (firedodoGetRenderFrameMirrorReceiverPortal(portalHasVis, mirrorPortalNdc))
            {
                mirrorHasVisibleReceiver = portalHasVis;
            }
        }
        // R80 (A11): Honor RenderHeroProbeUpdateRate by reusing the valid planar mirror target on skipped frames.
        static thread_local U64 sLastPlanarMirrorRenderFrame = 0u;
        static thread_local U32 sLastPlanarMirrorW = 0u;
        static thread_local U32 sLastPlanarMirrorH = 0u;
        static thread_local ID3D12Resource* sLastPlanarMirrorRes = nullptr;
        static thread_local std::array<float, 3> sLastPlanarMirrorCamSnap{};
        static thread_local bool sHasPlanarMirrorHistory = false;
        bool shouldRenderPlanarMirrorThisFrame = true;
        if (planarMirrorTargetsReadyThisFrame && mirrorHasVisibleReceiver &&
            ng.planarMirrorHdrD3D12 != nullptr && !gSnapshot && !gCubeSnapshot)
        {
            const U32 mirrorInterval = static_cast<U32>(
                std::clamp<S32>(pktSettings.renderHeroProbeUpdateRate, 1, 8));
            const bool mirrorTargetMatches =
                sHasPlanarMirrorHistory &&
                sLastPlanarMirrorRes == ng.planarMirrorHdrD3D12 &&
                sLastPlanarMirrorW == ng.planarMirrorWidth &&
                sLastPlanarMirrorH == ng.planarMirrorHeight;
            const float jx = pktCamOrigin[0] - sLastPlanarMirrorCamSnap[0];
            const float jy = pktCamOrigin[1] - sLastPlanarMirrorCamSnap[1];
            const float jz = pktCamOrigin[2] - sLastPlanarMirrorCamSnap[2];
            const float jumpSq = jx * jx + jy * jy + jz * jz;
            const bool camTeleport = !std::isfinite(jumpSq) || jumpSq > 9.0f;
            if (mirrorTargetMatches && !camTeleport && mirrorInterval > 1u &&
                (st.frameIndex >= sLastPlanarMirrorRenderFrame) &&
                ((st.frameIndex - sLastPlanarMirrorRenderFrame) < static_cast<U64>(mirrorInterval)))
            {
                shouldRenderPlanarMirrorThisFrame = false;
            }
        }
        if (planarMirrorTargetsReadyThisFrame &&
            mirrorHasVisibleReceiver &&
            shouldRenderPlanarMirrorThisFrame &&
            ng.planarMirrorHdrD3D12 != nullptr &&
            ng.planarMirrorDepthD3D12 != nullptr &&
            ng.planarMirrorRtvHeap != nullptr &&
            ng.planarMirrorDsvHeap != nullptr)
        {
            sLastPlanarMirrorRenderFrame = st.frameIndex;
            sLastPlanarMirrorW = ng.planarMirrorWidth;
            sLastPlanarMirrorH = ng.planarMirrorHeight;
            sLastPlanarMirrorRes = ng.planarMirrorHdrD3D12;
            sLastPlanarMirrorCamSnap = pktCamOrigin;
            sHasPlanarMirrorHistory = true;
            D3D12ScopedPixEvent pixMirrorScope(recList, L"Pass_PlanarHeroMirror");
            // R78 (C4): Never bind the main-view VRS shading-rate image to the offscreen planar mirror pass.
            applyNativeVrsOnList(recList, false);
            D3D12_RESOURCE_BARRIER mirToRt = {};
            mirToRt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            mirToRt.Transition.pResource = ng.planarMirrorHdrD3D12;
            mirToRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            mirToRt.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            mirToRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            recList->ResourceBarrier(1u, &mirToRt);
            ++ls.resourceBarrierCalls;
            ++ls.resourceTransitionsCount;

            const D3D12_CPU_DESCRIPTOR_HANDLE mirRtv =
                ng.planarMirrorRtvHeap->GetCPUDescriptorHandleForHeapStart();
            const D3D12_CPU_DESCRIPTOR_HANDLE mirDsv =
                ng.planarMirrorDsvHeap->GetCPUDescriptorHandleForHeapStart();
            recList->ClearRenderTargetView(mirRtv, kDirectPresentHdrWorldClear, 0u, nullptr);
            recList->ClearDepthStencilView(mirDsv, D3D12_CLEAR_FLAG_DEPTH, mainDepthClear, 0u, 0u, nullptr);

            const D3D12_VIEWPORT mirVp = {
                0.0f, 0.0f,
                static_cast<float>(ng.planarMirrorWidth),
                static_cast<float>(ng.planarMirrorHeight),
                0.0f, 1.0f};
            const LONG mirWLong = static_cast<LONG>(std::max<U32>(1u, ng.planarMirrorWidth));
            const LONG mirHLong = static_cast<LONG>(std::max<U32>(1u, ng.planarMirrorHeight));
            const LONG scLeft = std::clamp<LONG>(
                static_cast<LONG>(std::floor((mirrorPortalNdc[0] * 0.5f + 0.5f) * static_cast<float>(mirWLong))),
                0L,
                mirWLong - 1L);
            const LONG scRight = std::clamp<LONG>(
                static_cast<LONG>(std::ceil((mirrorPortalNdc[1] * 0.5f + 0.5f) * static_cast<float>(mirWLong))),
                scLeft + 1L,
                mirWLong);
            const LONG scTop = std::clamp<LONG>(
                static_cast<LONG>(std::floor((0.5f - mirrorPortalNdc[3] * 0.5f) * static_cast<float>(mirHLong))),
                0L,
                mirHLong - 1L);
            const LONG scBottom = std::clamp<LONG>(
                static_cast<LONG>(std::ceil((0.5f - mirrorPortalNdc[2] * 0.5f) * static_cast<float>(mirHLong))),
                scTop + 1L,
                mirHLong);
            const D3D12_RECT mirScissor = {scLeft, scTop, scRight, scBottom};
            recList->OMSetRenderTargets(1u, &mirRtv, FALSE, &mirDsv);
            recList->RSSetViewports(1u, &mirVp);
            recList->RSSetScissorRects(1u, &mirScissor);

            static thread_local bool sHasLastMirPassCam = false;
            static thread_local std::array<float, 3> sLastMirPassCam{};
            static thread_local U32 sMirPassMotionTail = 0u;
            bool mirPassCamMoving = false;
            if (!gSnapshot && !gCubeSnapshot && sHasLastMirPassCam)
            {
                const float mdx = pktCamOrigin[0] - sLastMirPassCam[0];
                const float mdy = pktCamOrigin[1] - sLastMirPassCam[1];
                const float mdz = pktCamOrigin[2] - sLastMirPassCam[2];
                const float mMoveSq = mdx * mdx + mdy * mdy + mdz * mdz;
                if (!std::isfinite(mMoveSq) || mMoveSq > 0.0025f)
                {
                    sMirPassMotionTail = 6u;
                    mirPassCamMoving = true;
                }
                else if (sMirPassMotionTail > 0u)
                {
                    --sMirPassMotionTail;
                    mirPassCamMoving = true;
                }
            }
            sLastMirPassCam = pktCamOrigin;
            sHasLastMirPassCam = true;
            const float mirOpaqueMaxDistSq = mirPassCamMoving ? (96.0f * 96.0f) : (128.0f * 128.0f);
            const float mirSmallPropDistSq = mirPassCamMoving ? (48.0f * 48.0f) : (64.0f * 64.0f);
            const float mirAlphaMaxDistSq = mirPassCamMoving ? (64.0f * 64.0f) : (96.0f * 96.0f);
            const float mirAlphaMaxPlaneDist = mirPassCamMoving ? 48.0f : 64.0f;

            constexpr UINT64 kPassCbStrideMir =
                static_cast<UINT64>((sizeof(FiredodoBindlessPassFrameCB) + 255u) & ~std::size_t{255u});
            const float mPlaneNx = std::isfinite(pktPlanarMirrorPlane[0]) ? pktPlanarMirrorPlane[0] : 0.0f;
            const float mPlaneNy = std::isfinite(pktPlanarMirrorPlane[1]) ? pktPlanarMirrorPlane[1] : 0.0f;
            const float mPlaneNz = std::isfinite(pktPlanarMirrorPlane[2]) ? pktPlanarMirrorPlane[2] : 1.0f;
            const float mPlaneDW = std::isfinite(pktPlanarMirrorPlane[3]) ? pktPlanarMirrorPlane[3] : 0.0f;
            const float mPlaneDCam =
                mPlaneDW +
                mPlaneNx * (std::isfinite(pktCamOrigin[0]) ? pktCamOrigin[0] : 0.0f) +
                mPlaneNy * (std::isfinite(pktCamOrigin[1]) ? pktCamOrigin[1] : 0.0f) +
                mPlaneNz * (std::isfinite(pktCamOrigin[2]) ? pktCamOrigin[2] : 0.0f);
            const bool checkMirPlaneFront =
                (mPlaneNx * mPlaneNx + mPlaneNy * mPlaneNy + mPlaneNz * mPlaneNz) > 0.25f;
            const float mAbsNx = std::fabs(mPlaneNx);
            const float mAbsNy = std::fabs(mPlaneNy);
            const float mAbsNz = std::fabs(mPlaneNz);
            const auto& mirVpMat = planarMirrorJitteredViewProj;
            const float mirWRowNormSq =
                mirVpMat[12] * mirVpMat[12] + mirVpMat[13] * mirVpMat[13] + mirVpMat[14] * mirVpMat[14];
            const bool checkMirFrustum = (mirWRowNormSq > 0.25f && mirWRowNormSq < 4.0f);
            const float mirMinX = mirrorPortalNdc[0];
            const float mirMaxX = mirrorPortalNdc[1];
            const float mirMinY = mirrorPortalNdc[2];
            const float mirMaxY = mirrorPortalNdc[3];
            const float mirFrAbsW[3] = {
                std::fabs(mirVpMat[12]), std::fabs(mirVpMat[13]), std::fabs(mirVpMat[14])};
            const float mirFrAbsLeft[3] = {
                std::fabs(mirVpMat[0] - mirMinX * mirVpMat[12]),
                std::fabs(mirVpMat[1] - mirMinX * mirVpMat[13]),
                std::fabs(mirVpMat[2] - mirMinX * mirVpMat[14])};
            const float mirFrAbsRight[3] = {
                std::fabs(mirMaxX * mirVpMat[12] - mirVpMat[0]),
                std::fabs(mirMaxX * mirVpMat[13] - mirVpMat[1]),
                std::fabs(mirMaxX * mirVpMat[14] - mirVpMat[2])};
            const float mirFrAbsBottom[3] = {
                std::fabs(mirVpMat[4] - mirMinY * mirVpMat[12]),
                std::fabs(mirVpMat[5] - mirMinY * mirVpMat[13]),
                std::fabs(mirVpMat[6] - mirMinY * mirVpMat[14])};
            const float mirFrAbsTop[3] = {
                std::fabs(mirMaxY * mirVpMat[12] - mirVpMat[4]),
                std::fabs(mirMaxY * mirVpMat[13] - mirVpMat[5]),
                std::fabs(mirMaxY * mirVpMat[14] - mirVpMat[6])};
            auto overlapsMirFrustum = [&](float cx, float cy, float cz, float ex, float ey, float ez) noexcept -> bool {
                if (!checkMirFrustum) return true;
                const float mhx = ex + 2.0f;
                const float mhy = ey + 2.0f;
                const float mhz = ez + 2.0f;
                const float mClipW = mirVpMat[12] * cx + mirVpMat[13] * cy + mirVpMat[14] * cz + mirVpMat[15];
                if (mClipW + mirFrAbsW[0] * mhx + mirFrAbsW[1] * mhy + mirFrAbsW[2] * mhz < 0.0f) return false;
                const float mClipX = mirVpMat[0] * cx + mirVpMat[1] * cy + mirVpMat[2] * cz + mirVpMat[3];
                if ((mClipX - mirMinX * mClipW) + mirFrAbsLeft[0] * mhx + mirFrAbsLeft[1] * mhy + mirFrAbsLeft[2] * mhz < 0.0f ||
                    (mirMaxX * mClipW - mClipX) + mirFrAbsRight[0] * mhx + mirFrAbsRight[1] * mhy + mirFrAbsRight[2] * mhz < 0.0f)
                {
                    return false;
                }
                const float mClipY = mirVpMat[4] * cx + mirVpMat[5] * cy + mirVpMat[6] * cz + mirVpMat[7];
                if ((mClipY - mirMinY * mClipW) + mirFrAbsBottom[0] * mhx + mirFrAbsBottom[1] * mhy + mirFrAbsBottom[2] * mhz < 0.0f ||
                    (mirMaxY * mClipW - mClipY) + mirFrAbsTop[0] * mhx + mirFrAbsTop[1] * mhy + mirFrAbsTop[2] * mhz < 0.0f)
                {
                    return false;
                }
                return true;
            };
            // Bound remote rigged avatar cost in planar mirror pass while keeping mirror-only
            // mouselook self head/hair/lashes exempt so they are never starved out.
            constexpr U32 kMaxMirrorRiggedAvatars = 16u;
            constexpr U32 kMaxMirrorRiggedDraws = 1024u;
            U32 mirrorRiggedAvatarIds[kMaxMirrorRiggedAvatars] = {};
            U32 mirrorRiggedAvatarCount = 0u;
            U32 mirrorRiggedDrawCount = 0u;
            auto allowMirrorRiggedDraw = [&](const D3D12NativeMeshDrawItem& d, bool exemptSelfCap) noexcept -> bool {
                const bool isRigged = ((d.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u) ||
                    (d.riggedAvatarId != 0u) || ((d.materialFlags & 128u) != 0u);
                // Simplified proxy avatars are 1-draw cheap meshes; let them bypass the 16-avatar full-3D cap.
                if (!isRigged || exemptSelfCap || d.isProxyPerVertexMaterial) return true;
                if (mirrorRiggedDrawCount >= kMaxMirrorRiggedDraws) return false;
                if (d.riggedAvatarId != 0u)
                {
                    bool seen = false;
                    for (U32 ai = 0u; ai < mirrorRiggedAvatarCount; ++ai)
                    {
                        if (mirrorRiggedAvatarIds[ai] == d.riggedAvatarId) { seen = true; break; }
                    }
                    if (!seen)
                    {
                        if (mirrorRiggedAvatarCount >= kMaxMirrorRiggedAvatars) return false;
                        mirrorRiggedAvatarIds[mirrorRiggedAvatarCount++] = d.riggedAvatarId;
                    }
                }
                ++mirrorRiggedDrawCount;
                return true;
            };
            if (sceneBuffersReady && bindlessActiveThisFrame &&
                ng.bindlessLitMeshFallbackPso != nullptr &&
                ((sceneDrawViews.sortedOpaquePtr != nullptr && sceneDrawViews.sortedOpaqueCount > 0u) ||
                 (sceneDrawViews.mirrorOnlyOpaquePtr != nullptr && sceneDrawViews.mirrorOnlyOpaqueCount > 0u)))
            {
                bindBindlessGraphicsSceneState(recList, 0u, false);
                boundBindlessOnList = true;
                recList->OMSetRenderTargets(1u, &mirRtv, FALSE, &mirDsv);
                recList->RSSetViewports(1u, &mirVp);
                recList->RSSetScissorRects(1u, &mirScissor);
                recList->SetGraphicsRootConstantBufferView(
                    2u,
                    ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress() + 5u * kPassCbStrideMir);
                const U32 mirPassModeFlags =
                    makeBindlessPassModeFlags(0u) | kBindlessPassFlagPlanarMirrorClip |
                    (pktSettings.renderSkinPlanarMirrorParity ? kBindlessPassFlagPlanarMirrorSkinParity : 0u);
                recList->SetGraphicsRoot32BitConstants(0u, 1u, &mirPassModeFlags, 2u);

                ID3D12PipelineState* curMirPso = nullptr;
                int curMirArena = -1;
                auto emitPlanarMirrorOpaqueSlice = [&](const OpaqueSortEntry* slicePtr, std::size_t sliceCount, bool testFrustum, bool exemptSelfCap) noexcept {
                    if (!slicePtr) return;
                    for (std::size_t oi = 0u; oi < sliceCount; ++oi)
                    {
                        const auto& entry = slicePtr[oi];
                        if (entry.di >= activeDrawsTotalCount) continue;
                        const auto& draw = activeDrawsRef[entry.di];
                        if (draw.isPlanarMirrorReceiver) continue;
                        float mcx = entry.cx;
                        float mcy = entry.cy;
                        float mcz = entry.cz;
                        if (!draw.isTerrain && !draw.useStaticArena && !draw.hasLocalCenter)
                        {
                            if (draw.hasRiggedSortAnchor)
                            {
                                mcx = draw.riggedSortAnchorCamRel[0];
                                mcy = draw.riggedSortAnchorCamRel[1];
                                mcz = draw.riggedSortAnchorCamRel[2];
                            }
                            else
                            {
                                mcx = draw.worldMatrixCamRel[3];
                                mcy = draw.worldMatrixCamRel[7];
                                mcz = draw.worldMatrixCamRel[11];
                            }
                        }
                        const float distSq = mcx * mcx + mcy * mcy + mcz * mcz;
                        if (!draw.isTerrain && distSq > mirOpaqueMaxDistSq) continue;
                        if (!draw.isTerrain)
                        {
                            const float ex = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[0]) : 1.5f;
                            const float ey = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[1]) : 1.5f;
                            const float ez = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[2]) : 1.5f;
                            if (draw.hasLocalCenter && distSq > mirSmallPropDistSq && std::max({ex, ey, ez}) < 0.35f) continue;
                            if (checkMirPlaneFront)
                            {
                                const float pDist = mPlaneNx * mcx + mPlaneNy * mcy + mPlaneNz * mcz + mPlaneDCam;
                                const float pExt = mAbsNx * ex + mAbsNy * ey + mAbsNz * ez;
                                if (pDist + pExt <= 0.02f) continue;
                            }
                            if (testFrustum && !overlapsMirFrustum(mcx, mcy, mcz, ex, ey, ez)) continue;
                        }
                        if (!allowMirrorRiggedDraw(draw, exemptSelfCap)) continue;
                        const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && entry.di < sceneDrawViews.drawToPacketIdxCount)
                            ? sceneDrawViews.drawToPacketIdxPtr[entry.di]
                            : 0xFFFFFFFFu;
                        if (pktIdx == 0xFFFFFFFFu) continue;

                        ID3D12PipelineState* wantPso = (entry.pipelineKind == 1u)
                            ? (ng.bindlessPlanarMirrorAlphaMaskPso ? ng.bindlessPlanarMirrorAlphaMaskPso : ng.bindlessAlphaMaskDepthWritePso)
                            : (ng.bindlessPlanarMirrorOpaquePso ? ng.bindlessPlanarMirrorOpaquePso : ng.bindlessLitMeshFallbackPso);
                        if (!wantPso) continue;

                        const int wantArena = static_cast<int>(entry.arenaMode);
                        if (wantArena == 2 && !gpuSkinnedBuffersReady) continue;
                        if (wantArena == 1 && !staticBuffersReady) continue;
                        if (wantArena == 0 && !dynamicBuffersReady) continue;

                        if (curMirPso != wantPso)
                        {
                            recList->SetPipelineState(wantPso);
                            curMirPso = wantPso;
                            ++ls.psoSwitchCount;
                        }
                        if (curMirArena != wantArena)
                        {
                            const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 2)
                                ? &gpuSkinnedVbv
                                : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                            const D3D12_INDEX_BUFFER_VIEW* ibv = (wantArena == 2)
                                ? &gpuRiggedIbv
                                : (wantArena == 1 ? &staticIbv : &dynamicIbv);
                            recList->IASetVertexBuffers(0u, 1u, vbv);
                            recList->IASetIndexBuffer(ibv);
                            curMirArena = wantArena;
                        }
                        recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                        recList->DrawIndexedInstanced(
                            draw.indexCount, 1u, draw.firstIndex, draw.baseVertex, 0u);
                        ++ls.drawIndexedCount;
                    }
                };
                emitPlanarMirrorOpaqueSlice(sceneDrawViews.mirrorOnlyOpaquePtr, sceneDrawViews.mirrorOnlyOpaqueCount, false, true);
                emitPlanarMirrorOpaqueSlice(sceneDrawViews.sortedOpaquePtr, sceneDrawViews.sortedOpaqueCount, true, false);
                const U32 clearPassModeFlags = makeBindlessPassModeFlags(0u);
                recList->SetGraphicsRoot32BitConstants(0u, 1u, &clearPassModeFlags, 2u);
                recList->SetGraphicsRootConstantBufferView(
                    2u, ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
            }

            // Render reflected procedural/EEP sky into untouched depth pixels of Planar Mirror RT
            if (bindlessActiveThisFrame && ng.bindlessSkyPso && ng.bindlessPassCbUpload[slot])
            {
                if (!boundBindlessOnList)
                {
                    bindBindlessGraphicsSceneState(recList, 0u, false);
                    boundBindlessOnList = true;
                    recList->OMSetRenderTargets(1u, &mirRtv, FALSE, &mirDsv);
                    recList->RSSetViewports(1u, &mirVp);
                    recList->RSSetScissorRects(1u, &mirScissor);
                }
                recList->SetPipelineState(ng.bindlessSkyPso);
                ++ls.psoSwitchCount;
                recList->IASetVertexBuffers(0u, 1u, nullptr);
                recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                recList->SetGraphicsRootConstantBufferView(
                    2u,
                    ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress() + 7u * kPassCbStrideMir);
                recList->DrawInstanced(3u, 1u, 0u, 0u);
                ++ls.drawInstancedCount;
                recList->SetGraphicsRootConstantBufferView(
                    2u,
                    ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
            }
            else if (st.directPresentSkyPso)
            {
                std::array<float, 4> mirEmissive{};
                initSceneGraphicsCmdListState(recList, ls, false, mirEmissive);
                boundBindlessOnList = false;
                recList->OMSetRenderTargets(1u, &mirRtv, FALSE, &mirDsv);
                recList->RSSetViewports(1u, &mirVp);
                recList->RSSetScissorRects(1u, &mirScissor);
                const float mirSunCamConsts[8] = {
                    pktSunDir[0], pktSunDir[1], pktSunDir[2], 1.25f,
                    pktCamOrigin[0], pktCamOrigin[1], pktCamOrigin[2], timeSec};
                recList->SetGraphicsRoot32BitConstants(0u, 8u, mirSunCamConsts, 32u);
                std::array<float, 16> mirInvVp = pktInvViewProjMatrix;
                {
                    const float mnx = std::isfinite(pktPlanarMirrorPlane[0]) ? pktPlanarMirrorPlane[0] : 0.0f;
                    const float mny = std::isfinite(pktPlanarMirrorPlane[1]) ? pktPlanarMirrorPlane[1] : 0.0f;
                    const float mnz = std::isfinite(pktPlanarMirrorPlane[2]) ? pktPlanarMirrorPlane[2] : 0.0f;
                    const float mnSq = mnx * mnx + mny * mny + mnz * mnz;
                    if (mnSq > 0.25f)
                    {
                        const float invMn = 1.0f / std::sqrt(mnSq);
                        const float ux = mnx * invMn;
                        const float uy = mny * invMn;
                        const float uz = mnz * invMn;
                        const std::array<float, 16> reflRotOnly = {
                            1.0f - 2.0f * ux * ux, -2.0f * ux * uy,       -2.0f * ux * uz,       0.0f,
                            -2.0f * uy * ux,       1.0f - 2.0f * uy * uy, -2.0f * uy * uz,       0.0f,
                            -2.0f * uz * ux,       -2.0f * uz * uy,       1.0f - 2.0f * uz * uz, 0.0f,
                            0.0f,                  0.0f,                  0.0f,                  1.0f};
                        mirInvVp = multiplyMatrix4x4RowMajor(reflRotOnly, pktInvViewProjMatrix);
                    }
                    else
                    {
                        (void)invertMatrix4x4RowMajor(planarMirrorJitteredViewProj, mirInvVp);
                    }
                }
                recList->SetPipelineState(st.directPresentSkyPso);
                ++ls.psoSwitchCount;
                recList->SetGraphicsRoot32BitConstants(0u, 16u, mirInvVp.data(), 0u);
                recList->DrawInstanced(3u, 1u, 0u, 0u);
                ++ls.drawInstancedCount;
            }

            // Render reflected water draws into the planar mirror RT (using sky+fog+glint water shading,
            // skipping main-view screen-space refraction via kBindlessPassFlagPlanarMirrorClip).
            if (sceneBuffersReady && bindlessActiveThisFrame &&
                ng.bindlessWaterPso != nullptr &&
                ng.bindlessPassCbUpload[slot] != nullptr &&
                sceneDrawViews.waterDrawIndicesPtr != nullptr &&
                sceneDrawViews.waterDrawIndicesCount > 0u)
            {
                if (!boundBindlessOnList)
                {
                    bindBindlessGraphicsSceneState(recList, 0u, false);
                    boundBindlessOnList = true;
                    recList->OMSetRenderTargets(1u, &mirRtv, FALSE, &mirDsv);
                    recList->RSSetViewports(1u, &mirVp);
                    recList->RSSetScissorRects(1u, &mirScissor);
                }
                recList->SetPipelineState(ng.bindlessWaterPso);
                ++ls.psoSwitchCount;
                recList->SetGraphicsRootConstantBufferView(
                    2u,
                    ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress() + 5u * kPassCbStrideMir);
                const U32 mirWaterPassModeFlags =
                    makeBindlessPassModeFlags(3u) | kBindlessPassFlagPlanarMirrorClip;
                recList->SetGraphicsRoot32BitConstants(0u, 1u, &mirWaterPassModeFlags, 2u);
                int curMirWaterArena = -1;
                for (std::size_t wi = 0u; wi < sceneDrawViews.waterDrawIndicesCount; ++wi)
                {
                    const U32 di = sceneDrawViews.waterDrawIndicesPtr[wi];
                    if (di >= activeDrawsTotalCount) continue;
                    const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                        ? sceneDrawViews.drawToPacketIdxPtr[di]
                        : 0xFFFFFFFFu;
                    if (pktIdx == 0xFFFFFFFFu) continue;
                    const auto& draw = activeDrawsRef[di];
                    const int wantArena = draw.useStaticArena ? 1 : 0;
                    if (wantArena == 1 && !staticBuffersReady) continue;
                    if (wantArena == 0 && !dynamicBuffersReady) continue;
                    if (curMirWaterArena != wantArena)
                    {
                        recList->IASetVertexBuffers(0u, 1u, wantArena == 1 ? &staticVbv : &dynamicVbv);
                        recList->IASetIndexBuffer(wantArena == 1 ? &staticIbv : &dynamicIbv);
                        curMirWaterArena = wantArena;
                    }
                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                    recList->DrawIndexedInstanced(draw.indexCount, 1u, draw.firstIndex, draw.baseVertex, 0u);
                    ++ls.drawIndexedCount;
                }
                const U32 clearWaterPassFlags = makeBindlessPassModeFlags(0u);
                recList->SetGraphicsRoot32BitConstants(0u, 1u, &clearWaterPassFlags, 2u);
                recList->SetGraphicsRootConstantBufferView(
                    2u, ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
            }

            // Render non-receiver sorted alpha draws (including mirror-only mouselook self hair/lashes) within 32m in front of the mirror clip plane after sky/opaque
            if (sceneBuffersReady && bindlessActiveThisFrame &&
                ng.bindlessAlphaPso != nullptr &&
                ng.bindlessPassCbUpload[slot] != nullptr &&
                ((sceneDrawViews.sortedAlphaPtr != nullptr && sceneDrawViews.sortedAlphaCount > 0u) ||
                 (sceneDrawViews.mirrorOnlyAlphaPtr != nullptr && sceneDrawViews.mirrorOnlyAlphaCount > 0u)))
            {
                struct MirrorAlphaEmitItem
                {
                    float reflCamDistSq = 0.0f;
                    U32 riggedAvatarId = 0u;
                    U32 riggedSubmeshOrder = 0u;
                    U32 drawId = 0u;
                    U32 di = 0u;
                    U32 pktIdx = 0u;
                };
                static thread_local std::vector<MirrorAlphaEmitItem> sMirAlphaEmitItems;
                sMirAlphaEmitItems.clear();
                const float mirCamX = checkMirPlaneFront ? (-2.0f * mPlaneDCam * mPlaneNx) : 0.0f;
                const float mirCamY = checkMirPlaneFront ? (-2.0f * mPlaneDCam * mPlaneNy) : 0.0f;
                const float mirCamZ = checkMirPlaneFront ? (-2.0f * mPlaneDCam * mPlaneNz) : 0.0f;
                auto collectMirrorAlphaSlice = [&](const AlphaSortEntry* slicePtr, std::size_t sliceCount, bool testFrustum, bool exemptSelfCap) noexcept {
                    if (!slicePtr) return;
                    for (std::size_t ai = 0u; ai < sliceCount; ++ai)
                    {
                        const auto& entry = slicePtr[ai];
                        if (entry.di >= activeDrawsTotalCount) continue;
                        const auto& draw = activeDrawsRef[entry.di];
                        if (draw.isPlanarMirrorReceiver ||
                            (draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u ||
                            draw.isTerrain ||
                            draw.isWater)
                        {
                            continue;
                        }
                        float mcx = draw.worldMatrixCamRel[3];
                        float mcy = draw.worldMatrixCamRel[7];
                        float mcz = draw.worldMatrixCamRel[11];
                        if (draw.hasRiggedSortAnchor)
                        {
                            mcx = draw.riggedSortAnchorCamRel[0];
                            mcy = draw.riggedSortAnchorCamRel[1];
                            mcz = draw.riggedSortAnchorCamRel[2];
                        }
                        else if (draw.hasLocalCenter)
                        {
                            mcx += draw.worldMatrixCamRel[0] * draw.localCenter[0] +
                                   draw.worldMatrixCamRel[1] * draw.localCenter[1] +
                                   draw.worldMatrixCamRel[2] * draw.localCenter[2];
                            mcy += draw.worldMatrixCamRel[4] * draw.localCenter[0] +
                                   draw.worldMatrixCamRel[5] * draw.localCenter[1] +
                                   draw.worldMatrixCamRel[6] * draw.localCenter[2];
                            mcz += draw.worldMatrixCamRel[8] * draw.localCenter[0] +
                                   draw.worldMatrixCamRel[9] * draw.localCenter[1] +
                                   draw.worldMatrixCamRel[10] * draw.localCenter[2];
                        }
                        const float distSq = mcx * mcx + mcy * mcy + mcz * mcz;
                        if (distSq > mirAlphaMaxDistSq) continue;
                        const float ex = (draw.hasLocalCenter && std::isfinite(draw.worldHalfExtents[0]))
                            ? std::max(0.0f, draw.worldHalfExtents[0])
                            : 1.0f;
                        const float ey = (draw.hasLocalCenter && std::isfinite(draw.worldHalfExtents[1]))
                            ? std::max(0.0f, draw.worldHalfExtents[1])
                            : 1.0f;
                        const float ez = (draw.hasLocalCenter && std::isfinite(draw.worldHalfExtents[2]))
                            ? std::max(0.0f, draw.worldHalfExtents[2])
                            : 1.0f;
                        if (checkMirPlaneFront)
                        {
                            const float pDist = mPlaneNx * mcx + mPlaneNy * mcy + mPlaneNz * mcz + mPlaneDCam;
                            const float pExt = mAbsNx * ex + mAbsNy * ey + mAbsNz * ez;
                            if (pDist + pExt <= 0.02f || (pDist - pExt) > mirAlphaMaxPlaneDist) continue;
                        }
                        else if (distSq > (mirAlphaMaxPlaneDist * mirAlphaMaxPlaneDist))
                        {
                            continue;
                        }
                        if (testFrustum && !overlapsMirFrustum(mcx, mcy, mcz, ex, ey, ez)) continue;
                        if (!allowMirrorRiggedDraw(draw, exemptSelfCap)) continue;
                        const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && entry.di < sceneDrawViews.drawToPacketIdxCount)
                            ? sceneDrawViews.drawToPacketIdxPtr[entry.di]
                            : 0xFFFFFFFFu;
                        if (pktIdx == 0xFFFFFFFFu) continue;
                        const float rdx = mcx - mirCamX;
                        const float rdy = mcy - mirCamY;
                        const float rdz = mcz - mirCamZ;
                        const float rDistSq = rdx * rdx + rdy * rdy + rdz * rdz;
                        sMirAlphaEmitItems.push_back(MirrorAlphaEmitItem{
                            std::isfinite(rDistSq) ? rDistSq : distSq,
                            draw.riggedAvatarId,
                            draw.riggedSubmeshOrder,
                            draw.drawId,
                            entry.di,
                            pktIdx});
                    }
                };
                collectMirrorAlphaSlice(sceneDrawViews.mirrorOnlyAlphaPtr, sceneDrawViews.mirrorOnlyAlphaCount, false, true);
                collectMirrorAlphaSlice(sceneDrawViews.sortedAlphaPtr, sceneDrawViews.sortedAlphaCount, true, false);
                if (!sMirAlphaEmitItems.empty())
                {
                    if (sMirAlphaEmitItems.size() > 1u)
                    {
                        std::sort(
                            sMirAlphaEmitItems.begin(),
                            sMirAlphaEmitItems.end(),
                            [](const MirrorAlphaEmitItem& a, const MirrorAlphaEmitItem& b) noexcept {
                                if (a.reflCamDistSq != b.reflCamDistSq) return a.reflCamDistSq > b.reflCamDistSq;
                                if (a.riggedAvatarId != b.riggedAvatarId) return a.riggedAvatarId < b.riggedAvatarId;
                                if (a.riggedSubmeshOrder != b.riggedSubmeshOrder) return a.riggedSubmeshOrder < b.riggedSubmeshOrder;
                                if (a.drawId != b.drawId) return a.drawId < b.drawId;
                                return a.di < b.di;
                            });
                    }
                    if (!boundBindlessOnList)
                    {
                        bindBindlessGraphicsSceneState(recList, 4u, false);
                        boundBindlessOnList = true;
                        recList->OMSetRenderTargets(1u, &mirRtv, FALSE, &mirDsv);
                        recList->RSSetViewports(1u, &mirVp);
                        recList->RSSetScissorRects(1u, &mirScissor);
                    }
                    recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    recList->SetGraphicsRootConstantBufferView(
                        2u,
                        ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress() + 5u * kPassCbStrideMir);
                    const U32 mirAlphaModeFlags =
                        makeBindlessPassModeFlags(4u) | kBindlessPassFlagPlanarMirrorClip |
                        (pktSettings.renderSkinPlanarMirrorParity ? kBindlessPassFlagPlanarMirrorSkinParity : 0u);
                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &mirAlphaModeFlags, 2u);

                    ID3D12PipelineState* curMirAlphaPso = nullptr;
                    int curMirAlphaArena = -1;
                    for (const MirrorAlphaEmitItem& item : sMirAlphaEmitItems)
                    {
                        const auto& draw = activeDrawsRef[item.di];
                        const U32 pktIdx = item.pktIdx;

                        const bool isGpuSkinnedItem = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                        const int wantArena = isGpuSkinnedItem ? 2 : (draw.useStaticArena ? 1 : 0);
                        if (wantArena == 2 && !gpuSkinnedBuffersReady) continue;
                        if (wantArena == 1 && !staticBuffersReady) continue;
                        if (wantArena == 0 && !dynamicBuffersReady) continue;

                        const U32 cleanFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                        ID3D12PipelineState* wantPso = ng.bindlessAlphaPso;
                        if (draw.blendMode != kFiredodoBlendAlphaInvSrcAlpha)
                        {
                            if (draw.blendMode == kFiredodoBlendAdditiveSrcAlpha && ng.bindlessAlphaAdditiveSrcAlphaPso)
                            {
                                wantPso = ng.bindlessAlphaAdditiveSrcAlphaPso;
                            }
                            else if (draw.blendMode == kFiredodoBlendAdditiveOneOne && ng.bindlessAlphaAdditiveOneOnePso)
                            {
                                wantPso = ng.bindlessAlphaAdditiveOneOnePso;
                            }
                            else if (draw.blendMode == kFiredodoBlendModulateDestColor && ng.bindlessAlphaModulatePso)
                            {
                                wantPso = ng.bindlessAlphaModulatePso;
                            }
                        }
                        else if (ng.bindlessPbrGeometricAlphaPso &&
                                 draw.pipelineKind == 2u &&
                                 (cleanFlags & (32u | 128u)) == 32u)
                        {
                            wantPso = ng.bindlessPbrGeometricAlphaPso;
                        }
                        if (!wantPso) continue;

                        if (curMirAlphaPso != wantPso)
                        {
                            recList->SetPipelineState(wantPso);
                            curMirAlphaPso = wantPso;
                            ++ls.psoSwitchCount;
                        }
                        if (curMirAlphaArena != wantArena)
                        {
                            const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 2)
                                ? &gpuSkinnedVbv
                                : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                            const D3D12_INDEX_BUFFER_VIEW* ibv = (wantArena == 2)
                                ? &gpuRiggedIbv
                                : (wantArena == 1 ? &staticIbv : &dynamicIbv);
                            recList->IASetVertexBuffers(0u, 1u, vbv);
                            recList->IASetIndexBuffer(ibv);
                            curMirAlphaArena = wantArena;
                        }
                        recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                        recList->DrawIndexedInstanced(
                            draw.indexCount, 1u, draw.firstIndex, draw.baseVertex, 0u);
                        ++ls.drawIndexedCount;
                    }

                    const U32 clearPassModeFlags = makeBindlessPassModeFlags(0u);
                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &clearPassModeFlags, 2u);
                    recList->SetGraphicsRootConstantBufferView(
                        2u, ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress());
                }
            }

            mirToRt.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            mirToRt.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            recList->ResourceBarrier(1u, &mirToRt);
            ++ls.resourceBarrierCalls;
            ++ls.resourceTransitionsCount;
            ls.planarMirrorRendered = 1u;
        }

        if (!freshWorkerCmdList)
        {
            initSceneGraphicsCmdListState(recList, ls, false, lastPbrEmissiveRgb);
        }
        recordTimestamp2AndMainTargetClear(recList, ls, !freshWorkerCmdList);
    }

    void DirectNativePresentRecorder::evaluateStaticShadowCacheAndProjectorMasks()
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktProjectorSpheres = *pktProjectorSpheresPtr;
        const auto& pktProjectorViewProjs = *pktProjectorViewProjsPtr;
        const auto& pktViewMatrix = *pktViewMatrixPtr;
        const auto& pktProjMatrix = *pktProjMatrixPtr;
        const auto& pktViewProjMatrix = *pktViewProjMatrixPtr;
        const auto& pktInvViewProjMatrix = *pktInvViewProjMatrixPtr;
        const auto& pktCamOrigin = *pktCamOriginPtr;
        const auto& pktSunDir = *pktSunDirPtr;
        const auto& pktJitterPixels = *pktJitterPixelsPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
    auto splitmix64Hash = [](U64 x) noexcept -> U64 {
        x += 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31u);
    };
    auto mixHash64 = [](U64 h, U64 v) noexcept -> U64 {
        h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
        return h;
    };
    auto floatCanonicalBits = [](float f) noexcept -> U32 {
        U32 bits = 0u;
        std::memcpy(&bits, &f, sizeof(bits));
        return (bits == 0x80000000u) ? 0u : bits;
    };

    if (shadowsToRecord)
    {
        const bool pbrAuthoredMask = pbrAuthoredMaskSceneFlag;
        csmCanUseStaticShadowCache =
            sStaticShadowCache.directPresentStaticShadowCacheD3D12 != nullptr &&
            sStaticShadowCache.dsvHeap != nullptr;
        st.directPresentCsmStaticShadowCacheD3D12 = sStaticShadowCache.directPresentStaticShadowCacheD3D12;
        const bool sharedCacheResourceMatches =
            csmCanUseStaticShadowCache &&
            (sStaticShadowCache.pbrAuthoredMask == pbrAuthoredMask);
        const U64 curStaticShadowRecycleEpoch = firedodoQueryDirectNativeStaticArenaRecycleEpoch();
        auto csmNonTranslationEquals =
            [](const std::array<float, 16>& a, const std::array<float, 16>& b) noexcept -> bool {
            static constexpr float kCsmRotEps = 1e-5f;
            return std::fabs(a[0] - b[0]) <= kCsmRotEps &&
                   std::fabs(a[1] - b[1]) <= kCsmRotEps &&
                   std::fabs(a[2] - b[2]) <= kCsmRotEps &&
                   std::fabs(a[4] - b[4]) <= kCsmRotEps &&
                   std::fabs(a[5] - b[5]) <= kCsmRotEps &&
                   std::fabs(a[6] - b[6]) <= kCsmRotEps &&
                   std::fabs(a[8] - b[8]) <= kCsmRotEps &&
                   std::fabs(a[9] - b[9]) <= kCsmRotEps &&
                   std::fabs(a[10] - b[10]) <= kCsmRotEps &&
                   std::fabs(a[12] - b[12]) <= kCsmRotEps &&
                   std::fabs(a[13] - b[13]) <= kCsmRotEps &&
                   std::fabs(a[14] - b[14]) <= kCsmRotEps &&
                   std::fabs(a[15] - b[15]) <= kCsmRotEps;
        };

        // A stored map that lacks a few casters may be kept for a while, since they are drawn on top of it.
        auto mayKeepStoredMap = [&](U32 ci) noexcept -> bool {
            const U32 lateCasters = csmGpuDigest.cascadeLateStaticCount[ci];
            const U64 drawnAt = sStaticShadowCache.cascades[ci].lastBakeFrame;
            return lateCasters == 0u ||
                (lateCasters < firedodo_d3d12_csm_indirect::kLateCastersWorthARedraw &&
                 st.directPresentFrameSerial >= drawnAt &&
                 st.directPresentFrameSerial - drawnAt < 16u);
        };

        if (gpuCsmIndirectActiveThisFrame)
        {
            const U64 globalMovedMask = firedodo_d3d12_csm_indirect::computeMovedStaticCasterMask(csmGpuDigest);
            for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
            {
                csmCurOpaqueStaticCount[ci] = csmGpuDigest.hasPerCascadeStats
                    ? csmGpuDigest.cascadeStaticBakedOpaqueCount[ci]
                    : csmGpuDigest.staticBakedOpaqueCount;
                csmCurMaskedStaticCount[ci] = csmGpuDigest.hasPerCascadeStats
                    ? csmGpuDigest.cascadeStaticBakedMaskedCount[ci]
                    : csmGpuDigest.staticBakedMaskedCount;
                pendingStaticShadowMovedMask[ci] = csmGpuDigest.hasPerCascadeStats
                    ? firedodo_d3d12_csm_indirect::computeCascadeMovedStaticCasterMask(csmGpuDigest, ci)
                    : globalMovedMask;
            }
            if (csmCanUseStaticShadowCache)
            {
                firedodo_d3d12_csm_indirect::applyStaticShadowCacheEvalO1(
                    sStaticShadowCache.cascades, st.csmViewProj, curQuantizedSunDir, curStaticShadowArenaGen,
                    csmGpuDigest, sCsmWorldTexUploadEpoch,
                    st.directPresentFrameSerial, sStaticShadowCache.staticShadowClearedInitMask,
                    sharedCacheResourceMatches, rtxReplaceShadowsActive, pbrAuthoredMask,
                    csmSliceCacheHit, pendingStaticShadowSliceCommit, csmMissCascades, csmNumCacheMissSlices,
                    csmSliceHitMask, csmDeferredInitClearMask, pendingStaticShadowHitMask,
                    pendingStaticShadowHash, pendingStaticShadowMaskedTexHash,
                    pendingStaticShadowOpaqueCount, pendingStaticShadowMaskedCount,
                    csmCurOpaqueStaticCount, csmCurMaskedStaticCount,
                    sFas19Telemetry.csmStaticCacheCascadeHitsTotal, sFas19Telemetry.csmStaticCacheCascadeBakesTotal);

                static std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> sStaticCasterDropStreak{};
                static std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> sPrevBakedMovedStaticCount{};
                if (worldTeleportedThisFrame)
                {
                    sStaticCasterDropStreak.fill(0u);
                    sPrevBakedMovedStaticCount.fill(0u);
                }
                for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
                {
                    if (csmSliceCacheHit[ci])
                    {
                        sStaticCasterDropStreak[ci] = 0u;
                    }
                }
                if (csmNumCacheMissSlices > 0u)
                {
                    U32 keptMissCount = 0u;
                    for (U32 mi = 0u; mi < csmNumCacheMissSlices; ++mi)
                    {
                        const U32 ci = csmMissCascades[mi];
                        if (ci >= kDirectNativeCsmStaticCacheCascadeCount) continue;
                        const auto& sliceMeta = sStaticShadowCache.cascades[ci];
                        const U32 prevStaticTotal = sliceMeta.opaqueCasterCount + sliceMeta.maskedCasterCount;
                        const U32 curStaticTotal = csmCurOpaqueStaticCount[ci] + csmCurMaskedStaticCount[ci];
                        const U32 curMovedCount = csmGpuDigest.hasPerCascadeStats
                            ? csmGpuDigest.cascadeMovedStaticCount[ci]
                            : csmGpuDigest.movedStaticCount;
                        const bool sameAnchorBase =
                            sharedCacheResourceMatches &&
                            !worldTeleportedThisFrame &&
                            sliceMeta.valid &&
                            sliceMeta.hasWorldAnchor &&
                            sliceMeta.rtxReplaceShadowsActive == rtxReplaceShadowsActive &&
                            sliceMeta.quantizedSunDir == curQuantizedSunDir &&
                            csmNonTranslationEquals(sliceMeta.cachedViewProj, st.csmViewProj[ci]) &&
                            sliceMeta.staticArenaUploadedGen == curStaticShadowArenaGen &&
                            sStaticShadowCache.sliceStaticRecycleEpoch[ci] == curStaticShadowRecycleEpoch &&
                            prevStaticTotal > 0u;
                        // Keep non-reanchored static shadows valid across camera rotation / sub-roam
                        // movement even when camera-frustum-culled st.sceneDraws alters csmGpuDigest
                        // or when already-separated dynamic static-arena casters remain unchanged.
                        const bool keepOnCamRotate =
                            sameAnchorBase &&
                            sStaticShadowCache.sliceStaticUploadedVerts[ci] == st.staticArenaGpuUploadedVerts &&
                            sStaticShadowCache.sliceStaticUploadedIndices[ci] == st.staticArenaGpuUploadedIndices &&
                            (pendingStaticShadowMovedMask[ci] == sliceMeta.movedStaticCasterMask) &&
                            mayKeepStoredMap(ci);
                        // Hold a valid anchored slice across brief (<=3 frame) caster-count drops caused
                        // by transient occlusion culling so C0/C1 never punch 1-frame holes in foliage shadows.
                        const bool holdTransientCasterDrop =
                            !keepOnCamRotate &&
                            sameAnchorBase &&
                            (curStaticTotal < prevStaticTotal) &&
                            (curMovedCount <= sPrevBakedMovedStaticCount[ci]) &&
                            (sStaticCasterDropStreak[ci] < 3u);
                        if (keepOnCamRotate || holdTransientCasterDrop)
                        {
                            sStaticCasterDropStreak[ci] = holdTransientCasterDrop
                                ? (sStaticCasterDropStreak[ci] + 1u)
                                : 0u;
                            csmSliceCacheHit[ci] = true;
                            pendingStaticShadowSliceCommit[ci] = false;
                            csmSliceHitMask |= static_cast<U32>(1u << ci);
                            pendingStaticShadowHitMask |= static_cast<U32>(1u << ci);
                            sFas19Telemetry.csmStaticCacheCascadeBakesTotal[ci].fetch_sub(
                                1u, std::memory_order_relaxed);
                            sFas19Telemetry.csmStaticCacheCascadeHitsTotal[ci].fetch_add(
                                1u, std::memory_order_relaxed);
                        }
                        else
                        {
                            sStaticCasterDropStreak[ci] = 0u;
                            sPrevBakedMovedStaticCount[ci] = curMovedCount;
                            csmMissCascades[keptMissCount++] = ci;
                        }
                    }
                    csmNumCacheMissSlices = keptMissCount;
                }
            }
        }
        else
        {
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> staticCastersSum{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> staticCastersXor{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> maskedTexReadySum{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> maskedTexReadyXor{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> staticCastersHash{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> maskedTexReadyHash{};

        if (sceneBuffersReady && sceneDrawViews.drawCsmCascadeMaskPtr != nullptr)
        {
            if (hasPrecomputedStaticOpaqueCsmHash)
            {
                csmCurOpaqueStaticCount = precomputedOpaqueStaticCount;
                staticCastersSum = precomputedStaticOpaqueSum;
                staticCastersXor = precomputedStaticOpaqueXor;
            }
            else
            {
                for (std::size_t si = 0u; si < sceneDrawViews.staticOpaqueShadowCount; ++si)
                {
                    const U32 di = sceneDrawViews.staticOpaqueShadowPtr[si];
                    if (di >= activeDrawsTotalCount || di >= sceneDrawViews.drawCsmCascadeMaskCount) continue;
                    const U8 mask = sceneDrawViews.drawCsmCascadeMaskPtr[di];
                    if (mask == 0u) continue;
                    const auto& draw = activeDrawsRef[di];
                    const U64 geomKey =
                        (static_cast<U64>(static_cast<U32>(draw.baseVertex)) << 32u) | draw.firstIndex;
                    U64 itemH = 0xCBF29CE484222325ull;
                    itemH = mixHash64(itemH, geomKey);
                    itemH = mixHash64(itemH, draw.indexCount);
                    itemH = mixHash64(itemH, draw.staticWorldTransformHash);
                    itemH = splitmix64Hash(itemH);
                    for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
                    {
                        if ((mask & (1u << ci)) == 0u) continue;
                        ++csmCurOpaqueStaticCount[ci];
                        staticCastersSum[ci] += itemH;
                        staticCastersXor[ci] ^= splitmix64Hash(itemH ^ (static_cast<U64>(ci + 1u) * 0x9E3779B97F4A7C15ull));
                    }
                }
            }
            for (std::size_t si = 0u; si < sceneDrawViews.staticMaskedShadowCount; ++si)
            {
                const U32 di = sceneDrawViews.staticMaskedShadowPtr[si];
                if (di >= activeDrawsTotalCount || di >= sceneDrawViews.drawCsmCascadeMaskCount) continue;
                const U8 mask = sceneDrawViews.drawCsmCascadeMaskPtr[di];
                if (mask == 0u) continue;
                const auto& draw = activeDrawsRef[di];
                const U64 geomKey =
                    (static_cast<U64>(static_cast<U32>(draw.baseVertex)) << 32u) | draw.firstIndex;
                const U64 slotKey =
                    (static_cast<U64>(draw.indexCount) << 32u) | draw.textureSlot;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(draw.textureSlot);
                const bool hasWorldTexWi = (wi < kDirectNativeWorldTexSlotCount);
                const U64 worldResSnap = hasWorldTexWi ? static_cast<U64>(frameWorldTexResSnapAt(wi)) : 0u;
                const U64 worldReadyBits = hasWorldTexWi
                    ? (testWorldSlotBit(slotExtentReadyBits, wi) ? 2u : 0u)
                    : 0u;
                const float curMaskCutoff = computeShadowMaskCutoff(draw);
                const float curMaskFlags = (pbrAuthoredMask && draw.pipelineKind == 1u)
                    ? static_cast<float>(draw.materialFlags & kPbrAuthoredMask)
                    : 0.0f;
                U64 itemH = 0xA5A5F00DC0FFEE11ull;
                itemH = mixHash64(itemH, geomKey);
                itemH = mixHash64(itemH, slotKey);
                itemH = mixHash64(itemH, draw.staticWorldTransformHash);
                itemH = splitmix64Hash(itemH);

                U64 texH = 0x84222325CBF29CE4ull;
                texH = mixHash64(texH, geomKey);
                texH = mixHash64(texH, draw.staticWorldTransformHash);
                if (hasWorldTexWi)
                {
                    texH = mixHash64(texH, worldResSnap);
                    texH = mixHash64(texH, worldReadyBits);
                }
                texH = mixHash64(texH, floatCanonicalBits(draw.baseColor[3]));
                texH = mixHash64(texH, floatCanonicalBits(curMaskCutoff));
                texH = mixHash64(texH, floatCanonicalBits(curMaskFlags));
                texH = splitmix64Hash(texH);

                for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
                {
                    if ((mask & (1u << ci)) == 0u) continue;
                    ++csmCurMaskedStaticCount[ci];
                    staticCastersSum[ci] += itemH;
                    staticCastersXor[ci] ^= splitmix64Hash(itemH ^ (static_cast<U64>(ci + 5u) * 0x9E3779B97F4A7C15ull));
                    maskedTexReadySum[ci] += texH;
                    maskedTexReadyXor[ci] ^= splitmix64Hash(texH ^ (static_cast<U64>(ci + 9u) * 0x9E3779B97F4A7C15ull));
                }
            }
        }
        for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
        {
            U64 h = 0xCBF29CE484222325ull;
            h = mixHash64(h, staticCastersSum[ci]);
            h = mixHash64(h, staticCastersXor[ci]);
            h = mixHash64(
                h,
                (static_cast<U64>(csmCurOpaqueStaticCount[ci]) << 32u) | csmCurMaskedStaticCount[ci]);
            h = mixHash64(h, pbrAuthoredMask ? 1u : 0u);
            staticCastersHash[ci] = h;

            U64 mh = 0x84222325CBF29CE4ull;
            mh = mixHash64(mh, maskedTexReadySum[ci]);
            mh = mixHash64(mh, maskedTexReadyXor[ci]);
            mh = mixHash64(mh, csmCurMaskedStaticCount[ci]);
            maskedTexReadyHash[ci] = mh;
        }

        if (csmCanUseStaticShadowCache)
        {
            bool matrixAndAnchorValid[kDirectNativeCsmStaticCacheCascadeCount] = {};
            bool rawHit[kDirectNativeCsmStaticCacheCascadeCount] = {};
            for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
            {
                const auto& sliceMeta = sStaticShadowCache.cascades[ci];
                const bool maskedTexHashStableOrPaced =
                    (sliceMeta.maskedTexReadyHash == maskedTexReadyHash[ci]) ||
                    (sliceMeta.lastBakeFrame != 0u &&
                     st.directPresentFrameSerial >= sliceMeta.lastBakeFrame &&
                     (st.directPresentFrameSerial - sliceMeta.lastBakeFrame) < 16u);
                matrixAndAnchorValid[ci] =
                    sharedCacheResourceMatches &&
                    sliceMeta.valid &&
                    sliceMeta.hasWorldAnchor &&
                    sliceMeta.rtxReplaceShadowsActive == rtxReplaceShadowsActive &&
                    sliceMeta.quantizedSunDir == curQuantizedSunDir &&
                    csmNonTranslationEquals(sliceMeta.cachedViewProj, st.csmViewProj[ci]) &&
                    sliceMeta.staticArenaUploadedGen == curStaticShadowArenaGen;
                const bool keepOnCamRotate =
                    matrixAndAnchorValid[ci] &&
                    !worldTeleportedThisFrame &&
                    sStaticShadowCache.sliceStaticUploadedVerts[ci] == st.staticArenaGpuUploadedVerts &&
                    sStaticShadowCache.sliceStaticUploadedIndices[ci] == st.staticArenaGpuUploadedIndices &&
                    sStaticShadowCache.sliceStaticRecycleEpoch[ci] == curStaticShadowRecycleEpoch &&
                    (sliceMeta.opaqueCasterCount + sliceMeta.maskedCasterCount) > 0u &&
                    mayKeepStoredMap(ci) &&
                    csmGpuDigest.movedStaticCount == 0u &&
                    (maskedTexHashStableOrPaced || sliceMeta.maskedCasterCount == 0u);
                rawHit[ci] =
                    keepOnCamRotate ||
                    (matrixAndAnchorValid[ci] &&
                     sliceMeta.opaqueCasterCount == csmCurOpaqueStaticCount[ci] &&
                     sliceMeta.maskedCasterCount == csmCurMaskedStaticCount[ci] &&
                     sliceMeta.castersHash == staticCastersHash[ci] &&
                     maskedTexHashStableOrPaced);
            }
            if (rawHit[0])
            {
                csmSliceCacheHit[0] = true;
                csmSliceHitMask |= 1u;
                sFas19Telemetry.csmStaticCacheCascadeHitsTotal[0].fetch_add(
                    1u, std::memory_order_relaxed);
            }
            else
            {
                csmMissCascades[csmNumCacheMissSlices++] = 0u;
                pendingStaticShadowSliceCommit[0] = true;
                sFas19Telemetry.csmStaticCacheCascadeBakesTotal[0].fetch_add(
                    1u, std::memory_order_relaxed);
            }

            // Cold / re-anchored / structural far-cascade misses (!matrixAndAnchorValid) MUST bake immediately
            // so st.csmViewProj[ci] never samples a stale light-space anchor. Content-only misses
            // (matrixAndAnchorValid && !rawHit) stagger to AT MOST 1 far-cascade rebake per frame.
            bool anyMandatoryFarBake = false;
            for (U32 ci = 1u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
            {
                if (!matrixAndAnchorValid[ci])
                {
                    anyMandatoryFarBake = true;
                }
            }
            U32 chosenContentFarBakeCi = kDirectNativeCsmStaticCacheCascadeCount;
            if (!anyMandatoryFarBake)
            {
                U64 oldestFarBakeFrame = UINT64_MAX;
                for (U32 ci = 1u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
                {
                    if (!rawHit[ci])
                    {
                        const U64 bakeFrame = sStaticShadowCache.cascades[ci].lastBakeFrame;
                        if (chosenContentFarBakeCi >= kDirectNativeCsmStaticCacheCascadeCount ||
                            bakeFrame < oldestFarBakeFrame)
                        {
                            chosenContentFarBakeCi = ci;
                            oldestFarBakeFrame = bakeFrame;
                        }
                    }
                }
            }
            for (U32 ci = 1u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
            {
                const bool bakeFarCi = !matrixAndAnchorValid[ci] || (ci == chosenContentFarBakeCi);
                if (bakeFarCi)
                {
                    csmMissCascades[csmNumCacheMissSlices++] = ci;
                    pendingStaticShadowSliceCommit[ci] = true;
                    sFas19Telemetry.csmStaticCacheCascadeBakesTotal[ci].fetch_add(
                        1u, std::memory_order_relaxed);
                }
                else
                {
                    csmSliceCacheHit[ci] = true;
                    csmSliceHitMask |= static_cast<U32>(1u << ci);
                    if (sStaticShadowCache.cascades[ci].valid)
                    {
                        sFas19Telemetry.csmStaticCacheCascadeHitsTotal[ci].fetch_add(
                            1u, std::memory_order_relaxed);
                    }
                    else if ((sStaticShadowCache.staticShadowClearedInitMask & static_cast<U8>(1u << ci)) == 0u)
                    {
                        csmDeferredInitClearMask |= static_cast<U8>(1u << ci);
                    }
                }
            }

            pendingStaticShadowHitMask = csmSliceHitMask;
            if (csmNumCacheMissSlices > 0u)
            {
                pendingStaticShadowHash = staticCastersHash;
                pendingStaticShadowMaskedTexHash = maskedTexReadyHash;
                pendingStaticShadowOpaqueCount = csmCurOpaqueStaticCount;
                pendingStaticShadowMaskedCount = csmCurMaskedStaticCount;
            }
        }
        }

        if (shadowsToRecord)
        {
            csmDynamicOverlayCascadeMask = 0u;
            const bool impostorActive =
                bindlessActiveThisFrame &&
                (shadowImpostorBillboardCount > 0u) &&
                (ng.impostorBillboardShadowPso != nullptr);
            if (impostorActive)
            {
                csmDynamicOverlayCascadeMask |= 0x0Eu;
            }
            const bool gpuPressDense =
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegUnderPressure.load(std::memory_order_relaxed) != 0u;
            const U32 activeCrowdForShadow =
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.active3DCrowdCount.load(std::memory_order_relaxed);
            bool denseShadowFromPressure = false;
            const bool denseClubShadowActive =
                firedodo_d3d12_shadow_opt::shouldEnableDenseClubShadowMode(
                    static_cast<U32>(activeDrawsTotalCount),
                    activeCrowdForShadow,
                    gpuPressDense,
                    firedodo_d3d12_shadow_opt::pressureAvatarShadowCullEnabled(),
                    &denseShadowFromPressure);
            if (sceneBuffersReady)
            {
                if (gpuCsmIndirectActiveThisFrame)
                {
                    csmDynamicOverlayCascadeMask |= csmGpuDigest.computeDynamicOverlayCascadeMask(denseClubShadowActive);
                }
                else
                {
                    for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                    {
                        if (sceneDrawViews.dynamicOpaqueShadowCascadeCount[ci] > 0u ||
                            sceneDrawViews.dynamicMaskedShadowCascadeCount[ci] > 0u)
                        {
                            csmDynamicOverlayCascadeMask |= static_cast<U8>(1u << ci);
                        }
                    }
                }
            }
            csmStaticCopyCascadeMask = 0u;
            for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
            {
                const U8 bit = static_cast<U8>(1u << ci);
                const bool needCopy =
                    !csmCanUseStaticShadowCache ||
                    !csmSliceCacheHit[ci] ||
                    ((sStaticShadowCache.directShadowSliceStaticSeedMask & bit) == 0u) ||
                    ((csmDynamicOverlayCascadeMask & bit) != 0u) ||
                    ((sStaticShadowCache.directShadowSliceDirtyByDynamicMask & bit) != 0u);
                if (needCopy)
                {
                    csmStaticCopyCascadeMask |= bit;
                }
            }
        }
    }

    if (gpuCsmIndirectActiveThisFrame && sceneBuffersReady)
    {
        const auto csmPrepareStart = profileStaticCsmIndirect
            ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        D3D12ScopedPixEvent pixCsmInd(cmdList, L"Pass_CsmIndirectClassifyAndEmit");
        auto& csmSceneBridge = firedodo_d3d12_gpu_scene::activeCsmPersistentSceneBridge();
        csmSceneBridge.cameraOriginWorld[0] = pktCamOrigin[0];
        csmSceneBridge.cameraOriginWorld[1] = pktCamOrigin[1];
        csmSceneBridge.cameraOriginWorld[2] = pktCamOrigin[2];
        // Round 46 + Round 65 (Gap analysis Rang 4 / ARCH C4): apply a coarser static shadow LOD
        // factor and cascade-0-only rigged shadow cap in dense clubs OR under R59 GPU pressure.
        const bool gpuPressDenseCsm =
            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegUnderPressure.load(std::memory_order_relaxed) != 0u;
        const U32 activeCrowdCsm =
            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.active3DCrowdCount.load(std::memory_order_relaxed);
        bool csmDenseFromPressure = false;
        const bool denseClubCsmScene =
            firedodo_d3d12_shadow_opt::shouldEnableDenseClubShadowMode(
                static_cast<U32>(activeDrawsTotalCount),
                activeCrowdCsm,
                gpuPressDenseCsm,
                firedodo_d3d12_shadow_opt::pressureAvatarShadowCullEnabled(),
                &csmDenseFromPressure);
        if (csmDenseFromPressure)
        {
            firedodo_d3d12_shadow_opt::sShadowOptTelemetry.pressureDenseClubShadowFrames.fetch_add(
                1u, std::memory_order_relaxed);
        }
        const bool denseClubShadowLodBias =
            ((activeDrawsTotalCount >= 2400u) || csmDenseFromPressure) &&
            firedodo_d3d12_avatar_generated_lod::activeThisFrame();
        csmSceneBridge.lodFactor = denseClubShadowLodBias ? (activeVolumeLodFactor * 0.65f) : activeVolumeLodFactor;
        csmSceneBridge.persistentFlags = persistentSceneActiveThisFrame
            ? firedodo_d3d12_gpu_scene::kCsmPersistentFlagWorldSpaceAndLod
            : 0u;
        csmSceneBridge.lodTableDefault = persistentSceneActiveThisFrame ? ng.gpuSceneLodTableDefault : nullptr;
        if (!firedodo_d3d12_csm_indirect::dispatchCsmIndirectFrame(
                csmIndEngine, st.directPresentDevice, cmdList, activeCullBoundsBuffer(),
                st.directPresentSrvHeap, ng.bindlessSamplerHeap, st.deferredReleaseQueue,
                st.directPresentFenceValue + 1u, slot,
                persistentSceneActiveThisFrame ? persistentSceneDrawCount32 : static_cast<U32>(sStagedCullBounds.size()),
                csmGpuDigest, st.csmViewProj, denseClubCsmScene,
                staticBuffersReady, dynamicBuffersReady, gpuSkinnedBuffersReady,
                ng.bindlessShadowAlphaMaskPso != nullptr, csmCanUseStaticShadowCache,
                csmMissCascades, csmNumCacheMissSlices, csmDynamicOverlayCascadeMask,
                csmStaticCopyCascadeMask, worldTeleportedThisFrame, perf,
                kDirectNativeSrvHeapDescriptors, kUnifiedCsmIndirectBase))
        {
            firedodo_d3d12_csm_indirect::abortFailedCsmIndirectStaticCacheCommit(
                csmSliceCacheHit, pendingStaticShadowSliceCommit,
                csmNumCacheMissSlices, csmSliceHitMask, pendingStaticShadowHitMask);
        }
        if (profileStaticCsmIndirect)
            csmPrepareMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - csmPrepareStart).count();
    }
    else if (shadowsToRecord && bindlessActiveThisFrame && staticBuffersReady && sceneDrawViews.drawToPacketIdxPtr &&
        ng.bindlessIndirectCmdSig && executeIndirectTrialEnabled() && staticCsmIndirectEnabled())
    {
        const auto csmPrepareStart = profileStaticCsmIndirect
            ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        constexpr U32 kMinStaticCsmIndirectCommands = 2u;
        auto recordsStaticCascade = [&](U32 ci) noexcept {
            return !csmCanUseStaticShadowCache ||
                (ci < kDirectNativeCsmStaticCacheCascadeCount && pendingStaticShadowSliceCommit[ci]);
        };
        std::size_t requiredCommandCount = 0u;
        for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
        {
            if (!recordsStaticCascade(ci)) continue;
            const std::size_t opaqueCount = sceneDrawViews.staticOpaqueShadowCascadeCount[ci];
            const std::size_t maskedCount = sceneDrawViews.staticMaskedShadowCascadeCount[ci];
            if (opaqueCount >= kMinStaticCsmIndirectCommands) requiredCommandCount += opaqueCount;
            if (maskedCount >= kMinStaticCsmIndirectCommands) requiredCommandCount += maskedCount;
        }

        const std::size_t requiredBytes = requiredCommandCount * sizeof(FiredodoGpuIndirectDrawCmd);
        // The frame-slot fence protects this GENERIC_READ upload buffer. Prepare and publish
        // the batches before record workers can reference them, and skip cache-hit cascades.
        if (requiredBytes != 0u && requiredBytes <= 0x3FFFFFFFu &&
            ensureDirectNativeUploadBuffer(
                st.directPresentDevice, static_cast<U32>(requiredBytes),
                ng.staticCsmIndirectUpload[slot], ng.staticCsmIndirectUploadCapBytes[slot],
                &ng.staticCsmIndirectUploadMapped[slot], false))
        {
            auto* commands = static_cast<FiredodoGpuIndirectDrawCmd*>(ng.staticCsmIndirectUploadMapped[slot]);
            U32 nextCommand = 0u;
            for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
            {
                if (!recordsStaticCascade(ci)) continue;
                for (U32 kind = 0u; kind < 2u; ++kind)
                {
                    const bool masked = kind == 1u;
                    const U32* indices = masked ? sceneDrawViews.staticMaskedShadowCascadePtr[ci]
                                               : sceneDrawViews.staticOpaqueShadowCascadePtr[ci];
                    const std::size_t indexCount = masked ? sceneDrawViews.staticMaskedShadowCascadeCount[ci]
                                                          : sceneDrawViews.staticOpaqueShadowCascadeCount[ci];
                    if (!indices || indexCount < kMinStaticCsmIndirectCommands) continue;

                    const bool collectMaskTextureSlots = masked && ci == 0u && submittedWorldTextures;
                    const bool allowStaticInstMerge = firedodo_d3d12_static_instancing::staticInstancingEnabled();
                    U32 batchCount = 0u;
                    U32 logicalDrawCount = 0u;
                    U32 batchMergedDraws = 0u;
                    for (std::size_t si = 0u; si < indexCount; ++si)
                    {
                        const U32 di = indices[si];
                        if (di >= activeDrawsTotalCount || di >= sceneDrawViews.drawToPacketIdxCount) continue;
                        const U32 packetIndex = sceneDrawViews.drawToPacketIdxPtr[di];
                        if (packetIndex == 0xFFFFFFFFu) continue;
                        const auto& draw = activeDrawsRef[di];
                        if (!draw.useStaticArena || (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u ||
                            (!masked && ng.opaqueBackCullActive && draw.opaqueDoubleSidedOrMirrored))
                        {
                            // The direct path can switch arena or cull mode mid-list. Keep its exact ordering in this case.
                            batchCount = 0u;
                            logicalDrawCount = 0u;
                            break;
                        }
                        const bool useShadowIb = !masked && draw.shadowIndexCount >= 3u;
                        const bool merged = firedodo_d3d12_static_instancing::appendOrMergeIndirectCmd(
                            commands + nextCommand,
                            batchCount,
                            packetIndex,
                            useShadowIb ? draw.shadowIndexCount : draw.indexCount,
                            useShadowIb ? draw.shadowFirstIndex : draw.firstIndex,
                            draw.baseVertex,
                            allowStaticInstMerge);
                        if (merged) ++batchMergedDraws;
                        ++logicalDrawCount;
                        if (collectMaskTextureSlots)
                        {
                            setWorldSlotBit(
                                staticCsmNearMaskedTextureSlots, firedodoWorldTexSrvSlotToPoolIdx(draw.textureSlot));
                        }
                    }
                    if (logicalDrawCount < kMinStaticCsmIndirectCommands || batchCount == 0u) continue;
                    if (batchMergedDraws > 0u)
                    {
                        firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.shadowIndirectMergedDraws.fetch_add(
                            batchMergedDraws, std::memory_order_relaxed);
                    }
                    staticCsmBatches[ci][kind] = StaticCsmIndirectBatch{
                        static_cast<U64>(nextCommand) * sizeof(FiredodoGpuIndirectDrawCmd), batchCount};
                    nextCommand += batchCount;
                }
            }
            if (nextCommand != 0u) staticCsmIndirectArgs = ng.staticCsmIndirectUpload[slot];
        }
        if (profileStaticCsmIndirect)
        {
            csmPrepareMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - csmPrepareStart).count();
        }
    }

    if (projShadowsToRecord && sceneBuffersReady && sStaticProjectorShadowCache.cacheDepthD3D12 != nullptr)
    {
        projCanUseStaticShadowCache = true;
        const bool pbrAuthoredMask = pbrAuthoredMaskSceneFlag;
        const bool projCacheResourceMatches =
            (sStaticProjectorShadowCache.staticVb == curStaticShadowVb) &&
            (sStaticProjectorShadowCache.staticIb == curStaticShadowIb) &&
            (sStaticProjectorShadowCache.pbrAuthoredMask == pbrAuthoredMask);

        auto quantSafeProj = [](double v, double scale) noexcept -> S64 {
            if (!std::isfinite(v)) return INT64_MIN;
            const double s = v * scale;
            if (s <= -9.0e17) return -900000000000000000ll;
            if (s >= 9.0e17) return 900000000000000000ll;
            return static_cast<S64>(std::llround(s));
        };

        std::array<std::array<ProjFrustumPlane, 6>, kDirectNativeProjectorShadowSlotCount> projPlanesAll{};
        std::array<U64, kDirectNativeProjectorShadowSlotCount> projStaticSum{};
        std::array<U64, kDirectNativeProjectorShadowSlotCount> projStaticXor{};
        std::array<U64, kDirectNativeProjectorShadowSlotCount> projMaskedTexSum{};
        std::array<U64, kDirectNativeProjectorShadowSlotCount> projMaskedTexXor{};

        const double camX = std::isfinite(pktCamOrigin[0]) ? static_cast<double>(pktCamOrigin[0]) : 0.0;
        const double camY = std::isfinite(pktCamOrigin[1]) ? static_cast<double>(pktCamOrigin[1]) : 0.0;
        const double camZ = std::isfinite(pktCamOrigin[2]) ? static_cast<double>(pktCamOrigin[2]) : 0.0;

        for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
        {
            const auto& pvp = pktProjectorViewProjs[pi];
            const auto& sp = pktProjectorSpheres[pi];
            projPlanesAll[pi] = buildProjectorFrustumPlanes(pvp);
            auto& meta = pendingProjShadowMeta[pi];
            meta = DirectNativeProjectorShadowCacheSliceMeta{};
            meta.valid = true;
            meta.staticArenaUploadedGen = curStaticShadowArenaGen;
            meta.lastBakeFrame = st.directPresentFrameSerial;
            for (U32 r = 0u; r < 4u; ++r)
            {
                const double m0 = static_cast<double>(pvp[4u * r + 0u]);
                const double m1 = static_cast<double>(pvp[4u * r + 1u]);
                const double m2 = static_cast<double>(pvp[4u * r + 2u]);
                const double m3 = static_cast<double>(pvp[4u * r + 3u]);
                meta.quantLinear3x3[3u * r + 0u] = quantSafeProj(m0, 65536.0);
                meta.quantLinear3x3[3u * r + 1u] = quantSafeProj(m1, 65536.0);
                meta.quantLinear3x3[3u * r + 2u] = quantSafeProj(m2, 65536.0);
                meta.quantWorldCol3[r] = quantSafeProj(m3 - (m0 * camX + m1 * camY + m2 * camZ), 4096.0);
            }
            meta.quantWorldSphere[0] = quantSafeProj(static_cast<double>(sp[0]) + camX, 4096.0);
            meta.quantWorldSphere[1] = quantSafeProj(static_cast<double>(sp[1]) + camY, 4096.0);
            meta.quantWorldSphere[2] = quantSafeProj(static_cast<double>(sp[2]) + camZ, 4096.0);
            meta.quantWorldSphere[3] = quantSafeProj(static_cast<double>(sp[3]), 4096.0);
        }

        if (sceneDrawViews.staticOpaqueShadowPtr && sceneDrawViews.staticOpaqueShadowCount > 0u)
        {
            for (std::size_t si = 0u; si < sceneDrawViews.staticOpaqueShadowCount; ++si)
            {
                const U32 di = sceneDrawViews.staticOpaqueShadowPtr[si];
                if (di >= activeDrawsTotalCount) continue;
                if (bindlessActiveThisFrame)
                {
                    const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                        ? sceneDrawViews.drawToPacketIdxPtr[di]
                        : 0xFFFFFFFFu;
                    if (pktIdx == 0xFFFFFFFFu) continue;
                }
                const auto& draw = activeDrawsRef[di];
                const int actualArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                    ? 2
                    : (draw.useStaticArena ? 1 : 0);
                if (actualArena == 2 && !gpuSkinnedBuffersReady) continue;
                if (actualArena == 1 && !staticBuffersReady) continue;
                if (actualArena == 0 && !dynamicBuffersReady) continue;

                const U64 geomKey =
                    (static_cast<U64>(static_cast<U32>(draw.baseVertex)) << 32u) | draw.firstIndex;
                U64 itemH = 0xCBF29CE484222325ull;
                itemH = mixHash64(itemH, geomKey);
                itemH = mixHash64(itemH, draw.indexCount);
                itemH = mixHash64(itemH, draw.staticWorldTransformHash);
                itemH = splitmix64Hash(itemH);
                for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
                {
                    if (!drawOverlapsProjectorFrustum(draw, pktProjectorSpheres[pi], projPlanesAll[pi]))
                    {
                        continue;
                    }
                    ++pendingProjShadowMeta[pi].opaqueCasterCount;
                    projStaticSum[pi] += itemH;
                    projStaticXor[pi] ^= splitmix64Hash(itemH ^ (static_cast<U64>(pi + 17u) * 0x9E3779B97F4A7C15ull));
                }
            }
        }

        if (sceneDrawViews.staticMaskedShadowPtr && sceneDrawViews.staticMaskedShadowCount > 0u)
        {
            for (std::size_t si = 0u; si < sceneDrawViews.staticMaskedShadowCount; ++si)
            {
                const U32 di = sceneDrawViews.staticMaskedShadowPtr[si];
                if (di >= activeDrawsTotalCount) continue;
                if (bindlessActiveThisFrame)
                {
                    const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                        ? sceneDrawViews.drawToPacketIdxPtr[di]
                        : 0xFFFFFFFFu;
                    if (pktIdx == 0xFFFFFFFFu) continue;
                }
                const auto& draw = activeDrawsRef[di];
                const int actualArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                    ? 2
                    : (draw.useStaticArena ? 1 : 0);
                if (actualArena == 2 && !gpuSkinnedBuffersReady) continue;
                if (actualArena == 1 && !staticBuffersReady) continue;
                if (actualArena == 0 && !dynamicBuffersReady) continue;

                const U64 geomKey =
                    (static_cast<U64>(static_cast<U32>(draw.baseVertex)) << 32u) | draw.firstIndex;
                const U64 slotKey =
                    (static_cast<U64>(draw.indexCount) << 32u) | draw.textureSlot;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(draw.textureSlot);
                const bool hasWorldTexWi = (wi < kDirectNativeWorldTexSlotCount);
                const U64 worldResSnap = hasWorldTexWi ? static_cast<U64>(frameWorldTexResSnapAt(wi)) : 0u;
                const U64 worldReadyBits = hasWorldTexWi
                    ? (testWorldSlotBit(slotExtentReadyBits, wi) ? 2u : 0u)
                    : 0u;
                const float curMaskCutoff = computeShadowMaskCutoff(draw);
                const float curMaskFlags = (pbrAuthoredMask && draw.pipelineKind == 1u)
                    ? static_cast<float>(draw.materialFlags & kPbrAuthoredMask)
                    : 0.0f;

                U64 itemH = 0xA5A5F00DC0FFEE11ull;
                itemH = mixHash64(itemH, geomKey);
                itemH = mixHash64(itemH, slotKey);
                itemH = mixHash64(itemH, draw.staticWorldTransformHash);
                itemH = splitmix64Hash(itemH);

                U64 texH = 0x84222325CBF29CE4ull;
                texH = mixHash64(texH, geomKey);
                texH = mixHash64(texH, draw.staticWorldTransformHash);
                if (hasWorldTexWi)
                {
                    texH = mixHash64(texH, worldResSnap);
                    texH = mixHash64(texH, worldReadyBits);
                }
                texH = mixHash64(texH, floatCanonicalBits(draw.baseColor[3]));
                texH = mixHash64(texH, floatCanonicalBits(curMaskCutoff));
                texH = mixHash64(texH, floatCanonicalBits(curMaskFlags));
                texH = splitmix64Hash(texH);

                for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
                {
                    if (!drawOverlapsProjectorFrustum(draw, pktProjectorSpheres[pi], projPlanesAll[pi]))
                    {
                        continue;
                    }
                    ++pendingProjShadowMeta[pi].maskedCasterCount;
                    projStaticSum[pi] += itemH;
                    projStaticXor[pi] ^= splitmix64Hash(itemH ^ (static_cast<U64>(pi + 21u) * 0x9E3779B97F4A7C15ull));
                    projMaskedTexSum[pi] += texH;
                    projMaskedTexXor[pi] ^= splitmix64Hash(texH ^ (static_cast<U64>(pi + 25u) * 0x9E3779B97F4A7C15ull));
                }
            }
        }

        auto scanProjDynamicList = [&](const U32* ptr, std::size_t count) noexcept {
            if (!ptr || count == 0u) return;
            for (std::size_t si = 0u; si < count; ++si)
            {
                const U32 di = ptr[si];
                if (di >= activeDrawsTotalCount) continue;
                if (bindlessActiveThisFrame)
                {
                    const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                        ? sceneDrawViews.drawToPacketIdxPtr[di]
                        : 0xFFFFFFFFu;
                    if (pktIdx == 0xFFFFFFFFu) continue;
                }
                const auto& draw = activeDrawsRef[di];
                const int actualArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                    ? 2
                    : (draw.useStaticArena ? 1 : 0);
                if (actualArena == 2 && !gpuSkinnedBuffersReady) continue;
                if (actualArena == 1 && !staticBuffersReady) continue;
                if (actualArena == 0 && !dynamicBuffersReady) continue;
                bool allActiveDynamic = true;
                for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
                {
                    if (!projSliceHasDynamicCasters[pi])
                    {
                        if (drawOverlapsProjectorFrustum(
                                draw, pktProjectorSpheres[pi], projPlanesAll[pi]))
                        {
                            projSliceHasDynamicCasters[pi] = true;
                        }
                        else
                        {
                            allActiveDynamic = false;
                        }
                    }
                }
                if (allActiveDynamic) break;
            }
        };
        scanProjDynamicList(sceneDrawViews.dynamicOpaqueShadowPtr, sceneDrawViews.dynamicOpaqueShadowCount);
        scanProjDynamicList(sceneDrawViews.dynamicMaskedShadowPtr, sceneDrawViews.dynamicMaskedShadowCount);

        for (U32 pi = 0u; pi < activeProjectorShadowCount; ++pi)
        {
            auto& meta = pendingProjShadowMeta[pi];
            U64 h = 0xCBF29CE484222325ull;
            h = mixHash64(h, projStaticSum[pi]);
            h = mixHash64(h, projStaticXor[pi]);
            h = mixHash64(
                h,
                (static_cast<U64>(meta.opaqueCasterCount) << 32u) | meta.maskedCasterCount);
            h = mixHash64(h, pbrAuthoredMask ? 1u : 0u);
            meta.castersHash = h;

            U64 mh = 0x84222325CBF29CE4ull;
            mh = mixHash64(mh, projMaskedTexSum[pi]);
            mh = mixHash64(mh, projMaskedTexXor[pi]);
            mh = mixHash64(mh, meta.maskedCasterCount);
            meta.maskedTexReadyHash = mh;

            const auto& cached = sStaticProjectorShadowCache.slices[pi];
            const bool maskedTexStableOrPaced =
                (cached.maskedTexReadyHash == meta.maskedTexReadyHash) ||
                (cached.lastBakeFrame != 0u &&
                 st.directPresentFrameSerial >= cached.lastBakeFrame &&
                 (st.directPresentFrameSerial - cached.lastBakeFrame) < 16u);
            const bool sliceHit =
                projCacheResourceMatches &&
                cached.valid &&
                (meta.staticArenaUploadedGen != 0u) &&
                (cached.staticArenaUploadedGen == meta.staticArenaUploadedGen) &&
                (cached.quantLinear3x3 == meta.quantLinear3x3) &&
                (cached.quantWorldCol3 == meta.quantWorldCol3) &&
                (cached.quantWorldSphere == meta.quantWorldSphere) &&
                (cached.opaqueCasterCount == meta.opaqueCasterCount) &&
                (cached.maskedCasterCount == meta.maskedCasterCount) &&
                (cached.castersHash == meta.castersHash) &&
                maskedTexStableOrPaced;
            if (sliceHit)
            {
                projSliceCacheHit[pi] = true;
            }
            else
            {
                projSliceCacheHit[pi] = false;
                pendingProjShadowSliceCommit[pi] = true;
            }
        }
    }
    }
} // namespace firedodo_d3d12_cutover
