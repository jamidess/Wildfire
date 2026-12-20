// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_alpha_water_ui.cpp
 * @brief DirectNativePresentRecorder water/alpha indirect planning & passes, DXR snapshot, and Direct UI layer (M3f).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_present_recorder_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"

namespace firedodo_d3d12_cutover
{
    void DirectNativePresentRecorder::recordPreAlphaHdrSnapshotIfNeeded(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        const DirectNativePreAlphaHdrSnapshotContext snapCtx{
            st, ng, preAlphaHdrSnapshotRecorded, worldRtv, dsv,
            wantDlssReactiveMask, hasSortedAlphaForReactive};
        recordDirectNativePreAlphaHdrSnapshotLocked(snapCtx, recList, ls);
    }

    void DirectNativePresentRecorder::recordWaveBWaterPrePassesOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        D3D12_CPU_DESCRIPTOR_HANDLE& outReadOnlyDsv) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        const DirectNativeWaterPreAlphaContext waterPreCtx{
            st, ng, waterExclInCommon, vpDesc, fullScissor, rasterViewProj,
            dedicatedWaterExclVbv, dedicatedWaterExclIbv, gpuSkinnedVbv, gpuRiggedIbv,
            staticVbv, staticIbv, dynamicVbv, dynamicIbv, pktWaterExclDraws, activeDrawsRef,
            sceneDrawViews.waterExclusionDrawIndicesPtr, sceneDrawViews.waterExclusionDrawIndicesCount,
            activeDrawsTotalCount, dsv, ebActiveThisFrame, needWaterExclusionMaskPass,
            hasWaterExclDrawsThisFrame, dedicatedWaterExclBuffersReady,
            gpuSkinnedBuffersReady, staticBuffersReady, dynamicBuffersReady};
        recordDirectNativeWaterPreAlphaAndExclusionLocked(waterPreCtx, recList, ls, outReadOnlyDsv);
    }

    void DirectNativePresentRecorder::restoreWaveBWaterDepthWriteOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        D3D12_RESOURCE_BARRIER depthToWrite = {};
        depthToWrite.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        depthToWrite.Transition.pResource = st.directPresentDepthD3D12;
        depthToWrite.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        depthToWrite.Transition.StateBefore =
            D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        depthToWrite.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        recList->ResourceBarrier(1u, &depthToWrite);
        ++ls.resourceBarrierCalls;
        ++ls.resourceTransitionsCount;
        recList->OMSetRenderTargets(1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &dsv);
    }

    void DirectNativePresentRecorder::recordOpaqueShoreDepthSnapshotOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        const DirectNativeCopyShoreDepthContext shoreCtx{
            st, rtv, worldRtv, dsv, zeroGlStartupOrDisconnected};
        recordDirectNativeCopyOpaqueShoreDepthLocked(shoreCtx, recList, ls);
    }

    bool DirectNativePresentRecorder::isEligibleMirrorGlassAlphaDraw(
        const D3D12NativeMeshDrawItem& alphaDraw,
        U32 cleanFlags) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        return planarMirrorTargetsReadyThisFrame && ng.bindlessMirrorGlassAlphaPso != nullptr &&
            alphaDraw.pipelineKind == 2u &&
            (alphaDraw.isPlanarMirrorReceiver || (cleanFlags & kMatFlagPlanarMirrorReceiver) != 0u) &&
            firedodoIsLegacySolidAlphaMirrorDraw(alphaDraw, cleanFlags) &&
            (cleanFlags & (128u | 2048u)) == 0u &&
            !alphaDraw.isParticle && !alphaDraw.isTerrain && !alphaDraw.isWater;
    }

    void DirectNativePresentRecorder::prepareWaterAndAlphaIndirectPlan()
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
    dedicatedWaterExclBuffersReady = false;
    dedicatedWaterExclVbv = {};
    dedicatedWaterExclIbv = {};
    hasWaterExclDrawsThisFrame =
        !pktWaterExclDraws.empty() || (sceneDrawViews.waterExclusionDrawIndicesCount > 0u);
    if (waterTargetsReadyThisFrame &&
        !pktWaterExclDraws.empty() &&
        !pktWaterExclVerts.empty() &&
        !pktWaterExclIndices.empty())
    {
        const U32 exclVbBytes = static_cast<U32>(
            pktWaterExclVerts.size() * sizeof(D3D12NativeSceneVertex));
        const U32 exclIbBytes = static_cast<U32>(
            pktWaterExclIndices.size() * sizeof(U32));
        if (exclVbBytes > 0u && exclIbBytes > 0u &&
            ensureWave2BMappedUploadBufferLocked(
                st.directPresentDevice,
                st,
                ng.waterExclusionVbUpload[slot],
                ng.waterExclusionVbMapped[slot],
                ng.waterExclusionVbCapBytes[slot],
                exclVbBytes) &&
            ensureWave2BMappedUploadBufferLocked(
                st.directPresentDevice,
                st,
                ng.waterExclusionIbUpload[slot],
                ng.waterExclusionIbMapped[slot],
                ng.waterExclusionIbCapBytes[slot],
                exclIbBytes) &&
            ng.waterExclusionVbMapped[slot] &&
            ng.waterExclusionIbMapped[slot])
        {
            std::memcpy(ng.waterExclusionVbMapped[slot], pktWaterExclVerts.data(), exclVbBytes);
            std::memcpy(ng.waterExclusionIbMapped[slot], pktWaterExclIndices.data(), exclIbBytes);
            dedicatedWaterExclVbv = {
                ng.waterExclusionVbUpload[slot]->GetGPUVirtualAddress(),
                exclVbBytes,
                sizeof(D3D12NativeSceneVertex)};
            dedicatedWaterExclIbv = {
                ng.waterExclusionIbUpload[slot]->GetGPUVirtualAddress(),
                exclIbBytes,
                DXGI_FORMAT_R32_UINT};
            dedicatedWaterExclBuffersReady = true;
            perf.dynamicBytesUploaded += exclVbBytes + exclIbBytes;
        }
    }
    hasWaterDrawsThisFrame =
        sceneDrawViews.waterDrawIndicesPtr != nullptr &&
        sceneDrawViews.waterDrawIndicesCount > 0u &&
        (bindlessActiveThisFrame ? (ng.bindlessWaterPso != nullptr) : (st.directPresentWaterPso != nullptr));
    ng.waterRtDrawnThisFrame = hasWaterDrawsThisFrame && bindlessActiveThisFrame;
    runWaveBWaterPrePasses =
        waterTargetsReadyThisFrame &&
        hasWaterDrawsThisFrame &&
        st.directPresentWorldHdrD3D12 != nullptr &&
        st.directPresentDepthD3D12 != nullptr &&
        ng.waterPreAlphaHdrD3D12 != nullptr &&
        ng.waterExclusionMaskD3D12 != nullptr &&
        ng.waterExclusionRtvHeap != nullptr;
    const bool waterExclAliased =
        ng.directTransientPool.isSlotAliased(
            firedodo_d3d12_render_graph::RgTransientSlot::WaterExclusion);
    needWaterExclusionMaskPass =
        runWaveBWaterPrePasses &&
        (waterExclAliased || hasWaterExclDrawsThisFrame || ng.waterExclusionMaskWasNonZero);
    if (runWaveBWaterPrePasses)
    {
        ng.waterExclusionMaskWasNonZero = (hasWaterExclDrawsThisFrame && ng.waterExclusionPso != nullptr);
    }
    waterExclInCommon.store(true, std::memory_order_relaxed);


    const U32 preWaterClipMode = frameCamUnderwater
        ? kFiredodoWaterClipModeKeepAboveWater
        : kFiredodoWaterClipModeKeepBelowWater;
    const U32 postWaterClipMode = frameCamUnderwater
        ? kFiredodoWaterClipModeKeepBelowWater
        : kFiredodoWaterClipModeKeepAboveWater;
    preWaterAlphaExtraFlags =
        firedodoPackBindlessWaterClipMode(preWaterClipMode) |
        (!frameCamUnderwater ? kBindlessPassFlagSuppressSubmergedFragFog : 0u);
    preWaterBodyDepthExtraFlags =
        kBindlessPassFlagPreWaterBodyDepthPass |
        firedodoPackBindlessWaterClipMode(preWaterClipMode);
    postWaterAlphaExtraFlags =
        firedodoPackBindlessWaterClipMode(postWaterClipMode);

    sAlphaIndirectCmds.clear();
    sAlphaIndirectRuns.clear();
    alphaIndPlan = AlphaIndirectFramePlan{};

    if (!ng.vrsSupportChecked || ng.vrsCheckedDevice != st.directPresentDevice)
    {
        ng.vrsCheckedDevice = st.directPresentDevice;
        ng.vrsSupportChecked = true;
        ng.vrsSupported = false;
        if (st.directPresentDevice)
        {
            const auto caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(st.directPresentDevice);
            if (caps.valid &&
                caps.variableShadingRateTier >= static_cast<U32>(D3D12_VARIABLE_SHADING_RATE_TIER_1))
            {
                ng.vrsSupported = true;
            }
        }
    }
    bool alphaVrsSupportedThisFrame = false;
    if (ng.vrsSupported &&
        pktSettings.renderNativeVrs &&
        !pktSettings.renderDirectXRaytracing &&
        !pktSettings.renderDlssRayReconstruction &&
        !frameSnapshotFlag &&
        !frameCubeSnapshotFlag &&
        cmdList)
    {
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList5> cl5Check;
        alphaVrsSupportedThisFrame =
            SUCCEEDED(cmdList->QueryInterface(IID_PPV_ARGS(&cl5Check))) && (cl5Check != nullptr);
    }

    if (alphaIndirectEnabledThisFrame &&
        bindlessActiveThisFrame &&
        !zeroGlStartupOrDisconnected &&
        ng.bindlessIndirectCmdSig != nullptr &&
        st.directPresentDevice != nullptr)
    {
        auto pushAlphaIndirectDraw = [&](
            AlphaIndirectSubPass subPass,
            U32 di,
            U32 wantPassMode,
            U32 extraPassFlags,
            ID3D12PipelineState* wantPso,
            bool vrsCoarse,
            bool isWboitRun = false,
            const D3D12_RECT* wboitScissor = nullptr) noexcept -> bool
        {
            if (!wantPso || di >= activeDrawsTotalCount) return false;
            const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                ? sceneDrawViews.drawToPacketIdxPtr[di]
                : 0xFFFFFFFFu;
            if (pktIdx == 0xFFFFFFFFu) return false;
            const auto& draw = activeDrawsRef[di];
            const bool isGpuSkinnedItem = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
            const int wantArena = isGpuSkinnedItem ? 2 : (draw.useStaticArena ? 1 : 0);
            if (wantArena == 2 && !gpuSkinnedBuffersReady) return false;
            if (wantArena == 1 && !staticBuffersReady) return false;
            if (wantArena == 0 && !dynamicBuffersReady) return false;

            const U32 wantModeFlags = makeBindlessPassModeFlags(wantPassMode) | extraPassFlags;
            const U32 cmdIdx = static_cast<U32>(sAlphaIndirectCmds.size());
            sAlphaIndirectCmds.push_back(FiredodoGpuIndirectDrawCmd{
                pktIdx,
                draw.indexCount,
                1u,
                draw.firstIndex,
                draw.baseVertex,
                0u});
            const bool hasValidSc =
                isWboitRun && wboitScissor != nullptr &&
                wboitScissor->left < wboitScissor->right &&
                wboitScissor->top < wboitScissor->bottom;
            if (!sAlphaIndirectRuns.empty())
            {
                auto& prevRun = sAlphaIndirectRuns.back();
                if (prevRun.subPass == subPass &&
                    prevRun.pso == wantPso &&
                    prevRun.arena == wantArena &&
                    prevRun.modeFlags == wantModeFlags &&
                    prevRun.vrsCoarse == vrsCoarse &&
                    prevRun.isWboitRun == isWboitRun)
                {
                    ++prevRun.cmdCount;
                    if (isWboitRun)
                    {
                        if (prevRun.hasWboitScissor && hasValidSc)
                        {
                            prevRun.wboitScissor.left = std::min(prevRun.wboitScissor.left, wboitScissor->left);
                            prevRun.wboitScissor.top = std::min(prevRun.wboitScissor.top, wboitScissor->top);
                            prevRun.wboitScissor.right = std::max(prevRun.wboitScissor.right, wboitScissor->right);
                            prevRun.wboitScissor.bottom = std::max(prevRun.wboitScissor.bottom, wboitScissor->bottom);
                        }
                        else
                        {
                            prevRun.hasWboitScissor = false;
                        }
                    }
                }
                else
                {
                    sAlphaIndirectRuns.push_back(AlphaIndirectRun{
                        subPass, cmdIdx, 1u, wantPso, wantArena, wantModeFlags, vrsCoarse, isWboitRun,
                        hasValidSc, hasValidSc ? *wboitScissor : D3D12_RECT{0, 0, 0, 0}});
                }
            }
            else
            {
                sAlphaIndirectRuns.push_back(AlphaIndirectRun{
                    subPass, cmdIdx, 1u, wantPso, wantArena, wantModeFlags, vrsCoarse, isWboitRun,
                    hasValidSc, hasValidSc ? *wboitScissor : D3D12_RECT{0, 0, 0, 0}});
            }
            if (vrsCoarse) ++alphaIndPlan.vrs2x2Draws;
            if (draw.useStaticArena || isGpuSkinnedItem) ++alphaIndPlan.staticArenaDraws;
            else ++alphaIndPlan.dynamicArenaDraws;
            return true;
        };

        auto appendResolvedAlphaSlice = [&](
            AlphaIndirectSubPass subPass,
            const AlphaSortEntry* alphaSlicePtr,
            std::size_t nAlpha,
            U32 extraPassFlags) noexcept
        {
            if (!ng.bindlessAlphaPso || !alphaSlicePtr || nAlpha == 0u) return;
            const bool riggedAlphaOrdered = riggedAlphaOrderedTrialEnabled();
            const bool canRunTwoPassRiggedHair =
                (ng.bindlessRiggedAlphaCorePso != nullptr || ng.bindlessAlphaDepthPrepassPso != nullptr);
            U32 riggedWboitBatches = 0u;
            for (std::size_t ai = 0u; ai < nAlpha;)
            {
                const auto& entry = alphaSlicePtr[ai];
                if (entry.di >= activeDrawsTotalCount)
                {
                    ++ai;
                    continue;
                }
                const auto& alphaDraw = activeDrawsRef[entry.di];
                const U32 cleanFlags = alphaDraw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                const bool isMirrorGlassAlpha = isEligibleMirrorGlassAlphaDraw(alphaDraw, cleanFlags);
                if (wboitActiveThisFrame && firedodoIsEligibleWboitDraw(alphaDraw, isMirrorGlassAlpha))
                {
                    ++ai;
                    continue;
                }
                const bool isParticleOrCustomBlendAlpha =
                    (alphaDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha) ||
                    ((alphaDraw.materialFlags & (kClassicMatFlagParticleDraw | kMatFlagParticleDraw)) != 0u);
                const bool wantVrsCoarse =
                    alphaVrsSupportedThisFrame &&
                    ((entry.distSq > 144.0f) ||
                     (alphaDraw.isProxyPerVertexMaterial && entry.distSq > 25.0f) ||
                     (isParticleOrCustomBlendAlpha && entry.distSq > 25.0f)) &&
                    !alphaDraw.isWater &&
                    !isMirrorGlassAlpha;

                if (alphaDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha)
                {
                    ID3D12PipelineState* customBlendPso = ng.bindlessAlphaPso;
                    if (alphaDraw.blendMode == kFiredodoBlendAdditiveSrcAlpha &&
                        ng.bindlessAlphaAdditiveSrcAlphaPso)
                    {
                        customBlendPso = ng.bindlessAlphaAdditiveSrcAlphaPso;
                    }
                    else if (alphaDraw.blendMode == kFiredodoBlendAdditiveOneOne &&
                             ng.bindlessAlphaAdditiveOneOnePso)
                    {
                        customBlendPso = ng.bindlessAlphaAdditiveOneOnePso;
                    }
                    else if (alphaDraw.blendMode == kFiredodoBlendModulateDestColor &&
                             ng.bindlessAlphaModulatePso)
                    {
                        customBlendPso = ng.bindlessAlphaModulatePso;
                    }
                    if (pushAlphaIndirectDraw(subPass, entry.di, 4u, extraPassFlags, customBlendPso, wantVrsCoarse))
                    {
                        ++alphaIndPlan.additiveAlphaDraws;
                    }
                    ++ai;
                    continue;
                }

                if (riggedAlphaWboitActiveThisFrame &&
                    ng.bindlessWboitPso != nullptr &&
                    firedodoIsEligibleScopedRiggedWboitDraw(
                        alphaDraw, isMirrorGlassAlpha, entry.distSq, riggedWboitBatches))
                {
                    static std::array<std::vector<U32>, 3> sScopedRiggedWboitArenaDis;
                    static std::vector<U32> sScopedRiggedWboitBracketDis;
                    for (auto& bucket : sScopedRiggedWboitArenaDis) bucket.clear();
                    sScopedRiggedWboitBracketDis.clear();
                    std::size_t groupEnd = ai;
                    while (groupEnd < nAlpha)
                    {
                        const auto& gEntry = alphaSlicePtr[groupEnd];
                        if (gEntry.di >= activeDrawsTotalCount)
                        {
                            ++groupEnd;
                            continue;
                        }
                        const auto& gDraw = activeDrawsRef[gEntry.di];
                        const U32 gCleanFlags = gDraw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                        const bool gIsMirror = isEligibleMirrorGlassAlphaDraw(gDraw, gCleanFlags);
                        if (!firedodoIsEligibleScopedRiggedWboitDraw(
                                gDraw, gIsMirror, gEntry.distSq, riggedWboitBatches))
                        {
                            break;
                        }
                        const bool gIsGpuSkinned = (gDraw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                        const int gArena = gIsGpuSkinned ? 2 : (gDraw.useStaticArena ? 1 : 0);
                        sScopedRiggedWboitArenaDis[static_cast<std::size_t>(gArena)].push_back(gEntry.di);
                        sScopedRiggedWboitBracketDis.push_back(gEntry.di);
                        ++groupEnd;
                    }
                    const D3D12_RECT bracketScissor = firedodoComputeScopedWboitScissorRect(
                        activeDrawsRef.data(),
                        activeDrawsTotalCount,
                        sScopedRiggedWboitBracketDis.data(),
                        sScopedRiggedWboitBracketDis.size(),
                        pktViewProjMatrix,
                        vpDesc,
                        fullScissor);
                    static constexpr int kRiggedWboitArenaOrder[3] = {2, 1, 0};
                    bool pushedAny = false;
                    for (int arenaIdx : kRiggedWboitArenaOrder)
                    {
                        for (U32 gDi : sScopedRiggedWboitArenaDis[static_cast<std::size_t>(arenaIdx)])
                        {
                            if (pushAlphaIndirectDraw(
                                    subPass, gDi, 4u, extraPassFlags, ng.bindlessWboitPso, false, true, &bracketScissor))
                            {
                                ++alphaIndPlan.riggedAlphaWboitDraws;
                                pushedAny = true;
                            }
                        }
                    }
                    if (pushedAny)
                    {
                        ++riggedWboitBatches;
                    }
                    ai = groupEnd;
                    continue;
                }

                if (canRunTwoPassRiggedHair && (alphaDraw.materialFlags & 128u) != 0u)
                {
                    if (entry.distSq <= 196.0f)
                    {
                        if (riggedAlphaOrdered)
                        {
                            const bool geomRigged = ng.bindlessRiggedPbrGeometricAlphaPso &&
                                alphaDraw.pipelineKind == 2u &&
                                (cleanFlags & (32u | 128u)) == (32u | 128u);
                            ID3D12PipelineState* ordPso = geomRigged
                                ? ng.bindlessRiggedPbrGeometricAlphaPso
                                : (ng.bindlessAlphaDepthPrepassPso
                                       ? ng.bindlessAlphaDepthPrepassPso
                                       : ng.bindlessAlphaPso);
                            if (pushAlphaIndirectDraw(subPass, entry.di, 4u, extraPassFlags, ordPso, wantVrsCoarse))
                            {
                                if (geomRigged) ++alphaIndPlan.riggedPbrGeometricAlphaDraws;
                                ++alphaIndPlan.riggedAlphaOrderedDraws;
                            }
                            ++ai;
                            continue;
                        }
                        std::size_t groupEnd = ai + 1u;
                        const U32 groupAvatarId = entry.riggedAvatarId;
                        const U32 groupDrawId = entry.drawId;
                        const float groupTx = alphaDraw.worldMatrixCamRel[3];
                        const float groupTy = alphaDraw.worldMatrixCamRel[7];
                        const float groupTz = alphaDraw.worldMatrixCamRel[11];
                        while (groupEnd < nAlpha)
                        {
                            const auto& nextEntry = alphaSlicePtr[groupEnd];
                            if (nextEntry.di >= activeDrawsTotalCount || nextEntry.distSq > 196.0f)
                            {
                                break;
                            }
                            const auto& nextDraw = activeDrawsRef[nextEntry.di];
                            if (nextDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                                (nextDraw.materialFlags & 128u) == 0u)
                            {
                                break;
                            }
                            bool sameAvatar = false;
                            if (groupAvatarId != 0u || nextEntry.riggedAvatarId != 0u)
                            {
                                sameAvatar = (nextEntry.riggedAvatarId == groupAvatarId);
                            }
                            else
                            {
                                const bool sameDrawId = (groupDrawId != 0u && nextEntry.drawId == groupDrawId);
                                const bool sameMatrixPos =
                                    std::fabs(nextDraw.worldMatrixCamRel[3] - groupTx) < 1e-4f &&
                                    std::fabs(nextDraw.worldMatrixCamRel[7] - groupTy) < 1e-4f &&
                                    std::fabs(nextDraw.worldMatrixCamRel[11] - groupTz) < 1e-4f &&
                                    std::fabs(nextEntry.distSq - entry.distSq) <= 0.16f;
                                sameAvatar = (sameDrawId || sameMatrixPos);
                            }
                            if (!sameAvatar)
                            {
                                break;
                            }
                            ++groupEnd;
                        }
                        ID3D12PipelineState* corePso = ng.bindlessRiggedAlphaCorePso
                            ? ng.bindlessRiggedAlphaCorePso
                            : ng.bindlessAlphaDepthPrepassPso;
                        ID3D12PipelineState* fringePso = ng.bindlessRiggedAlphaFringePso
                            ? ng.bindlessRiggedAlphaFringePso
                            : ng.bindlessAlphaPso;
                        for (std::size_t gi = ai; gi < groupEnd; ++gi)
                        {
                            const auto& gEntry = alphaSlicePtr[gi];
                            if (activeDrawsRef[gEntry.di].baseColor[3] < 0.97f)
                            {
                                continue;
                            }
                            const bool gVrs = alphaVrsSupportedThisFrame &&
                                (gEntry.distSq > 144.0f) &&
                                !activeDrawsRef[gEntry.di].isWater;
                            if (pushAlphaIndirectDraw(subPass, gEntry.di, 5u, extraPassFlags, corePso, gVrs))
                            {
                                ++alphaIndPlan.riggedAlphaTwoPassDraws;
                            }
                        }
                        for (std::size_t gi = ai; gi < groupEnd; ++gi)
                        {
                            const auto& gEntry = alphaSlicePtr[gi];
                            const bool gVrs = alphaVrsSupportedThisFrame &&
                                (gEntry.distSq > 144.0f) &&
                                !activeDrawsRef[gEntry.di].isWater;
                            (void)pushAlphaIndirectDraw(subPass, gEntry.di, 6u, extraPassFlags, fringePso, gVrs);
                        }
                        ai = groupEnd;
                        continue;
                    }
                    ++alphaIndPlan.twoPassSkippedDraws;
                }

                const bool geomAlpha = ng.bindlessPbrGeometricAlphaPso &&
                    alphaDraw.pipelineKind == 2u &&
                    (cleanFlags & (32u | 128u)) == 32u;
                const bool isParticleOrDebugOverlay =
                    (alphaDraw.materialFlags & (kClassicMatFlagParticleDraw | kMatFlagParticleDraw |
                                                kMatFlagDebugAlphaRed | kMatFlagDebugAlphaBlue | kMatFlagWorldHighlight)) != 0u;
                const bool pbrSidedAlpha =
                    (cleanFlags & (32u | 128u | kPbrSingleSidedBlend)) == (32u | kPbrSingleSidedBlend);
                const bool legacyStaticSidedAlpha =
                    ng.opaqueBackCullActive &&
                    alphaDraw.useStaticArena &&
                    !alphaDraw.isWater &&
                    !alphaDraw.opaqueDoubleSidedOrMirrored &&
                    !isParticleOrDebugOverlay &&
                    (cleanFlags & (32u | 128u)) == 0u;
                const bool sidedAlpha = ng.bindlessPbrAlphaBackCullPso &&
                    alphaDraw.pipelineKind == 2u &&
                    (pbrSidedAlpha || legacyStaticSidedAlpha);
                ID3D12PipelineState* alphaPso = isMirrorGlassAlpha
                    ? ng.bindlessMirrorGlassAlphaPso
                    : (sidedAlpha
                        ? ng.bindlessPbrAlphaBackCullPso
                        : (geomAlpha ? ng.bindlessPbrGeometricAlphaPso : ng.bindlessAlphaPso));
                if (pushAlphaIndirectDraw(subPass, entry.di, 4u, extraPassFlags, alphaPso, wantVrsCoarse))
                {
                    if (geomAlpha) ++alphaIndPlan.pbrGeometricAlphaDraws;
                    if (pbrSidedAlpha && sidedAlpha) ++alphaIndPlan.pbrAlphaSidednessDraws;
                }
                ++ai;
            }
        };

        auto appendWboitIndirectSlice = [&](
            AlphaIndirectSubPass wboitSubPass,
            const AlphaSortEntry* alphaSlicePtr,
            std::size_t nAlpha,
            U32 extraPassFlags) noexcept
        {
            if (!wboitActiveThisFrame || !ng.bindlessWboitPso || !alphaSlicePtr || nAlpha == 0u) return;
            static std::array<std::vector<U32>, 3> sWboitArenaDis;
            for (auto& bucket : sWboitArenaDis) bucket.clear();
            for (std::size_t ai = 0u; ai < nAlpha; ++ai)
            {
                const auto& entry = alphaSlicePtr[ai];
                if (entry.di >= activeDrawsTotalCount) continue;
                const auto& alphaDraw = activeDrawsRef[entry.di];
                const U32 cleanFlags = alphaDraw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                const bool isMirrorGlassAlpha = isEligibleMirrorGlassAlphaDraw(alphaDraw, cleanFlags);
                if (!firedodoIsEligibleWboitDraw(alphaDraw, isMirrorGlassAlpha))
                {
                    continue;
                }
                const bool isGpuSkinnedItem = (alphaDraw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                const int wantArena = isGpuSkinnedItem ? 2 : (alphaDraw.useStaticArena ? 1 : 0);
                sWboitArenaDis[static_cast<std::size_t>(wantArena)].push_back(entry.di);
            }
            static constexpr int kArenaOrder[3] = {1, 2, 0};
            for (int arenaIdx : kArenaOrder)
            {
                for (U32 di : sWboitArenaDis[static_cast<std::size_t>(arenaIdx)])
                {
                    (void)pushAlphaIndirectDraw(wboitSubPass, di, 4u, extraPassFlags, ng.bindlessWboitPso, false);
                }
            }
        };

        auto recordSubPassRange = [&](AlphaIndirectSubPass sp, auto&& fn) noexcept {
            const std::size_t idx = static_cast<std::size_t>(sp);
            alphaIndPlan.subPassRunBegin[idx] = static_cast<U32>(sAlphaIndirectRuns.size());
            fn();
            alphaIndPlan.subPassRunEnd[idx] = static_cast<U32>(sAlphaIndirectRuns.size());
        };

        if (runWaveBWaterPrePasses)
        {
            if (wboitActiveThisFrame)
            {
                recordSubPassRange(AlphaIndirectSubPass::PreWaterWboit, [&]() noexcept {
                    appendWboitIndirectSlice(
                        AlphaIndirectSubPass::PreWaterWboit,
                        sceneDrawViews.preWaterAlphaPtr,
                        sceneDrawViews.preWaterAlphaCount,
                        preWaterAlphaExtraFlags);
                });
            }
            recordSubPassRange(AlphaIndirectSubPass::PreWaterAlpha, [&]() noexcept {
                appendResolvedAlphaSlice(
                    AlphaIndirectSubPass::PreWaterAlpha,
                    sceneDrawViews.preWaterAlphaPtr,
                    sceneDrawViews.preWaterAlphaCount,
                    preWaterAlphaExtraFlags);
            });
            recordSubPassRange(AlphaIndirectSubPass::PreWaterBodyDepth, [&]() noexcept {
                if (st.bindlessPreWaterAlphaDepthPso &&
                    sceneDrawViews.preWaterAlphaPtr &&
                    sceneDrawViews.preWaterAlphaCount > 0u)
                {
                    for (std::size_t ai = 0u; ai < sceneDrawViews.preWaterAlphaCount; ++ai)
                    {
                        const U32 di = sceneDrawViews.preWaterAlphaPtr[ai].di;
                        if (di >= activeDrawsTotalCount) continue;
                        const auto& alphaDraw = activeDrawsRef[di];
                        if (!alphaDraw.allowPreWaterBodyDepthWrite ||
                            alphaDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                            alphaDraw.isParticle ||
                            (alphaDraw.materialFlags & kMatFlagParticleDraw) != 0u)
                        {
                            continue;
                        }
                        if (pushAlphaIndirectDraw(
                                AlphaIndirectSubPass::PreWaterBodyDepth,
                                di,
                                4u,
                                preWaterBodyDepthExtraFlags,
                                st.bindlessPreWaterAlphaDepthPso,
                                false))
                        {
                            ++alphaIndPlan.preWaterBodyDepthDraws;
                        }
                    }
                }
            });
        }

        recordSubPassRange(AlphaIndirectSubPass::Water, [&]() noexcept {
            if (ng.bindlessWaterPso && sceneDrawViews.waterDrawIndicesPtr)
            {
                for (std::size_t wi = 0u; wi < sceneDrawViews.waterDrawIndicesCount; ++wi)
                {
                    (void)pushAlphaIndirectDraw(
                        AlphaIndirectSubPass::Water,
                        sceneDrawViews.waterDrawIndicesPtr[wi],
                        3u,
                        0u,
                        ng.bindlessWaterPso,
                        false);
                }
            }
        });

        if (wboitActiveThisFrame)
        {
            recordSubPassRange(AlphaIndirectSubPass::PostWaterWboit, [&]() noexcept {
                appendWboitIndirectSlice(
                    AlphaIndirectSubPass::PostWaterWboit,
                    sceneDrawViews.postWaterAlphaPtr,
                    sceneDrawViews.postWaterAlphaCount,
                    runWaveBWaterPrePasses ? postWaterAlphaExtraFlags : 0u);
            });
        }

        recordSubPassRange(AlphaIndirectSubPass::PostWaterAlpha, [&]() noexcept {
            appendResolvedAlphaSlice(
                AlphaIndirectSubPass::PostWaterAlpha,
                sceneDrawViews.postWaterAlphaPtr,
                sceneDrawViews.postWaterAlphaCount,
                runWaveBWaterPrePasses ? postWaterAlphaExtraFlags : 0u);
        });

        const U32 totalCmds = static_cast<U32>(sAlphaIndirectCmds.size());
        const U32 totalRuns = static_cast<U32>(sAlphaIndirectRuns.size());
        if (totalCmds == 0u)
        {
            alphaIndPlan.ready = true;
        }
        else if (ensureAlphaIndirectArgsBuffersLocked(
                     st.directPresentDevice, st, ng, slot, totalCmds))
        {
            const U64 copyBytes64 = static_cast<U64>(totalCmds) * sizeof(FiredodoGpuIndirectDrawCmd);
            if (copyBytes64 <= ng.alphaIndirectArgsUploadCapBytes[slot] &&
                copyBytes64 <= ng.alphaIndirectArgsDefaultCapBytes)
            {
                const U32 copyBytes = static_cast<U32>(copyBytes64);
                std::memcpy(
                    ng.alphaIndirectArgsUploadMapped[slot],
                    sAlphaIndirectCmds.data(),
                    copyBytes);
                perf.dynamicBytesUploaded += copyBytes;
                alphaIndPlan.ready = true;
                alphaIndPlan.totalDraws = totalCmds;
                alphaIndPlan.totalRuns = totalRuns;
                alphaIndPlan.copyBytes = copyBytes;
            }
        }
        if (!alphaIndPlan.ready)
        {
            sAlphaIndirectCmds.clear();
            sAlphaIndirectRuns.clear();
            alphaIndPlan = AlphaIndirectFramePlan{};
        }
    }
    }

    void DirectNativePresentRecorder::recordWaterAndAlphaOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        bool freshWorkerCmdList) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        if (bindlessActiveThisFrame)
        {
            U32 curModeFlags = makeBindlessPassModeFlags(4u);
            ID3D12PipelineState* curBlPso = nullptr;
            int curBlArena = -1;
            bool alphaVrsCoarseActive = false;
            Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList5> alphaVrsCl5;
            if (alphaIndPlan.ready && alphaIndPlan.vrs2x2Draws > 0u)
            {
                (void)recList->QueryInterface(IID_PPV_ARGS(&alphaVrsCl5));
            }
            auto setAlphaVrsRate = [&](bool enableCoarse) noexcept {
                if (!alphaVrsCl5 || enableCoarse == alphaVrsCoarseActive) return;
                const D3D12_SHADING_RATE_COMBINER comb[2] = {
                    D3D12_SHADING_RATE_COMBINER_PASSTHROUGH,
                    D3D12_SHADING_RATE_COMBINER_PASSTHROUGH};
                alphaVrsCl5->RSSetShadingRate(
                    enableCoarse ? D3D12_SHADING_RATE_2X2 : D3D12_SHADING_RATE_1X1,
                    comb);
                alphaVrsCoarseActive = enableCoarse;
            };

            const bool useAlphaIndirectNow =
                alphaIndPlan.ready &&
                (alphaIndPlan.totalDraws == 0u ||
                 (ng.bindlessIndirectCmdSig != nullptr &&
                  ng.alphaIndirectArgsDefault != nullptr &&
                  ng.alphaIndirectArgsUpload[slot] != nullptr &&
                  alphaIndPlan.copyBytes > 0u &&
                  alphaIndPlan.copyBytes <= ng.alphaIndirectArgsDefaultCapBytes));

            auto makeBufTransition = [](
                ID3D12Resource* res,
                D3D12_RESOURCE_STATES before,
                D3D12_RESOURCE_STATES after) noexcept -> D3D12_RESOURCE_BARRIER
            {
                D3D12_RESOURCE_BARRIER b = {};
                b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                b.Transition.pResource = res;
                b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                b.Transition.StateBefore = before;
                b.Transition.StateAfter = after;
                return b;
            };

            if (useAlphaIndirectNow && alphaIndPlan.totalDraws > 0u)
            {
                auto runAlphaIndCopy = [&](ID3D12GraphicsCommandList* cl) noexcept {
                    cl->CopyBufferRegion(
                        ng.alphaIndirectArgsDefault,
                        0u,
                        ng.alphaIndirectArgsUpload[slot],
                        0u,
                        alphaIndPlan.copyBytes);
                };
                if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
                {
                    using namespace firedodo_d3d12_render_graph;
                    static thread_local FiredodoRenderGraph sAlphaIndRg{};
                    sAlphaIndRg.reset();

                    RgResourceDesc argDesc{};
                    argDesc.name = "AlphaIndirectArgsBuf";
                    argDesc.kind = RgResourceKind::Buffer;
                    argDesc.resource = ng.alphaIndirectArgsDefault;
                    argDesc.initialAccess = RgResourceAccess::Common;
                    argDesc.finalAccess = RgResourceAccess::IndirectArg;
                    argDesc.isPersistentHistory = true;
                    argDesc.isAliasEligible = false;
                    const std::uint32_t rArgs = sAlphaIndRg.declareResource(argDesc);

                    const RgPassAccess copyAcc[1] = {{rArgs, RgResourceAccess::CopyDst}};
                    const RgPassAccess indAcc[1] = {{rArgs, RgResourceAccess::IndirectArg}};
                    auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                        (*static_cast<decltype(&runAlphaIndCopy)>(raw))(cl);
                    };
                    const std::uint32_t pCopy = sAlphaIndRg.addPass(
                        "Main_AlphaIndirectArgsUpload", RgQueueKind::Direct, copyAcc, 1u, tramp, &runAlphaIndCopy);
                    const std::uint32_t pInd = sAlphaIndRg.addPass(
                        "Main_AlphaIndirectArgsToIndirect", RgQueueKind::Direct, indAcc, 1u, nullptr, nullptr);
                    sAlphaIndRg.addDependency(pCopy, pInd);
                    if (sAlphaIndRg.compile(false))
                    {
                        sAlphaIndRg.execute(
                            recList, false,
                            &ls.resourceBarrierCalls,
                            &ls.resourceTransitionsCount);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgAlphaWaterExec.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                    }
                }
                else
                {
                    const D3D12_RESOURCE_BARRIER toCopyDest = makeBufTransition(
                        ng.alphaIndirectArgsDefault,
                        D3D12_RESOURCE_STATE_COMMON,
                        D3D12_RESOURCE_STATE_COPY_DEST);
                    recList->ResourceBarrier(1u, &toCopyDest);
                    runAlphaIndCopy(recList);
                    const D3D12_RESOURCE_BARRIER toIndArg = makeBufTransition(
                        ng.alphaIndirectArgsDefault,
                        D3D12_RESOURCE_STATE_COPY_DEST,
                        D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
                    recList->ResourceBarrier(1u, &toIndArg);
                    ls.resourceBarrierCalls += 2u;
                    ls.resourceTransitionsCount += 2u;
                }
            }

            bindBindlessGraphicsSceneState(recList, 4u, true);

            auto runScopedWboitBracket = [&](
                const wchar_t* pixLabel,
                const D3D12_RECT* scissorPtr,
                auto&& emitGatherDraws) noexcept {
                if (!ng.bindlessWboitPso || !ng.wboitResolveRootSig || !ng.wboitResolvePso ||
                    !ng.wboitAccumD3D12 || !ng.wboitRevealD3D12 || !ng.wboitRtvHeap)
                {
                    return;
                }
                D3D12ScopedPixEvent pixWboit(recList, pixLabel);
                setAlphaVrsRate(false);
                const D3D12_RECT& wboitSc =
                    (scissorPtr &&
                     scissorPtr->left >= fullScissor.left &&
                     scissorPtr->top >= fullScissor.top &&
                     scissorPtr->right <= fullScissor.right &&
                     scissorPtr->bottom <= fullScissor.bottom &&
                     scissorPtr->left < scissorPtr->right &&
                     scissorPtr->top < scissorPtr->bottom)
                        ? *scissorPtr
                        : fullScissor;
                const bool useTightScissor =
                    (wboitSc.left != fullScissor.left || wboitSc.top != fullScissor.top ||
                     wboitSc.right != fullScissor.right || wboitSc.bottom != fullScissor.bottom);

                D3D12_RESOURCE_BARRIER depthReadBar = makeBufTransition(
                    st.directPresentDepthD3D12,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE,
                    D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                recList->ResourceBarrier(1u, &depthReadBar);
                ++ls.resourceBarrierCalls;
                ++ls.resourceTransitionsCount;
                ng.directTransientPool.activateForPass(
                    recList,
                    firedodo_d3d12_render_graph::RgTransientSlot::WboitAccum,
                    firedodo_d3d12_render_graph::RgResourceAccess::RenderTarget,
                    firedodo_d3d12_render_graph::RgQueueKind::Direct,
                    ebActiveThisFrame,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                ng.directTransientPool.activateForPass(
                    recList,
                    firedodo_d3d12_render_graph::RgTransientSlot::WboitReveal,
                    firedodo_d3d12_render_graph::RgResourceAccess::RenderTarget,
                    firedodo_d3d12_render_graph::RgQueueKind::Direct,
                    ebActiveThisFrame,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);

                D3D12_CPU_DESCRIPTOR_HANDLE wboitRtvs[2] = {};
                const D3D12_CPU_DESCRIPTOR_HANDLE rtvBase =
                    ng.wboitRtvHeap->GetCPUDescriptorHandleForHeapStart();
                wboitRtvs[0] = rtvBase;
                wboitRtvs[1].ptr = rtvBase.ptr + static_cast<SIZE_T>(ng.wboitRtvStride);
                static constexpr float kZeroAccumClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                static constexpr float kOneRevealClear[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                recList->ClearRenderTargetView(
                    wboitRtvs[0], kZeroAccumClear, useTightScissor ? 1u : 0u, useTightScissor ? &wboitSc : nullptr);
                recList->ClearRenderTargetView(
                    wboitRtvs[1], kOneRevealClear, useTightScissor ? 1u : 0u, useTightScissor ? &wboitSc : nullptr);

                D3D12_CPU_DESCRIPTOR_HANDLE roDsv = dsv;
                roDsv.ptr += static_cast<SIZE_T>(6u) * st.directPresentDsvDescriptorSize;
                recList->OMSetRenderTargets(2u, wboitRtvs, FALSE, &roDsv);
                recList->RSSetViewports(1u, &vpDesc);
                recList->RSSetScissorRects(1u, &wboitSc);

                emitGatherDraws();
                setAlphaVrsRate(false);

                D3D12_RESOURCE_BARRIER depthWriteBar = makeBufTransition(
                    st.directPresentDepthD3D12,
                    D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE);
                recList->ResourceBarrier(1u, &depthWriteBar);
                ++ls.resourceBarrierCalls;
                ++ls.resourceTransitionsCount;
                ng.directTransientPool.transitionSlot(
                    recList,
                    firedodo_d3d12_render_graph::RgTransientSlot::WboitAccum,
                    firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadPS,
                    firedodo_d3d12_render_graph::RgQueueKind::Direct,
                    ebActiveThisFrame,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                ng.directTransientPool.transitionSlot(
                    recList,
                    firedodo_d3d12_render_graph::RgTransientSlot::WboitReveal,
                    firedodo_d3d12_render_graph::RgResourceAccess::ShaderReadPS,
                    firedodo_d3d12_render_graph::RgQueueKind::Direct,
                    ebActiveThisFrame,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);

                D3D12_CPU_DESCRIPTOR_HANDLE targetHdrRtv = zeroGlStartupOrDisconnected ? rtv : worldRtv;
                recList->OMSetRenderTargets(1u, &targetHdrRtv, FALSE, nullptr);
                recList->RSSetViewports(1u, &vpDesc);
                recList->RSSetScissorRects(1u, &wboitSc);
                recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                recList->SetGraphicsRootSignature(ng.wboitResolveRootSig);
                recList->SetPipelineState(ng.wboitResolvePso);
                ++ls.psoSwitchCount;
                const D3D12_GPU_DESCRIPTOR_HANDLE resolveSrvTable = unifiedSvGpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kWboitResolveSrvOffset,
                    0u);
                recList->SetGraphicsRootDescriptorTable(0u, resolveSrvTable);
                const U32 optDepthSlot = slot * kDirectNativeSrvHeapDescriptors + kDirectNativeAlphaOpticalDepthUavSlot;
                D3D12_GPU_DESCRIPTOR_HANDLE optDepthGpu = st.directPresentSrvHeap->GetGPUDescriptorHandleForHeapStart();
                optDepthGpu.ptr += static_cast<UINT64>(optDepthSlot) * st.directPresentSrvDescriptorSize;
                recList->SetGraphicsRootDescriptorTable(1u, optDepthGpu);
                const U32 enableOptDepth = ng.alphaOpticalDepthValidThisFrame ? 1u : 0u;
                recList->SetGraphicsRoot32BitConstants(2u, 1u, &enableOptDepth, 0u);
                recList->DrawInstanced(3u, 1u, 0u, 0u);
                ++ls.threeDDrawCalls;
                ng.directTransientPool.transitionSlot(
                    recList,
                    firedodo_d3d12_render_graph::RgTransientSlot::WboitAccum,
                    firedodo_d3d12_render_graph::RgResourceAccess::Common,
                    firedodo_d3d12_render_graph::RgQueueKind::Direct,
                    ebActiveThisFrame,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);
                ng.directTransientPool.transitionSlot(
                    recList,
                    firedodo_d3d12_render_graph::RgTransientSlot::WboitReveal,
                    firedodo_d3d12_render_graph::RgResourceAccess::Common,
                    firedodo_d3d12_render_graph::RgQueueKind::Direct,
                    ebActiveThisFrame,
                    &ls.resourceBarrierCalls,
                    &ls.resourceTransitionsCount);

                bindBindlessGraphicsSceneState(recList, 4u, true);
                recList->OMSetRenderTargets(1u, &targetHdrRtv, FALSE, &dsv);
                recList->RSSetViewports(1u, &vpDesc);
                recList->RSSetScissorRects(1u, &fullScissor);
                curModeFlags = makeBindlessPassModeFlags(4u);
                curBlPso = nullptr;
                curBlArena = -1;
            };

            auto emitAlphaIndirectRunRange = [&](U32 rangeBeg, U32 rangeEnd) noexcept {
                for (U32 ri = rangeBeg; ri < rangeEnd; ++ri)
                {
                    const auto& run = sAlphaIndirectRuns[ri];
                    if (!run.pso || run.cmdCount == 0u) continue;
                    const U64 byteOffset = static_cast<U64>(run.startCmd) * sizeof(FiredodoGpuIndirectDrawCmd);
                    const U64 endBytes = byteOffset + static_cast<U64>(run.cmdCount) * sizeof(FiredodoGpuIndirectDrawCmd);
                    if (endBytes > ng.alphaIndirectArgsDefaultCapBytes ||
                        endBytes > alphaIndPlan.copyBytes)
                    {
                        continue;
                    }
                    setAlphaVrsRate(run.vrsCoarse);
                    if (curBlPso != run.pso)
                    {
                        recList->SetPipelineState(run.pso);
                        curBlPso = run.pso;
                        ++ls.psoSwitchCount;
                    }
                    if (curBlArena != run.arena)
                    {
                        const D3D12_VERTEX_BUFFER_VIEW* vbv = (run.arena == 2)
                            ? &gpuSkinnedVbv
                            : (run.arena == 1 ? &staticVbv : &dynamicVbv);
                        const D3D12_INDEX_BUFFER_VIEW* ibv = (run.arena == 2)
                            ? &gpuRiggedIbv
                            : (run.arena == 1 ? &staticIbv : &dynamicIbv);
                        recList->IASetVertexBuffers(0u, 1u, vbv);
                        recList->IASetIndexBuffer(ibv);
                        curBlArena = run.arena;
                    }
                    if (curModeFlags != run.modeFlags)
                    {
                        recList->SetGraphicsRoot32BitConstants(0u, 1u, &run.modeFlags, 2u);
                        curModeFlags = run.modeFlags;
                    }
                    recList->ExecuteIndirect(
                        ng.bindlessIndirectCmdSig,
                        run.cmdCount,
                        ng.alphaIndirectArgsDefault,
                        byteOffset,
                        nullptr,
                        0u);
                    ++ls.indirectBucketsDrawn;
                    ls.drawIndexedCount += run.cmdCount;
                    ls.threeDDrawCalls += run.cmdCount;
                }
            };

            auto emitAlphaIndirectSubPass = [&](AlphaIndirectSubPass subPass) noexcept {
                const std::size_t spIdx = static_cast<std::size_t>(subPass);
                const U32 runBeg = alphaIndPlan.subPassRunBegin[spIdx];
                const U32 runEnd = alphaIndPlan.subPassRunEnd[spIdx];
                if (runBeg >= runEnd || !ng.bindlessIndirectCmdSig || !ng.alphaIndirectArgsDefault)
                {
                    return;
                }
                for (U32 ri = runBeg; ri < runEnd;)
                {
                    if (sAlphaIndirectRuns[ri].isWboitRun)
                    {
                        U32 wboitEnd = ri + 1u;
                        bool allHaveSc = sAlphaIndirectRuns[ri].hasWboitScissor;
                        D3D12_RECT mergedSc = sAlphaIndirectRuns[ri].wboitScissor;
                        while (wboitEnd < runEnd && sAlphaIndirectRuns[wboitEnd].isWboitRun)
                        {
                            if (allHaveSc && sAlphaIndirectRuns[wboitEnd].hasWboitScissor)
                            {
                                mergedSc.left = std::min(mergedSc.left, sAlphaIndirectRuns[wboitEnd].wboitScissor.left);
                                mergedSc.top = std::min(mergedSc.top, sAlphaIndirectRuns[wboitEnd].wboitScissor.top);
                                mergedSc.right = std::max(mergedSc.right, sAlphaIndirectRuns[wboitEnd].wboitScissor.right);
                                mergedSc.bottom = std::max(mergedSc.bottom, sAlphaIndirectRuns[wboitEnd].wboitScissor.bottom);
                            }
                            else
                            {
                                allHaveSc = false;
                            }
                            ++wboitEnd;
                        }
                        runScopedWboitBracket(
                            L"Pass_RiggedAlphaWboit",
                            allHaveSc ? &mergedSc : nullptr,
                            [&]() noexcept {
                                emitAlphaIndirectRunRange(ri, wboitEnd);
                            });
                        ri = wboitEnd;
                        continue;
                    }
                    U32 normalEnd = ri + 1u;
                    while (normalEnd < runEnd && !sAlphaIndirectRuns[normalEnd].isWboitRun)
                    {
                        ++normalEnd;
                    }
                    emitAlphaIndirectRunRange(ri, normalEnd);
                    ri = normalEnd;
                }
            };

            auto emitBindlessWaterOrAlpha = [&](
                U32 di,
                U32 wantPassMode,
                U32 extraPassFlags,
                ID3D12PipelineState* wantPso,
                U32 alphaSubPass) noexcept
            {
                if (!wantPso || di >= activeDrawsTotalCount) return;
                const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && di < sceneDrawViews.drawToPacketIdxCount)
                    ? sceneDrawViews.drawToPacketIdxPtr[di]
                    : 0xFFFFFFFFu;
                if (pktIdx == 0xFFFFFFFFu) return;
                const auto& draw = activeDrawsRef[di];
                const bool isGpuSkinnedItem = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                const int wantArena = isGpuSkinnedItem ? 2 : (draw.useStaticArena ? 1 : 0);
                if (wantArena == 2 && !gpuSkinnedBuffersReady) return;
                if (wantArena == 1 && !staticBuffersReady) return;
                if (wantArena == 0 && !dynamicBuffersReady) return;

                if (curBlPso != wantPso)
                {
                    recList->SetPipelineState(wantPso);
                    curBlPso = wantPso;
                    ++ls.psoSwitchCount;
                }
                if (curBlArena != wantArena)
                {
                    const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 2)
                        ? &gpuSkinnedVbv
                        : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                    const D3D12_INDEX_BUFFER_VIEW* ibv = (wantArena == 2)
                        ? &gpuRiggedIbv
                        : (wantArena == 1 ? &staticIbv : &dynamicIbv);
                    recList->IASetVertexBuffers(0u, 1u, vbv);
                    recList->IASetIndexBuffer(ibv);
                    curBlArena = wantArena;
                }
                const U32 wantModeFlags = makeBindlessPassModeFlags(wantPassMode) | extraPassFlags;
                if (curModeFlags != wantModeFlags)
                {
                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &wantModeFlags, 2u);
                    curModeFlags = wantModeFlags;
                }
                recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                recList->DrawIndexedInstanced(
                    draw.indexCount,
                    1u,
                    draw.firstIndex,
                    draw.baseVertex,
                    0u);
                if (alphaSubPass == kOrderedRiggedAlphaPass) ++ls.riggedAlphaOrderedDraws;
                ++ls.drawIndexedCount;
                ++ls.threeDDrawCalls;
                if (draw.useStaticArena || isGpuSkinnedItem) ++ls.staticDrawsFromArena;
                else ++ls.dynamicDrawsUploaded;
            };

            auto emitBindlessAlphaSlice = [&](
                const AlphaSortEntry* alphaSlicePtr,
                std::size_t nAlpha,
                U32 extraPassFlags,
                const wchar_t* pixLabel) noexcept
            {
                if (!ng.bindlessAlphaPso || !alphaSlicePtr || nAlpha == 0u) return;
                D3D12ScopedPixEvent pixAlphaScope(recList, pixLabel);
                const bool riggedAlphaOrdered = riggedAlphaOrderedTrialEnabled();
                const bool canRunTwoPassRiggedHair =
                    (ng.bindlessRiggedAlphaCorePso != nullptr || ng.bindlessAlphaDepthPrepassPso != nullptr);
                const float twoPassCutoffDistSq = alphaIndirectEnabledThisFrame ? 196.0f : 256.0f;
                U32 riggedWboitBatches = 0u;
                for (std::size_t ai = 0u; ai < nAlpha;)
                {
                    const auto& entry = alphaSlicePtr[ai];
                    if (entry.di >= activeDrawsTotalCount)
                    {
                        ++ai;
                        continue;
                    }
                    const auto& alphaDraw = activeDrawsRef[entry.di];
                    const U32 cleanFlags = alphaDraw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                    const bool isMirrorGlassAlpha = isEligibleMirrorGlassAlphaDraw(alphaDraw, cleanFlags);
                    if (wboitActiveThisFrame && firedodoIsEligibleWboitDraw(alphaDraw, isMirrorGlassAlpha))
                    {
                        ++ai;
                        continue;
                    }
                    if (alphaDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha)
                    {
                        ID3D12PipelineState* customBlendPso = ng.bindlessAlphaPso;
                        if (alphaDraw.blendMode == kFiredodoBlendAdditiveSrcAlpha &&
                            ng.bindlessAlphaAdditiveSrcAlphaPso)
                        {
                            customBlendPso = ng.bindlessAlphaAdditiveSrcAlphaPso;
                        }
                        else if (alphaDraw.blendMode == kFiredodoBlendAdditiveOneOne &&
                                 ng.bindlessAlphaAdditiveOneOnePso)
                        {
                            customBlendPso = ng.bindlessAlphaAdditiveOneOnePso;
                        }
                        else if (alphaDraw.blendMode == kFiredodoBlendModulateDestColor &&
                                 ng.bindlessAlphaModulatePso)
                        {
                            customBlendPso = ng.bindlessAlphaModulatePso;
                        }
                        ++ls.additiveAlphaDraws;
                        emitBindlessWaterOrAlpha(entry.di, 4u, extraPassFlags, customBlendPso, 0u);
                        ++ai;
                        continue;
                    }
                    if (riggedAlphaWboitActiveThisFrame &&
                        ng.bindlessWboitPso != nullptr &&
                        firedodoIsEligibleScopedRiggedWboitDraw(
                            alphaDraw, isMirrorGlassAlpha, entry.distSq, riggedWboitBatches))
                    {
                        static std::vector<U32> sDirectWboitBracketDis;
                        sDirectWboitBracketDis.clear();
                        std::size_t groupEnd = ai;
                        while (groupEnd < nAlpha)
                        {
                            const auto& gEntry = alphaSlicePtr[groupEnd];
                            if (gEntry.di >= activeDrawsTotalCount)
                            {
                                ++groupEnd;
                                continue;
                            }
                            const auto& gDraw = activeDrawsRef[gEntry.di];
                            const U32 gCleanFlags = gDraw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                            const bool gIsMirror = isEligibleMirrorGlassAlphaDraw(gDraw, gCleanFlags);
                            if (!firedodoIsEligibleScopedRiggedWboitDraw(
                                    gDraw, gIsMirror, gEntry.distSq, riggedWboitBatches))
                            {
                                break;
                            }
                            sDirectWboitBracketDis.push_back(gEntry.di);
                            ++groupEnd;
                        }
                        const D3D12_RECT directBracketSc = firedodoComputeScopedWboitScissorRect(
                            activeDrawsRef.data(),
                            activeDrawsTotalCount,
                            sDirectWboitBracketDis.data(),
                            sDirectWboitBracketDis.size(),
                            pktViewProjMatrix,
                            vpDesc,
                            fullScissor);
                        runScopedWboitBracket(L"Pass_RiggedAlphaWboit", &directBracketSc, [&]() noexcept {
                            for (std::size_t gi = ai; gi < groupEnd; ++gi)
                            {
                                const auto& gEntry = alphaSlicePtr[gi];
                                if (gEntry.di >= activeDrawsTotalCount) continue;
                                ++ls.riggedAlphaWboitDraws;
                                emitBindlessWaterOrAlpha(gEntry.di, 4u, extraPassFlags, ng.bindlessWboitPso, 0u);
                            }
                        });
                        ++riggedWboitBatches;
                        ai = groupEnd;
                        continue;
                    }
                    if (canRunTwoPassRiggedHair && (alphaDraw.materialFlags & 128u) != 0u && entry.distSq <= twoPassCutoffDistSq)
                    {
                        if (riggedAlphaOrdered)
                        {
                            const bool geomRigged = ng.bindlessRiggedPbrGeometricAlphaPso &&
                                alphaDraw.pipelineKind == 2u &&
                                (cleanFlags & (32u | 128u)) == (32u | 128u);
                            ID3D12PipelineState* ordPso = geomRigged
                                ? ng.bindlessRiggedPbrGeometricAlphaPso
                                : (ng.bindlessAlphaDepthPrepassPso
                                       ? ng.bindlessAlphaDepthPrepassPso
                                       : ng.bindlessAlphaPso);
                            if (geomRigged) ++ls.riggedPbrGeometricAlphaDraws;
                            emitBindlessWaterOrAlpha(entry.di, 4u, extraPassFlags, ordPso, kOrderedRiggedAlphaPass);
                            ++ai;
                            continue;
                        }
                        std::size_t groupEnd = ai + 1u;
                        const U32 groupAvatarId = entry.riggedAvatarId;
                        const U32 groupDrawId = entry.drawId;
                        const float groupTx = alphaDraw.worldMatrixCamRel[3];
                        const float groupTy = alphaDraw.worldMatrixCamRel[7];
                        const float groupTz = alphaDraw.worldMatrixCamRel[11];
                        while (groupEnd < nAlpha)
                        {
                            const auto& nextEntry = alphaSlicePtr[groupEnd];
                            if (nextEntry.di >= activeDrawsTotalCount || nextEntry.distSq > twoPassCutoffDistSq)
                            {
                                break;
                            }
                            const auto& nextDraw = activeDrawsRef[nextEntry.di];
                            if (nextDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                                (nextDraw.materialFlags & 128u) == 0u)
                            {
                                break;
                            }
                            bool sameAvatar = false;
                            if (groupAvatarId != 0u || nextEntry.riggedAvatarId != 0u)
                            {
                                sameAvatar = (nextEntry.riggedAvatarId == groupAvatarId);
                            }
                            else
                            {
                                const bool sameDrawId = (groupDrawId != 0u && nextEntry.drawId == groupDrawId);
                                const bool sameMatrixPos =
                                    std::fabs(nextDraw.worldMatrixCamRel[3] - groupTx) < 1e-4f &&
                                    std::fabs(nextDraw.worldMatrixCamRel[7] - groupTy) < 1e-4f &&
                                    std::fabs(nextDraw.worldMatrixCamRel[11] - groupTz) < 1e-4f &&
                                    std::fabs(nextEntry.distSq - entry.distSq) <= 0.16f;
                                sameAvatar = (sameDrawId || sameMatrixPos);
                            }
                            if (!sameAvatar)
                            {
                                break;
                            }
                            ++groupEnd;
                        }
                        ID3D12PipelineState* corePso = ng.bindlessRiggedAlphaCorePso
                            ? ng.bindlessRiggedAlphaCorePso
                            : ng.bindlessAlphaDepthPrepassPso;
                        ID3D12PipelineState* fringePso = ng.bindlessRiggedAlphaFringePso
                            ? ng.bindlessRiggedAlphaFringePso
                            : ng.bindlessAlphaPso;
                        for (std::size_t gi = ai; gi < groupEnd; ++gi)
                        {
                            if (activeDrawsRef[alphaSlicePtr[gi].di].baseColor[3] < 0.97f)
                            {
                                continue;
                            }
                            ++ls.riggedAlphaTwoPassDraws;
                            emitBindlessWaterOrAlpha(alphaSlicePtr[gi].di, 5u, extraPassFlags, corePso, 1u);
                        }
                        for (std::size_t gi = ai; gi < groupEnd; ++gi)
                        {
                            emitBindlessWaterOrAlpha(alphaSlicePtr[gi].di, 6u, extraPassFlags, fringePso, 2u);
                        }
                        ai = groupEnd;
                    }
                    else
                    {
                        const bool geomAlpha = ng.bindlessPbrGeometricAlphaPso &&
                            alphaDraw.pipelineKind == 2u &&
                            (cleanFlags & (32u | 128u)) == 32u;
                        const bool isParticleOrDebugOverlay =
                            (alphaDraw.materialFlags & (kClassicMatFlagParticleDraw | kMatFlagParticleDraw |
                                                        kMatFlagDebugAlphaRed | kMatFlagDebugAlphaBlue | kMatFlagWorldHighlight)) != 0u;
                        const bool pbrSidedAlpha =
                            (cleanFlags & (32u | 128u | kPbrSingleSidedBlend)) == (32u | kPbrSingleSidedBlend);
                        const bool legacyStaticSidedAlpha =
                            ng.opaqueBackCullActive &&
                            alphaDraw.useStaticArena &&
                            !alphaDraw.isWater &&
                            !alphaDraw.opaqueDoubleSidedOrMirrored &&
                            !isParticleOrDebugOverlay &&
                            (cleanFlags & (32u | 128u)) == 0u;
                        const bool sidedAlpha = ng.bindlessPbrAlphaBackCullPso &&
                            alphaDraw.pipelineKind == 2u &&
                            (pbrSidedAlpha || legacyStaticSidedAlpha);
                        // The mirror blend state expects premultiplied input. World AABB overlap alone
                        // also includes unrelated straight-alpha layers such as the animated ground fog.
                        const bool useMirrorGlassAlphaPso = isMirrorGlassAlpha;
                        ID3D12PipelineState* alphaPso = useMirrorGlassAlphaPso
                            ? ng.bindlessMirrorGlassAlphaPso
                            : (sidedAlpha
                                ? ng.bindlessPbrAlphaBackCullPso
                                : (geomAlpha ? ng.bindlessPbrGeometricAlphaPso : ng.bindlessAlphaPso));
                        if (geomAlpha) ++ls.pbrGeometricAlphaDraws;
                        if (pbrSidedAlpha && sidedAlpha) ++ls.pbrAlphaSidednessDraws;
                        emitBindlessWaterOrAlpha(entry.di, 4u, extraPassFlags, alphaPso, 0u);
                        ++ai;
                    }
                }
            };

            auto recordWboitGatherAndResolveOnList = [&](
                AlphaIndirectSubPass wboitSubPass,
                const AlphaSortEntry* alphaSlicePtr,
                std::size_t nAlpha,
                U32 extraPassFlags,
                const wchar_t* pixLabel) noexcept
            {
                if (!wboitActiveThisFrame || !ng.bindlessWboitPso ||
                    !ng.wboitResolveRootSig || !ng.wboitResolvePso ||
                    !ng.wboitAccumD3D12 || !ng.wboitRevealD3D12 || !ng.wboitRtvHeap)
                {
                    return;
                }
                bool hasDraws = false;
                if (useAlphaIndirectNow)
                {
                    const std::size_t spIdx = static_cast<std::size_t>(wboitSubPass);
                    hasDraws = alphaIndPlan.subPassRunBegin[spIdx] < alphaIndPlan.subPassRunEnd[spIdx];
                }
                else if (alphaSlicePtr && nAlpha > 0u)
                {
                    for (std::size_t ai = 0u; ai < nAlpha; ++ai)
                    {
                        const auto& e = alphaSlicePtr[ai];
                        if (e.di >= activeDrawsTotalCount) continue;
                        const auto& d = activeDrawsRef[e.di];
                        const U32 cf = d.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                        if (firedodoIsEligibleWboitDraw(d, isEligibleMirrorGlassAlphaDraw(d, cf)))
                        {
                            hasDraws = true;
                            break;
                        }
                    }
                }
                if (!hasDraws)
                {
                    return;
                }

                runScopedWboitBracket(pixLabel, nullptr, [&]() noexcept {
                    if (useAlphaIndirectNow)
                    {
                        emitAlphaIndirectSubPass(wboitSubPass);
                    }
                    else
                    {
                        for (std::size_t ai = 0u; ai < nAlpha; ++ai)
                        {
                            const auto& e = alphaSlicePtr[ai];
                            if (e.di >= activeDrawsTotalCount) continue;
                            const auto& d = activeDrawsRef[e.di];
                            const U32 cf = d.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                            if (!firedodoIsEligibleWboitDraw(d, isEligibleMirrorGlassAlphaDraw(d, cf)))
                            {
                                continue;
                            }
                            emitBindlessWaterOrAlpha(e.di, 4u, extraPassFlags, ng.bindlessWboitPso, 0u);
                        }
                    }
                });
            };

            if (runWaveBWaterPrePasses)
            {
                // (b) Save opaque shore depth (8227u) before any alpha body depth writes
                recordOpaqueShoreDepthSnapshotOnList(recList, ls);

                if (ng.bindlessAlphaPso && sceneDrawViews.sortedAlphaCount > 0u)
                {
                    recordPreAlphaHdrSnapshotIfNeeded(recList, ls);
                }

                recordWboitGatherAndResolveOnList(
                    AlphaIndirectSubPass::PreWaterWboit,
                    sceneDrawViews.preWaterAlphaPtr,
                    sceneDrawViews.preWaterAlphaCount,
                    preWaterAlphaExtraFlags,
                    L"Pass_WboitPreWater");

                // (d) Pass_TransparentAlphaPreWater into directPresentWorldHdrD3D12
                if (useAlphaIndirectNow)
                {
                    if (ng.bindlessAlphaPso && sceneDrawViews.preWaterAlphaCount > 0u)
                    {
                        D3D12ScopedPixEvent pixAlphaScope(recList, L"Pass_TransparentAlphaPreWater");
                        emitAlphaIndirectSubPass(AlphaIndirectSubPass::PreWaterAlpha);
                        setAlphaVrsRate(false);
                    }
                    if (st.bindlessPreWaterAlphaDepthPso &&
                        sceneDrawViews.preWaterAlphaPtr &&
                        sceneDrawViews.preWaterAlphaCount > 0u)
                    {
                        D3D12ScopedPixEvent pixBodyDepth(recList, L"Pass_PreWaterAlphaBodyDepth");
                        emitAlphaIndirectSubPass(AlphaIndirectSubPass::PreWaterBodyDepth);
                    }
                }
                else
                {
                    emitBindlessAlphaSlice(
                        sceneDrawViews.preWaterAlphaPtr,
                        sceneDrawViews.preWaterAlphaCount,
                        preWaterAlphaExtraFlags,
                        L"Pass_TransparentAlphaPreWater");

                    // (e) PreWater Body Depth Subpass (alpha >= 0.25) into directPresentDepthD3D12 for Beer-Lambert (8215u)
                    if (st.bindlessPreWaterAlphaDepthPso &&
                        sceneDrawViews.preWaterAlphaPtr &&
                        sceneDrawViews.preWaterAlphaCount > 0u)
                    {
                        D3D12ScopedPixEvent pixBodyDepth(recList, L"Pass_PreWaterAlphaBodyDepth");
                        for (std::size_t ai = 0u; ai < sceneDrawViews.preWaterAlphaCount; ++ai)
                        {
                            const U32 di = sceneDrawViews.preWaterAlphaPtr[ai].di;
                            if (di >= activeDrawsTotalCount) continue;
                            const auto& alphaDraw = activeDrawsRef[di];
                            if (!alphaDraw.allowPreWaterBodyDepthWrite ||
                                alphaDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                                alphaDraw.isParticle ||
                                (alphaDraw.materialFlags & kMatFlagParticleDraw) != 0u)
                            {
                                continue;
                            }
                            emitBindlessWaterOrAlpha(
                                di,
                                4u,
                                preWaterBodyDepthExtraFlags,
                                st.bindlessPreWaterAlphaDepthPso,
                                0u);
                            ++ls.preWaterBodyDepthDraws;
                        }
                    }
                }

                // (f) CopyPreAlphaHdr (8214u) + Depth SRV (8215u) + WaterExclusion (8216u) + Pass_Water
                D3D12_CPU_DESCRIPTOR_HANDLE waterReadOnlyDsv = dsv;
                recordWaveBWaterPrePassesOnList(recList, ls, waterReadOnlyDsv);
                bindBindlessGraphicsSceneState(recList, 3u, false);
                curModeFlags = makeBindlessPassModeFlags(3u);
                curBlPso = nullptr;
                curBlArena = -1;
                recList->OMSetRenderTargets(
                    1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &waterReadOnlyDsv);
                recList->RSSetViewports(1u, &vpDesc);
                recList->RSSetScissorRects(1u, &fullScissor);

                if (ng.bindlessWaterPso && sceneDrawViews.waterDrawIndicesPtr)
                {
                    D3D12ScopedPixEvent pixWaterScope(recList, L"Pass_Water");
                    if (useAlphaIndirectNow)
                    {
                        emitAlphaIndirectSubPass(AlphaIndirectSubPass::Water);
                    }
                    else
                    {
                        for (std::size_t wi = 0u; wi < sceneDrawViews.waterDrawIndicesCount; ++wi)
                        {
                            emitBindlessWaterOrAlpha(
                                sceneDrawViews.waterDrawIndicesPtr[wi], 3u, 0u, ng.bindlessWaterPso, 0u);
                        }
                    }
                }

                restoreWaveBWaterDepthWriteOnList(recList, ls);
                if (st.directPresentTimestampQueryHeap)
                {
                    const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
                    recList->EndQuery(
                        st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 12u);
                    recList->EndQuery(
                        st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 3u);
                    noteDirectNativeTimestampMask(st, slot, (1u << 12u) | (1u << 3u));
                }

                recordWboitGatherAndResolveOnList(
                    AlphaIndirectSubPass::PostWaterWboit,
                    sceneDrawViews.postWaterAlphaPtr,
                    sceneDrawViews.postWaterAlphaCount,
                    postWaterAlphaExtraFlags,
                    L"Pass_WboitPostWater");

                // (g) Pass_TransparentAlphaPostWater with complementary waterClipMode
                if (useAlphaIndirectNow)
                {
                    if (ng.bindlessAlphaPso && sceneDrawViews.postWaterAlphaCount > 0u)
                    {
                        D3D12ScopedPixEvent pixAlphaScope(recList, L"Pass_TransparentAlphaPostWater");
                        emitAlphaIndirectSubPass(AlphaIndirectSubPass::PostWaterAlpha);
                        setAlphaVrsRate(false);
                    }
                }
                else
                {
                    emitBindlessAlphaSlice(
                        sceneDrawViews.postWaterAlphaPtr,
                        sceneDrawViews.postWaterAlphaCount,
                        postWaterAlphaExtraFlags,
                        L"Pass_TransparentAlphaPostWater");
                }
            }
            else
            {
                if (ng.bindlessWaterPso && sceneDrawViews.waterDrawIndicesPtr)
                {
                    D3D12ScopedPixEvent pixWaterScope(recList, L"Pass_Water");
                    if (useAlphaIndirectNow)
                    {
                        emitAlphaIndirectSubPass(AlphaIndirectSubPass::Water);
                    }
                    else
                    {
                        for (std::size_t wi = 0u; wi < sceneDrawViews.waterDrawIndicesCount; ++wi)
                        {
                            emitBindlessWaterOrAlpha(
                                sceneDrawViews.waterDrawIndicesPtr[wi], 3u, 0u, ng.bindlessWaterPso, 0u);
                        }
                    }
                }
                if (st.directPresentTimestampQueryHeap)
                {
                    const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
                    recList->EndQuery(
                        st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 12u);
                    recList->EndQuery(
                        st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 3u);
                    noteDirectNativeTimestampMask(st, slot, (1u << 12u) | (1u << 3u));
                }
                if (ng.bindlessAlphaPso &&
                    (sceneDrawViews.postWaterAlphaCount > 0u || sceneDrawViews.sortedAlphaCount > 0u))
                {
                    if (waterTargetsReadyThisFrame && st.waterOpaqueShoreDepthD3D12)
                    {
                        recordOpaqueShoreDepthSnapshotOnList(recList, ls);
                    }
                    recordPreAlphaHdrSnapshotIfNeeded(recList, ls);
                }
                recordWboitGatherAndResolveOnList(
                    AlphaIndirectSubPass::PostWaterWboit,
                    sceneDrawViews.postWaterAlphaPtr,
                    sceneDrawViews.postWaterAlphaCount,
                    0u,
                    L"Pass_Wboit");
                if (useAlphaIndirectNow)
                {
                    if (ng.bindlessAlphaPso && sceneDrawViews.postWaterAlphaCount > 0u)
                    {
                        D3D12ScopedPixEvent pixAlphaScope(recList, L"Pass_TransparentAlpha");
                        emitAlphaIndirectSubPass(AlphaIndirectSubPass::PostWaterAlpha);
                        setAlphaVrsRate(false);
                    }
                }
                else
                {
                    emitBindlessAlphaSlice(
                        sceneDrawViews.postWaterAlphaPtr,
                        sceneDrawViews.postWaterAlphaCount,
                        0u,
                        L"Pass_TransparentAlpha");
                }
            }

            setAlphaVrsRate(false);
            if (useAlphaIndirectNow)
            {
                ls.additiveAlphaDraws += alphaIndPlan.additiveAlphaDraws;
                ls.preWaterBodyDepthDraws += alphaIndPlan.preWaterBodyDepthDraws;
                ls.riggedAlphaOrderedDraws += alphaIndPlan.riggedAlphaOrderedDraws;
                ls.riggedAlphaTwoPassDraws += alphaIndPlan.riggedAlphaTwoPassDraws;
                ls.riggedAlphaWboitDraws += alphaIndPlan.riggedAlphaWboitDraws;
                ls.riggedPbrGeometricAlphaDraws += alphaIndPlan.riggedPbrGeometricAlphaDraws;
                ls.pbrGeometricAlphaDraws += alphaIndPlan.pbrGeometricAlphaDraws;
                ls.pbrAlphaSidednessDraws += alphaIndPlan.pbrAlphaSidednessDraws;
                ls.staticDrawsFromArena += alphaIndPlan.staticArenaDraws;
                ls.dynamicDrawsUploaded += alphaIndPlan.dynamicArenaDraws;
                if (alphaIndPlan.totalDraws > 0u)
                {
                    const D3D12_RESOURCE_BARRIER indToCommon = makeBufTransition(
                        ng.alphaIndirectArgsDefault,
                        D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,
                        D3D12_RESOURCE_STATE_COMMON);
                    recList->ResourceBarrier(1u, &indToCommon);
                    ++ls.resourceBarrierCalls;
                    ++ls.resourceTransitionsCount;
                }
            }

            if (st.directPresentTimestampQueryHeap)
            {
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 4u);
                noteDirectNativeTimestampMask(st, slot, 1u << 4u);
            }
            recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
            if (!freshWorkerCmdList)
            {
                initSceneGraphicsCmdListState(recList, ls, true, lastPbrEmissiveRgb);
            }
            return;
        }

        PerListMeshBindState bs{};
        if (freshWorkerCmdList)
        {
            initSceneGraphicsCmdListState(recList, ls, true, bs.lastEmissiveRgb);
            recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            recList->SetGraphicsRoot32BitConstants(0u, 8u, frameSunAndCamConsts, 32u);
        }
        else
        {
            bs.lastEmissiveRgb = lastPbrEmissiveRgb;
        }

        auto emitDirectAlphaSlice = [&](
            const AlphaSortEntry* alphaSlicePtr,
            std::size_t nAlpha,
            const wchar_t* pixLabel) noexcept
        {
            if (!st.directPresentAlphaPso || !alphaSlicePtr || nAlpha == 0u) return;
            D3D12ScopedPixEvent pixAlphaScope(recList, pixLabel);
            bs.currentBoundPso = nullptr;
            const bool riggedAlphaOrdered = riggedAlphaOrderedTrialEnabled();
            const bool canRunTwoPassRiggedHair =
                (st.directPresentRiggedAlphaCorePso != nullptr || st.directPresentAlphaDepthPrepassPso != nullptr);
            for (std::size_t ai = 0u; ai < nAlpha;)
            {
                const auto& entry = alphaSlicePtr[ai];
                if (entry.di >= activeDrawsTotalCount)
                {
                    ++ai;
                    continue;
                }
                const auto& alphaDraw = activeDrawsRef[entry.di];
                if (alphaDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha)
                {
                    ID3D12PipelineState* addPso = st.directPresentAlphaPso;
                    if (alphaDraw.blendMode == kFiredodoBlendAdditiveSrcAlpha &&
                        ng.fallbackAlphaAdditiveSrcAlphaPso != nullptr)
                    {
                        addPso = ng.fallbackAlphaAdditiveSrcAlphaPso;
                    }
                    else if (alphaDraw.blendMode == kFiredodoBlendAdditiveOneOne &&
                             ng.fallbackAlphaAdditiveOneOnePso != nullptr)
                    {
                        addPso = ng.fallbackAlphaAdditiveOneOnePso;
                    }
                    else if (alphaDraw.blendMode == kFiredodoBlendModulateDestColor &&
                             ng.fallbackAlphaModulatePso != nullptr)
                    {
                        addPso = ng.fallbackAlphaModulatePso;
                    }
                    ++ls.additiveAlphaDraws;
                    emitMeshDrawItemOnList(
                        recList, ls, bs, 2u, addPso, alphaDraw, 0u, 0u);
                    ++ai;
                    continue;
                }
                if (canRunTwoPassRiggedHair && (alphaDraw.materialFlags & 128u) != 0u && entry.distSq <= 256.0f)
                {
                    if (riggedAlphaOrdered)
                    {
                        emitMeshDrawItemOnList(
                            recList, ls, bs, 2u, st.directPresentAlphaPso, alphaDraw, kOrderedRiggedAlphaPass, 0u);
                        ++ai;
                        continue;
                    }
                    std::size_t groupEnd = ai + 1u;
                    const U32 groupAvatarId = entry.riggedAvatarId;
                    const U32 groupDrawId = entry.drawId;
                    const float groupTx = alphaDraw.worldMatrixCamRel[3];
                    const float groupTy = alphaDraw.worldMatrixCamRel[7];
                    const float groupTz = alphaDraw.worldMatrixCamRel[11];
                    while (groupEnd < nAlpha)
                    {
                        const auto& nextEntry = alphaSlicePtr[groupEnd];
                        if (nextEntry.di >= activeDrawsTotalCount || nextEntry.distSq > 256.0f)
                        {
                            break;
                        }
                        const auto& nextDraw = activeDrawsRef[nextEntry.di];
                        if (nextDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                            (nextDraw.materialFlags & 128u) == 0u)
                        {
                            break;
                        }
                        bool sameAvatar = false;
                        if (groupAvatarId != 0u || nextEntry.riggedAvatarId != 0u)
                        {
                            sameAvatar = (nextEntry.riggedAvatarId == groupAvatarId);
                        }
                        else
                        {
                            const bool sameDrawId = (groupDrawId != 0u && nextEntry.drawId == groupDrawId);
                            const bool sameMatrixPos =
                                std::fabs(nextDraw.worldMatrixCamRel[3] - groupTx) < 1e-4f &&
                                std::fabs(nextDraw.worldMatrixCamRel[7] - groupTy) < 1e-4f &&
                                std::fabs(nextDraw.worldMatrixCamRel[11] - groupTz) < 1e-4f &&
                                std::fabs(nextEntry.distSq - entry.distSq) <= 0.16f;
                            sameAvatar = (sameDrawId || sameMatrixPos);
                        }
                        if (!sameAvatar)
                        {
                            break;
                        }
                        ++groupEnd;
                    }
                    for (std::size_t gi = ai; gi < groupEnd; ++gi)
                    {
                        const auto& gCoreDraw = activeDrawsRef[alphaSlicePtr[gi].di];
                        if (gCoreDraw.baseColor[3] < 0.97f)
                        {
                            continue;
                        }
                        ++ls.riggedAlphaTwoPassDraws;
                        emitMeshDrawItemOnList(
                            recList,
                            ls,
                            bs,
                            2u,
                            st.directPresentAlphaPso,
                            gCoreDraw,
                            1u,
                            0u);
                    }
                    for (std::size_t gi = ai; gi < groupEnd; ++gi)
                    {
                        emitMeshDrawItemOnList(
                            recList,
                            ls,
                            bs,
                            2u,
                            st.directPresentAlphaPso,
                            activeDrawsRef[alphaSlicePtr[gi].di],
                            2u,
                            0u);
                    }
                    ai = groupEnd;
                }
                else
                {
                    emitMeshDrawItemOnList(
                        recList, ls, bs, 2u, st.directPresentAlphaPso, alphaDraw, 0u, 0u);
                    ++ai;
                }
            }
        };

        if (runWaveBWaterPrePasses)
        {
            recordOpaqueShoreDepthSnapshotOnList(recList, ls);
            if (st.directPresentAlphaPso && sceneDrawViews.sortedAlphaCount > 0u)
            {
                recordPreAlphaHdrSnapshotIfNeeded(recList, ls);
            }
            emitDirectAlphaSlice(
                sceneDrawViews.preWaterAlphaPtr,
                sceneDrawViews.preWaterAlphaCount,
                L"Pass_TransparentAlphaPreWater");
            if (st.directPresentPreWaterAlphaDepthPso &&
                sceneDrawViews.preWaterAlphaPtr &&
                sceneDrawViews.preWaterAlphaCount > 0u)
            {
                D3D12ScopedPixEvent pixBodyDepth(recList, L"Pass_PreWaterAlphaBodyDepth");
                bs.currentBoundPso = nullptr;
                for (std::size_t ai = 0u; ai < sceneDrawViews.preWaterAlphaCount; ++ai)
                {
                    const U32 di = sceneDrawViews.preWaterAlphaPtr[ai].di;
                    if (di >= activeDrawsTotalCount) continue;
                    const auto& alphaDraw = activeDrawsRef[di];
                    if (!alphaDraw.allowPreWaterBodyDepthWrite ||
                        alphaDraw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                        alphaDraw.isParticle ||
                        (alphaDraw.materialFlags & kMatFlagParticleDraw) != 0u)
                    {
                        continue;
                    }
                    emitMeshDrawItemOnList(
                        recList,
                        ls,
                        bs,
                        2u,
                        st.directPresentPreWaterAlphaDepthPso,
                        alphaDraw,
                        0u,
                        0u);
                    ++ls.preWaterBodyDepthDraws;
                }
            }
            D3D12_CPU_DESCRIPTOR_HANDLE waterReadOnlyDsv = dsv;
            recordWaveBWaterPrePassesOnList(recList, ls, waterReadOnlyDsv);
            initSceneGraphicsCmdListState(recList, ls, false, bs.lastEmissiveRgb);
            bs = PerListMeshBindState{};
            recList->OMSetRenderTargets(
                1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &waterReadOnlyDsv);
            recList->RSSetViewports(1u, &vpDesc);
            recList->RSSetScissorRects(1u, &fullScissor);
            recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            recList->SetGraphicsRoot32BitConstants(0u, 8u, frameSunAndCamConsts, 32u);

            if (st.directPresentWaterPso && sceneDrawViews.waterDrawIndicesPtr)
            {
                D3D12ScopedPixEvent pixWaterScope(recList, L"Pass_Water");
                bs.currentBoundPso = nullptr;
                for (std::size_t wi = 0u; wi < sceneDrawViews.waterDrawIndicesCount; ++wi)
                {
                    const U32 di = sceneDrawViews.waterDrawIndicesPtr[wi];
                    if (di >= activeDrawsTotalCount) continue;
                    emitMeshDrawItemOnList(
                        recList, ls, bs, 1u, st.directPresentWaterPso, activeDrawsRef[di], 0u, 0u);
                }
            }
            restoreWaveBWaterDepthWriteOnList(recList, ls);
            if (st.directPresentTimestampQueryHeap)
            {
                const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 12u);
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 3u);
                noteDirectNativeTimestampMask(st, slot, (1u << 12u) | (1u << 3u));
            }
            emitDirectAlphaSlice(
                sceneDrawViews.postWaterAlphaPtr,
                sceneDrawViews.postWaterAlphaCount,
                L"Pass_TransparentAlphaPostWater");
        }
        else
        {
            if (st.directPresentWaterPso && sceneDrawViews.waterDrawIndicesPtr)
            {
                D3D12ScopedPixEvent pixWaterScope(recList, L"Pass_Water");
                bs.currentBoundPso = nullptr;
                for (std::size_t wi = 0u; wi < sceneDrawViews.waterDrawIndicesCount; ++wi)
                {
                    const U32 di = sceneDrawViews.waterDrawIndicesPtr[wi];
                    if (di >= activeDrawsTotalCount) continue;
                    emitMeshDrawItemOnList(
                        recList, ls, bs, 1u, st.directPresentWaterPso, activeDrawsRef[di], 0u, 0u);
                }
            }
            if (st.directPresentTimestampQueryHeap)
            {
                const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 12u);
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 3u);
                noteDirectNativeTimestampMask(st, slot, (1u << 12u) | (1u << 3u));
            }
            if (st.directPresentAlphaPso &&
                (sceneDrawViews.postWaterAlphaCount > 0u || sceneDrawViews.sortedAlphaCount > 0u))
            {
                if (waterTargetsReadyThisFrame && st.waterOpaqueShoreDepthD3D12)
                {
                    recordOpaqueShoreDepthSnapshotOnList(recList, ls);
                }
                recordPreAlphaHdrSnapshotIfNeeded(recList, ls);
            }
            emitDirectAlphaSlice(
                sceneDrawViews.postWaterAlphaPtr,
                sceneDrawViews.postWaterAlphaCount,
                L"Pass_TransparentAlpha");
        }

        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 4u);
            noteDirectNativeTimestampMask(st, slot, 1u << 4u);
        }
        if (!freshWorkerCmdList)
        {
            lastPbrEmissiveRgb = bs.lastEmissiveRgb;
        }
    }

    void DirectNativePresentRecorder::mergeWorkerSceneStats(
        const WorkerSceneRecordStats& ls,
        WorldSlotBitset& ioUpgradeBits,
        WorldSlotBitset& ioNormalBits,
        WorldSlotBitset& ioOtherBits) noexcept
    {
        perf.drawIndexedCount += ls.drawIndexedCount;
        perf.drawInstancedCount += ls.drawInstancedCount;
        perf.shadowDrawCount += ls.shadowDrawCount;
        perf.psoSwitchCount += ls.psoSwitchCount;
        perf.rootDescTableCalls += ls.rootDescTableCalls;
        perf.redundantDescTableSkipped += ls.redundantDescTableSkipped;
        perf.resourceBarrierCalls += ls.resourceBarrierCalls;
        perf.resourceTransitionsCount += ls.resourceTransitionsCount;
        perf.textureKeyRejectChecks += ls.textureKeyRejectChecks;
        perf.staticDrawsFromArena += ls.staticDrawsFromArena;
        perf.dynamicDrawsUploaded += ls.dynamicDrawsUploaded;
        totalIndirectBucketsDrawnThisFrame += ls.indirectBucketsDrawn;
        totalWaveBAdditiveAlphaDrawsThisFrame += ls.additiveAlphaDraws;
        totalWaveBWaterExclusionDrawsThisFrame += ls.waterExclusionDraws;
        totalWaveBWaterPreAlphaCopiesThisFrame += ls.waterPreAlphaCopies;
        totalWaveBPlanarMirrorRenderedThisFrame =
            std::max(totalWaveBPlanarMirrorRenderedThisFrame, ls.planarMirrorRendered);
        totalWaveCGtaoExecutedThisFrame =
            std::max(totalWaveCGtaoExecutedThisFrame, ls.gtaoExecuted);
        totalWaveCDebugAlphaDrawsThisFrame += ls.debugAlphaDraws;
        totalFas19PreWaterBodyDepthDrawsThisFrame += ls.preWaterBodyDepthDraws;
        totalFas19CsmDynamicOverlayDrawsThisFrame += ls.csmDynamicOverlayDraws;
        totalCsmStaticIndirectBatchesThisFrame += ls.csmStaticIndirectBatches;
        totalCsmStaticIndirectDrawsThisFrame += ls.csmStaticIndirectDraws;
        totalCsmDrawRecordMs += ls.csmDrawRecordMs;
        if (ls.shoreDepthSaved) totalFas19ShoreDepthSavedThisFrame = true;

        st.drawIndexedCallsRecorded += ls.drawIndexedCount;
        st.drawInstancedCallsRecorded += ls.drawInstancedCount;
        st.lastFrame3DDrawCalls += ls.threeDDrawCalls;
        st.lastFrameShadowDrawCalls += ls.shadowDrawCount;
        st.shadowPassesRecorded += ls.shadowPassesRecorded;
        recordedWorldMediaRevision = std::max(recordedWorldMediaRevision, ls.recordedWorldMediaRevision);

        sLegacyAlphaNearGeometryDraws += ls.legacyAlphaNearGeometryDraws;
        sPbrGeometricAlphaDraws += ls.pbrGeometricAlphaDraws;
        sPbrAlphaSidednessDraws += ls.pbrAlphaSidednessDraws;
        sPbrEmissiveRgbDraws += ls.pbrEmissiveRgbDraws;
        sPbrCapturedIblEligibleDraws += ls.pbrCapturedIblEligibleDraws;
        sPbrAuthoredMaskDraws += ls.pbrAuthoredMaskDraws;
        sPbrRoleUvDraws += ls.pbrRoleUvDraws;
        sRiggedAlphaOrderedDraws += ls.riggedAlphaOrderedDraws;
        sRiggedAlphaTwoPassDraws += ls.riggedAlphaTwoPassDraws;
        sRiggedAlphaWboitDraws += ls.riggedAlphaWboitDraws;
        sRiggedPbrGeometricAlphaDraws += ls.riggedPbrGeometricAlphaDraws;

        for (std::size_t ti = 0u; ti < tracedWorldDrawSlots.size(); ++ti)
        {
            if (ls.tracedWorldDrawSlots[ti] != 0u)
            {
                tracedWorldDrawSlots[ti] = ls.tracedWorldDrawSlots[ti];
            }
        }
        if (ls.bc5TrialNormalDrawSlot != 0u)
        {
            bc5TrialNormalDrawSlot = ls.bc5TrialNormalDrawSlot;
        }
        for (std::size_t w = 0u; w < kWorldBitWords; ++w)
        {
            ioUpgradeBits[w] |= ls.roleUpgradeBits[w];
            ioNormalBits[w] |= ls.usedNormalSlotBits[w];
            ioOtherBits[w] |= ls.usedOtherSlotBits[w];
        }
    }

    void DirectNativePresentRecorder::flushMergedWorldSlotUsage(
        const WorldSlotBitset& upgradeBits,
        const WorldSlotBitset& normalBits,
        const WorldSlotBitset& otherBits) noexcept
    {
        applyRoleUpgradeBitsetOnMainThread(upgradeBits);
        if (!submittedWorldTextures) return;
        for (std::size_t wordIdx = 0u; wordIdx < kWorldBitWords; ++wordIdx)
        {
            U64 wn = normalBits[wordIdx];
            while (wn != 0u)
            {
                unsigned long bit = 0ul;
                _BitScanForward64(&bit, wn);
                wn &= (wn - 1ull);
                const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    submittedWorldTextures->note(
                        firedodoWorldTexPoolIdxToSrvSlot(wi), D3D12WorldTextureUseSample::Normal);
                }
            }
            U64 wo = otherBits[wordIdx];
            while (wo != 0u)
            {
                unsigned long bit = 0ul;
                _BitScanForward64(&bit, wo);
                wo &= (wo - 1ull);
                const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    submittedWorldTextures->note(
                        firedodoWorldTexPoolIdxToSrvSlot(wi), D3D12WorldTextureUseSample::Other);
                }
            }
        }
    }

    void DirectNativePresentRecorder::stampMirrorReceiverAlphaPrepass()
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
    if (!zeroGlStartupOrDisconnected &&
        sceneBuffersReady &&
        bindlessActiveThisFrame &&
        prepassTargetsReadyThisFrame &&
        st.directPresentDepthD3D12 != nullptr &&
        ng.directPresentVelocityD3D12 != nullptr &&
        ng.directPresentThinGBufferD3D12 != nullptr &&
        ng.directPresentPrimaryAlbedoD3D12 != nullptr &&
        ng.prepassRtvHeap != nullptr &&
        ng.bindlessPrepassOpaquePso != nullptr &&
        !sSortedAlphaDraws.empty() &&
        FiredodoRenderBridge::getInstance().isDXREnabled() &&
        pktSettings.renderDirectXRaytracing &&
        !firedodoIsNativeRtxBudgetSuppressed())
    {
        auto isMirrorReceiverAlphaDraw = [&](std::size_t di, int& outArenaMode, U32& outPktIdx) noexcept -> bool {
            if (di >= activeDrawsTotalCount) return false;
            const auto& draw = activeDrawsRef[di];
            const U32 cleanFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
            if (draw.pipelineKind != 2u ||
                draw.isParticle ||
                draw.isTerrain ||
                draw.isWater ||
                ((cleanFlags & (128u | 2048u)) != 0u) ||
                (((cleanFlags & kMatFlagPlanarMirrorReceiver) == 0u) && !draw.isPlanarMirrorReceiver) ||
                !firedodoIsLegacySolidAlphaMirrorDraw(draw, cleanFlags))
            {
                return false;
            }
            const U32 pktIdx = (di < sDrawToPacketIdx.size()) ? sDrawToPacketIdx[di] : 0xFFFFFFFFu;
            if (pktIdx == 0xFFFFFFFFu) return false;
            const bool isGpuSkinned = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
            const int wantArena = isGpuSkinned ? 2 : (draw.useStaticArena ? 1 : 0);
            if (wantArena == 2 && !gpuSkinnedBuffersReady) return false;
            if (wantArena == 1 && !staticBuffersReady) return false;
            if (wantArena == 0 && !dynamicBuffersReady) return false;
            outArenaMode = wantArena;
            outPktIdx = pktIdx;
            return true;
        };

        bool hasMirrorAlphaStampDraws = false;
        for (const auto& entry : sSortedAlphaDraws)
        {
            int unusedArena = 0;
            U32 unusedPkt = 0u;
            if (isMirrorReceiverAlphaDraw(entry.di, unusedArena, unusedPkt))
            {
                hasMirrorAlphaStampDraws = true;
                break;
            }
        }

        if (hasMirrorAlphaStampDraws)
        {
            D3D12ScopedPixEvent pixMirAlphaStamp(epilogueCmdList, L"Pass_MirrorGlassAlphaPrepassStamp");
            constexpr D3D12_RESOURCE_STATES kPrepassSrvSteady =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            auto runMirrorAlphaStamp = [&](ID3D12GraphicsCommandList* cl) noexcept {
                if (vrsReadyForOpaqueDraws)
                {
                    applyNativeVrsOnList(cl, false);
                }

                D3D12_CPU_DESCRIPTOR_HANDLE velRtv = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
                D3D12_CPU_DESCRIPTOR_HANDLE gbRtv = velRtv;
                gbRtv.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
                D3D12_CPU_DESCRIPTOR_HANDLE albRtv = velRtv;
                albRtv.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
                const D3D12_CPU_DESCRIPTOR_HANDLE prepassRtvs[3] = {velRtv, gbRtv, albRtv};

                bindBindlessGraphicsSceneState(cl, 1u, false);
                cl->OMSetRenderTargets(3u, prepassRtvs, FALSE, &dsv);
                cl->RSSetViewports(1u, &vpDesc);
                cl->RSSetScissorRects(1u, &fullScissor);
                cl->SetPipelineState(ng.bindlessPrepassOpaquePso);
                ++perf.psoSwitchCount;

                int curStampArena = -1;
                for (const auto& entry : sSortedAlphaDraws)
                {
                    int wantArena = 0;
                    U32 pktIdx = 0u;
                    if (!isMirrorReceiverAlphaDraw(entry.di, wantArena, pktIdx))
                    {
                        continue;
                    }
                    const auto& draw = activeDrawsRef[entry.di];
                    if (curStampArena != wantArena)
                    {
                        const D3D12_VERTEX_BUFFER_VIEW* preVbv = (wantArena == 2)
                            ? &gpuSkinnedVbv
                            : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                        const D3D12_INDEX_BUFFER_VIEW* preIbv = (wantArena == 2)
                            ? &gpuRiggedIbv
                            : (wantArena == 1 ? &staticIbv : &dynamicIbv);
                        cl->IASetVertexBuffers(0u, 1u, preVbv);
                        cl->IASetIndexBuffer(preIbv);
                        curStampArena = wantArena;
                    }
                    cl->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                    cl->DrawIndexedInstanced(
                        draw.indexCount, 1u, draw.firstIndex, draw.baseVertex, 0u);
                    ++perf.drawIndexedCount;
                }

                // Phase 2 (F2): Mirror the mirror-glass receiver plane depth into waterOpaqueShoreDepthD3D12
                // so DLSS-RR, DXR trace, ReSTIR DI, and denoiser keep mirror-plane depth matching mirror guides.
                if (st.waterOpaqueShoreDepthValidThisFrame &&
                    st.waterOpaqueShoreDepthD3D12 != nullptr &&
                    ng.waterOpaqueShoreDepthDsvHeap != nullptr &&
                    st.bindlessPreWaterAlphaDepthPso != nullptr)
                {
                    D3D12_RESOURCE_BARRIER toDw = {};
                    toDw.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toDw.Transition = {
                        st.waterOpaqueShoreDepthD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE};
                    cl->ResourceBarrier(1u, &toDw);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;

                    const D3D12_CPU_DESCRIPTOR_HANDLE shoreDsv =
                        ng.waterOpaqueShoreDepthDsvHeap->GetCPUDescriptorHandleForHeapStart();
                    cl->OMSetRenderTargets(0u, nullptr, FALSE, &shoreDsv);
                    cl->SetPipelineState(st.bindlessPreWaterAlphaDepthPso);
                    ++perf.psoSwitchCount;
                    // I16: Mark shore-depth mirror stamp depth-only so PSLitMeshBindlessMain returns
                    // immediately without executing full lighting or overwriting main-view split UAVs.
                    const U32 mirShoreDepthFlags = makeBindlessPassModeFlags(1u) | kBindlessPassFlagDepthOnlyNoClip;
                    cl->SetGraphicsRoot32BitConstants(0u, 1u, &mirShoreDepthFlags, 2u);
                    int curMirShoreArena = -1;
                    for (const auto& entry : sSortedAlphaDraws)
                    {
                        int wantArena = 0;
                        U32 pktIdx = 0u;
                        if (!isMirrorReceiverAlphaDraw(entry.di, wantArena, pktIdx))
                        {
                            continue;
                        }
                        const auto& draw = activeDrawsRef[entry.di];
                        if (curMirShoreArena != wantArena)
                        {
                            const D3D12_VERTEX_BUFFER_VIEW* preVbv = (wantArena == 2)
                                ? &gpuSkinnedVbv
                                : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                            const D3D12_INDEX_BUFFER_VIEW* preIbv = (wantArena == 2)
                                ? &gpuRiggedIbv
                                : (wantArena == 1 ? &staticIbv : &dynamicIbv);
                            cl->IASetVertexBuffers(0u, 1u, preVbv);
                            cl->IASetIndexBuffer(preIbv);
                            curMirShoreArena = wantArena;
                        }
                        cl->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                        cl->DrawIndexedInstanced(
                            draw.indexCount, 1u, draw.firstIndex, draw.baseVertex, 0u);
                        ++perf.drawIndexedCount;
                    }
                    const U32 restoreMirrorFlags = makeBindlessPassModeFlags(1u);
                    cl->SetGraphicsRoot32BitConstants(0u, 1u, &restoreMirrorFlags, 2u);

                    D3D12_RESOURCE_BARRIER toPsr = toDw;
                    toPsr.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                    toPsr.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    cl->ResourceBarrier(1u, &toPsr);
                    ++perf.resourceBarrierCalls;
                    ++perf.resourceTransitionsCount;
                }
            };

            // Note: st.directPresentDepthD3D12 is already in D3D12_RESOURCE_STATE_DEPTH_WRITE here.
            if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
            {
                using namespace firedodo_d3d12_render_graph;
                static thread_local FiredodoRenderGraph sMirrorStampRg{};
                sMirrorStampRg.reset();

                RgResourceDesc velDesc{};
                velDesc.name = "MirrorAlphaStampVelocity";
                velDesc.resource = ng.directPresentVelocityD3D12;
                velDesc.initialAccess = RgResourceAccess::ShaderReadAll;
                velDesc.finalAccess = RgResourceAccess::ShaderReadAll;
                velDesc.isPersistentHistory = true;
                velDesc.isAliasEligible = false;
                const std::uint32_t rVel = sMirrorStampRg.declareResource(velDesc);

                RgResourceDesc gbDesc{};
                gbDesc.name = "MirrorAlphaStampThinGBuffer";
                gbDesc.resource = ng.directPresentThinGBufferD3D12;
                gbDesc.initialAccess = RgResourceAccess::ShaderReadAll;
                gbDesc.finalAccess = RgResourceAccess::ShaderReadAll;
                gbDesc.isPersistentHistory = true;
                gbDesc.isAliasEligible = false;
                const std::uint32_t rGb = sMirrorStampRg.declareResource(gbDesc);

                RgResourceDesc albDesc{};
                albDesc.name = "MirrorAlphaStampPrimaryAlbedo";
                albDesc.resource = ng.directPresentPrimaryAlbedoD3D12;
                albDesc.initialAccess = RgResourceAccess::ShaderReadNonPS;
                albDesc.finalAccess = RgResourceAccess::ShaderReadNonPS;
                albDesc.isPersistentHistory = true;
                albDesc.isAliasEligible = false;
                const std::uint32_t rAlb = sMirrorStampRg.declareResource(albDesc);

                const RgPassAccess rtAcc[3] = {
                    {rVel, RgResourceAccess::RenderTarget},
                    {rGb, RgResourceAccess::RenderTarget},
                    {rAlb, RgResourceAccess::RenderTarget}};
                const RgPassAccess srvAcc[3] = {
                    {rVel, RgResourceAccess::ShaderReadAll},
                    {rGb, RgResourceAccess::ShaderReadAll},
                    {rAlb, RgResourceAccess::ShaderReadNonPS}};
                auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                    (*static_cast<decltype(&runMirrorAlphaStamp)>(raw))(cl);
                };
                const std::uint32_t pStamp = sMirrorStampRg.addPass(
                    "Main_MirrorGlassAlphaPrepassStamp", RgQueueKind::Direct, rtAcc, 3u, tramp, &runMirrorAlphaStamp);
                const std::uint32_t pFin = sMirrorStampRg.addPass(
                    "Main_MirrorGlassAlphaPrepassStampFinalize", RgQueueKind::Direct, srvAcc, 3u, nullptr, nullptr);
                sMirrorStampRg.addDependency(pStamp, pFin);
                if (sMirrorStampRg.compile(false))
                {
                    sMirrorStampRg.execute(
                        epilogueCmdList, false,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgAlphaWaterExec.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER toStampRtv[3] = {};
                toStampRtv[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toStampRtv[0].Transition.pResource = ng.directPresentVelocityD3D12;
                toStampRtv[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toStampRtv[0].Transition.StateBefore = kPrepassSrvSteady;
                toStampRtv[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

                toStampRtv[1] = toStampRtv[0];
                toStampRtv[1].Transition.pResource = ng.directPresentThinGBufferD3D12;

                toStampRtv[2] = toStampRtv[0];
                toStampRtv[2].Transition.pResource = ng.directPresentPrimaryAlbedoD3D12;
                toStampRtv[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                epilogueCmdList->ResourceBarrier(3u, toStampRtv);

                runMirrorAlphaStamp(epilogueCmdList);

                D3D12_RESOURCE_BARRIER postStampSrv[3] = {};
                postStampSrv[0] = toStampRtv[0];
                postStampSrv[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                postStampSrv[0].Transition.StateAfter = kPrepassSrvSteady;
                postStampSrv[1] = postStampSrv[0];
                postStampSrv[1].Transition.pResource = ng.directPresentThinGBufferD3D12;
                postStampSrv[2] = postStampSrv[0];
                postStampSrv[2].Transition.pResource = ng.directPresentPrimaryAlbedoD3D12;
                postStampSrv[2].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                epilogueCmdList->ResourceBarrier(3u, postStampSrv);

                perf.resourceBarrierCalls += 2u;
                perf.resourceTransitionsCount += 6u;
            }
            prepassRanDraws = true;

            WorkerSceneRecordStats stampRestoreStats{};
            initSceneGraphicsCmdListState(epilogueCmdList, stampRestoreStats, true, lastPbrEmissiveRgb);
            perf.rootDescTableCalls += stampRestoreStats.rootDescTableCalls;
        }
    }
    }

    void DirectNativePresentRecorder::publishSubmittedDxrStaticSnapshot(U64 targetSerial, U64 worldFenceVal) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        struct DxrStaticSnapshotCacheMeta
        {
            bool valid = false;
            U64 snapshotEpoch = 0u;
            U64 staticArenaGen = 0u;
            std::size_t maxEndVert = 0u;
            std::size_t maxEndIdx = 0u;
            ID3D12Resource* staticVb = nullptr;
            ID3D12Resource* staticIb = nullptr;
            U64 staticCandCount = 0u;
            S64 camCellX = 0;
            S64 camCellY = 0;
            S64 camCellZ = 0;
            bool bindlessActive = false;
            U64 fastMaterialDigest = 0u;
            U64 staticGeomDigest = 0u;
            std::size_t cachedPartCount = 0u;
            U32 movingReuseStreak = 0u;
            double buildCamX = 0.0;
            double buildCamY = 0.0;
            double buildCamZ = 0.0;
            double lastCamX = 0.0;
            double lastCamY = 0.0;
            double lastCamZ = 0.0;
            float lastCamFwdX = 0.0f;
            float lastCamFwdY = 0.0f;
            float lastCamFwdZ = 0.0f;
            bool hasLastCamFwd = false;
        };
        static DxrStaticSnapshotCacheMeta sDxrStaticSnapCache{};
        // Wildfire R159: Sticky off-frustum static DXR shadow-caster cache so rotating the camera
        // never drops nearby walls, ceilings, pillars, or trees behind/beside the viewer out of the
        // DXR TLAS (preventing sun/local shadow pop-out and indoor light leakage on camera turns).
        struct StickyDxrStaticKey
        {
            U32 firstIndex = 0u;
            S32 baseVertex = 0;
            U32 indexCount = 0u;
            U32 vertexCount = 0u;
            U64 contentRevision = 0u;
            U64 xformHash = 0u;
            bool operator==(const StickyDxrStaticKey& o) const noexcept
            {
                return firstIndex == o.firstIndex && baseVertex == o.baseVertex &&
                       indexCount == o.indexCount && vertexCount == o.vertexCount &&
                       contentRevision == o.contentRevision && xformHash == o.xformHash;
            }
        };
        struct StickyDxrStaticKeyHash
        {
            std::size_t operator()(const StickyDxrStaticKey& k) const noexcept
            {
                U64 h = (static_cast<U64>(k.firstIndex) << 32u) | static_cast<U32>(k.baseVertex);
                h ^= (static_cast<U64>(k.indexCount) * 0x9E3779B97F4A7C15ull);
                h ^= (static_cast<U64>(k.vertexCount) * 0x94D049BB133111EBull);
                h ^= k.contentRevision + 0x517CC1B727220A95ull + (h << 6u) + (h >> 2u);
                h ^= k.xformHash + 0xBF58476D1CE4E5B9ull + (h << 6u) + (h >> 2u);
                return static_cast<std::size_t>(h ^ (h >> 33u));
            }
        };
        struct StickyDxrStaticEntry
        {
            FiredodoDxrStaticPartV1 part{};
            U64 lastSeenSerial = 0u;
            U64 baseTexKey = 0u;
            U64 normTexKey = 0u;
            U64 ormTexKey = 0u;
            U64 emTexKey = 0u;
            bool isAlphaMasked = false;
            bool isAlphaBlend = false;
        };
        struct StickyDxrStaticCacheState
        {
            U64 arenaGen = 0u;
            U64 lastWriteSerial = 0u;
            U64 lastRecycleEpoch = 0u;
            U32 lastUploadedVerts = 0u;
            U32 lastUploadedIndices = 0u;
            ID3D12Resource* staticVb = nullptr;
            ID3D12Resource* staticIb = nullptr;
            bool bindlessActive = false;
            std::unordered_map<StickyDxrStaticKey, StickyDxrStaticEntry, StickyDxrStaticKeyHash> entries;
            void clear() noexcept
            {
                entries.clear();
                arenaGen = 0u;
                lastWriteSerial = 0u;
                lastRecycleEpoch = 0u;
                lastUploadedVerts = 0u;
                lastUploadedIndices = 0u;
                staticVb = nullptr;
                staticIb = nullptr;
            }
        };
        static StickyDxrStaticCacheState sStickyDxrStaticCache{};

        st.submittedDxrStaticSceneSerial = 0u;
        st.submittedDxrStaticWorldFence = 0u;
        st.submittedDxrStaticRange = {};
        ng.submittedDxrSkinnedParts.clear();
        ng.submittedDxrSkinnedSliceKeys.clear();
        ng.submittedDxrSkinnedPoseHashes.clear();
        ng.submittedDxrSkinnedVbResource = nullptr;
        ng.submittedDxrRiggedIbResource = nullptr;
        if ((!staticBuffersReady && !gpuSkinnedBuffersReady) ||
            (!swapChainBackBuffer && !frameSnapshotFlag) ||
            frameCubeSnapshotFlag ||
            !st.directPresentWorldStarted ||
            !FiredodoRenderBridge::getInstance().isDXREnabled() ||
            !pktSettings.renderDirectXRaytracing ||
            firedodoIsNativeRtxBudgetSuppressed())
        {
            ng.submittedDxrStaticParts.clear();
            ng.submittedDxrStaticSnapshotEpoch = 0u;
            sDxrStaticSnapCache.valid = false;
            sStickyDxrStaticCache.clear();
            return;
        }
        const auto& stagedPktIdxMap = !sDrawToStagedPacketIdx.empty() ? sDrawToStagedPacketIdx : sDrawToPacketIdx;
        auto populatePartMaterialAndExtras = [&](
            std::size_t di,
            const D3D12NativeMeshDrawItem& draw,
            FiredodoGpuInstanceMetaV1& meta,
            float (&hdrExtras)[4]) noexcept
        {
            if (bindlessActiveThisFrame && di < stagedPktIdxMap.size() &&
                stagedPktIdxMap[di] < sStagedDrawPackets.size())
            {
                const auto& pkt = sStagedDrawPackets[stagedPktIdxMap[di]];
                meta.baseColorHeapIdx = pkt.srvHeapIndices[0];
                meta.normalHeapIdx = pkt.srvHeapIndices[1];
                meta.ormHeapIdx = pkt.srvHeapIndices[2];
                meta.materialFlags = static_cast<U32>(pkt.texCoordScaleBias[3]);
                if (draw.pipelineKind == 2u)
                {
                    meta.materialFlags |= kMatFlagDxrAlphaBlend;
                }
                std::memcpy(meta.baseColor, pkt.baseColorFactor, 4u * sizeof(float));
                meta.uvScaleAndCutoff[0] = pkt.texCoordScaleBias[0];
                meta.uvScaleAndCutoff[1] = pkt.texCoordScaleBias[1];
                meta.uvScaleAndCutoff[2] = (draw.pipelineKind == 1u)
                    ? ((pkt.texCoordScaleBias[2] > 0.0f)
                        ? pkt.texCoordScaleBias[2]
                        : std::max(0.02f, draw.texCoordScaleBias[2]))
                    : ((draw.pipelineKind == 2u) ? 0.001f : 0.0f);
                meta.uvScaleAndCutoff[3] = std::clamp(pkt.materialParams[0], 0.001f, 1.0f);
                const bool isPbr = (meta.materialFlags & 32u) != 0u;
                bool legacyEmissiveActive = false;
                if (pkt.pbrEmissiveRgb[3] > 0.0f)
                {
                    hdrExtras[0] = std::max(0.0f, pkt.pbrEmissiveRgb[0]);
                    hdrExtras[1] = std::max(0.0f, pkt.pbrEmissiveRgb[1]);
                    hdrExtras[2] = std::max(0.0f, pkt.pbrEmissiveRgb[2]);
                }
                else if (!isPbr && (meta.materialFlags & 1024u) != 0u &&
                         (pkt.materialParams[2] > 0.0f || pkt.materialParams[2] < -1.001f))
                {
                    const float emStrength = (pkt.materialParams[2] > 0.0f)
                        ? pkt.materialParams[2]
                        : (-pkt.materialParams[2] - 1.0f);
                    hdrExtras[0] = std::max(0.0f, pkt.baseColorFactor[0]) * emStrength;
                    hdrExtras[1] = std::max(0.0f, pkt.baseColorFactor[1]) * emStrength;
                    hdrExtras[2] = std::max(0.0f, pkt.baseColorFactor[2]) * emStrength;
                    legacyEmissiveActive = (emStrength > 0.0f);
                }
                else if (!isPbr && (draw.materialFlags & kMatFlagUnlitFullbright) != 0u &&
                         pkt.materialParams[2] > 0.56f)
                {
                    // Legacy SL Fullbright+Glow stores 0.55f + hdrGlowEmissive without bit 1024u.
                    const float emStrength = pkt.materialParams[2] - 0.55f;
                    hdrExtras[0] = std::max(0.0f, pkt.baseColorFactor[0]) * emStrength;
                    hdrExtras[1] = std::max(0.0f, pkt.baseColorFactor[1]) * emStrength;
                    hdrExtras[2] = std::max(0.0f, pkt.baseColorFactor[2]) * emStrength;
                    legacyEmissiveActive = true;
                }
                hdrExtras[3] = isPbr ? std::clamp(pkt.materialParams[1], 0.0f, 1.0f) : 0.0f;
                // Wildfire R153 (PT Steg 1B): Pack secondary-hit normal-map flag and emissive texture slot into
                // unused upper bits of meta.samplerHeapIdx (bits 0..2 = sampler, bit 3 = hasEmissiveTex,
                // bit 4 = emissiveUsesBaseAlbedo, bits 16..30 = emissiveSrvSlot, bit 31 = hasNormalMap).
                {
                    const U32 sampBits = pkt.metaPacked[0] & 7u;
                    const U32 normSlotLow = meta.normalHeapIdx & 0xFFFFu;
                    const bool hasNormTex = ((meta.materialFlags & 1u) != 0u) && (normSlotLow >= 6u) && (normSlotLow < 32768u);
                    const U32 emSlot = (pkt.srvHeapIndices[3] >= 6u && pkt.srvHeapIndices[3] < 32768u)
                        ? pkt.srvHeapIndices[3]
                        : 0u;
                    const bool hasEmTex = (emSlot >= 6u) && (pkt.pbrEmissiveRgb[3] > 1.5f) && (pkt.pbrEmissiveRgb[3] < 2.5f);
                    const bool emModBase = (pkt.pbrEmissiveRgb[3] >= 2.5f) || legacyEmissiveActive;
                    meta.samplerHeapIdx =
                        sampBits |
                        (hasEmTex ? 8u : 0u) |
                        (emModBase ? 16u : 0u) |
                        (hasEmTex ? ((emSlot & 0x7FFFu) << 16u) : 0u) |
                        (hasNormTex ? 0x80000000u : 0u);
                }
                // Wildfire R151: Pack per-draw animated UV matrix index (SRV 8229u) into upper 16 bits
                // of meta.normalHeapIdx (unused by CSDxrBindlessTraceMain) so llSetTextureAnim foliage
                // casts live animated DXR shadows & reflections in lockstep with rasterized leaves.
                if (drawTexMatrixCountThisFrame > 0u && (pkt.metaPacked[0] & 4096u) != 0u)
                {
                    const U32 tmIdx =
                        ((pkt.metaPacked[0] >> 13u) & 7u) |
                        (((pkt.metaPacked[0] >> 19u) & 31u) << 3u) |
                        (((pkt.metaPacked[0] >> 27u) & 31u) << 8u);
                    if (tmIdx < drawTexMatrixCountThisFrame)
                    {
                        meta.normalHeapIdx = (meta.normalHeapIdx & 0xFFFFu) | 0x80000000u | ((tmIdx & 0x3FFFu) << 16u);
                    }
                }
            }
            else
            {
                meta.materialFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                if (draw.pipelineKind == 2u)
                {
                    meta.materialFlags |= kMatFlagDxrAlphaBlend;
                }
                meta.baseColorHeapIdx = resolveReadyWorldTexSlotLocal(draw.textureSlot, 2u, true, bindlessPrepStats);
                meta.normalHeapIdx = ((meta.materialFlags & 1u) != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.normalTextureSlot, 0u, false, bindlessPrepStats)
                    : 0u;
                meta.ormHeapIdx = ((meta.materialFlags & (2u | 8u)) != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.ormTextureSlot, 0u, true, bindlessPrepStats)
                    : 0u;
                std::memcpy(meta.baseColor, draw.baseColor.data(), 4u * sizeof(float));
                meta.uvScaleAndCutoff[0] = draw.texCoordScaleBias[0];
                meta.uvScaleAndCutoff[1] = draw.texCoordScaleBias[1];
                meta.uvScaleAndCutoff[2] = (draw.pipelineKind == 1u)
                    ? std::max(0.02f, draw.texCoordScaleBias[2])
                    : ((draw.pipelineKind == 2u) ? 0.001f : 0.0f);
                meta.uvScaleAndCutoff[3] = std::clamp(draw.materialParams[0], 0.001f, 1.0f);
                const bool isPbr = (meta.materialFlags & 32u) != 0u;
                bool legacyEmissiveActive = false;
                if (draw.pbrEmissiveRgb[3] > 0.0f)
                {
                    hdrExtras[0] = std::max(0.0f, draw.pbrEmissiveRgb[0]);
                    hdrExtras[1] = std::max(0.0f, draw.pbrEmissiveRgb[1]);
                    hdrExtras[2] = std::max(0.0f, draw.pbrEmissiveRgb[2]);
                }
                else if (!isPbr && (meta.materialFlags & 1024u) != 0u &&
                         (draw.materialParams[2] > 0.0f || draw.materialParams[2] < -1.001f))
                {
                    const float emStrength = (draw.materialParams[2] > 0.0f)
                        ? draw.materialParams[2]
                        : (-draw.materialParams[2] - 1.0f);
                    hdrExtras[0] = std::max(0.0f, draw.baseColor[0]) * emStrength;
                    hdrExtras[1] = std::max(0.0f, draw.baseColor[1]) * emStrength;
                    hdrExtras[2] = std::max(0.0f, draw.baseColor[2]) * emStrength;
                    legacyEmissiveActive = (emStrength > 0.0f);
                }
                else if (!isPbr && (draw.materialFlags & kMatFlagUnlitFullbright) != 0u &&
                         draw.materialParams[2] > 0.56f)
                {
                    const float emStrength = draw.materialParams[2] - 0.55f;
                    hdrExtras[0] = std::max(0.0f, draw.baseColor[0]) * emStrength;
                    hdrExtras[1] = std::max(0.0f, draw.baseColor[1]) * emStrength;
                    hdrExtras[2] = std::max(0.0f, draw.baseColor[2]) * emStrength;
                    legacyEmissiveActive = true;
                }
                hdrExtras[3] = isPbr ? std::clamp(draw.materialParams[1], 0.0f, 1.0f) : 0.0f;
                {
                    const U32 normSlotLow = meta.normalHeapIdx & 0xFFFFu;
                    const bool hasNormTex = ((meta.materialFlags & 1u) != 0u) && (normSlotLow >= 6u) && (normSlotLow < 32768u);
                    const U32 emSlot = (draw.emissiveTextureSlot != 0u && draw.pbrEmissiveRgb[3] > 1.5f && draw.pbrEmissiveRgb[3] < 2.5f)
                        ? resolveReadyWorldTexSlotLocal(draw.emissiveTextureSlot, 0u, true, bindlessPrepStats)
                        : 0u;
                    const bool hasEmTex = (emSlot >= 6u && emSlot < 32768u);
                    const bool emModBase = (draw.pbrEmissiveRgb[3] >= 2.5f) || legacyEmissiveActive;
                    meta.samplerHeapIdx =
                        (meta.samplerHeapIdx & 7u) |
                        (hasEmTex ? 8u : 0u) |
                        (emModBase ? 16u : 0u) |
                        (hasEmTex ? ((emSlot & 0x7FFFu) << 16u) : 0u) |
                        (hasNormTex ? 0x80000000u : 0u);
                }
                if (drawTexMatrixCountThisFrame > 0u && di < sDrawToTexMatrixMeta0Bits.size() &&
                    (sDrawToTexMatrixMeta0Bits[di] & 4096u) != 0u)
                {
                    const U32 tmBits = sDrawToTexMatrixMeta0Bits[di];
                    const U32 tmIdx =
                        ((tmBits >> 13u) & 7u) |
                        (((tmBits >> 19u) & 31u) << 3u) |
                        (((tmBits >> 27u) & 31u) << 8u);
                    if (tmIdx < drawTexMatrixCountThisFrame)
                    {
                        meta.normalHeapIdx = (meta.normalHeapIdx & 0xFFFFu) | 0x80000000u | ((tmIdx & 0x3FFFu) << 16u);
                    }
                }
            }
        };
        // Wildfire R159c: Raised from 4096 to 8192 so dense scenes (4500-6300 static draws) never drop
        // visible shadow casters or starve sStickyDxrStaticCache off-frustum casters during camera turns.
        constexpr std::size_t kMaxDxrStaticParts = 8192u;
        bool staticPartsFromCacheHit = false;
        if (staticBuffersReady && st.staticArenaUploadedGen == pktStaticArenaGeneration)
        {
            // Wildfire R159b: Prune or reset sStickyDxrStaticCache against exact GPU static-arena
            // vertex/index overwrites BEFORE sDxrStaticSnapCache reuse so a recycled VB/IB span can
            // NEVER be re-injected into the DXR TLAS (eliminating stretched shadow polygons on turns).
            {
                const auto& spanSt = staticArenaCopySpanState();
                const U64 curWriteSerial = spanSt.lastCommittedWriteSerial;
                const U64 curRecycleEpoch = firedodoQueryDirectNativeStaticArenaRecycleEpoch();
                const bool missedWriteCommit =
                    (sStickyDxrStaticCache.lastWriteSerial != 0u) &&
                    (curWriteSerial != sStickyDxrStaticCache.lastWriteSerial) &&
                    (curWriteSerial != sStickyDxrStaticCache.lastWriteSerial + 1u);
                const bool untrackedRecycle =
                    (sStickyDxrStaticCache.lastRecycleEpoch != 0u) &&
                    (curRecycleEpoch != sStickyDxrStaticCache.lastRecycleEpoch) &&
                    (curWriteSerial == sStickyDxrStaticCache.lastWriteSerial);
                const bool arenaTrimmed =
                    (st.staticArenaGpuUploadedVerts < sStickyDxrStaticCache.lastUploadedVerts) ||
                    (st.staticArenaGpuUploadedIndices < sStickyDxrStaticCache.lastUploadedIndices);
                const bool hardResetSticky =
                    worldTeleportedThisFrame ||
                    sStickyDxrStaticCache.arenaGen != pktStaticArenaGeneration ||
                    sStickyDxrStaticCache.staticVb != st.directPresentStaticVertexDefault ||
                    sStickyDxrStaticCache.staticIb != st.directPresentStaticIndexDefault ||
                    sStickyDxrStaticCache.bindlessActive != bindlessActiveThisFrame ||
                    (curWriteSerial != sStickyDxrStaticCache.lastWriteSerial && spanSt.lastCommittedResetAll) ||
                    missedWriteCommit ||
                    untrackedRecycle ||
                    arenaTrimmed;
                if (hardResetSticky)
                {
                    if (!sStickyDxrStaticCache.entries.empty())
                    {
                        sDxrStaticSnapCache.valid = false;
                    }
                    sStickyDxrStaticCache.clear();
                    sStickyDxrStaticCache.arenaGen = pktStaticArenaGeneration;
                    sStickyDxrStaticCache.staticVb = st.directPresentStaticVertexDefault;
                    sStickyDxrStaticCache.staticIb = st.directPresentStaticIndexDefault;
                    sStickyDxrStaticCache.bindlessActive = bindlessActiveThisFrame;
                    sStickyDxrStaticCache.lastWriteSerial = curWriteSerial;
                    sStickyDxrStaticCache.lastRecycleEpoch = curRecycleEpoch;
                    sStickyDxrStaticCache.lastUploadedVerts = st.staticArenaGpuUploadedVerts;
                    sStickyDxrStaticCache.lastUploadedIndices = st.staticArenaGpuUploadedIndices;
                }
                else if (curWriteSerial != sStickyDxrStaticCache.lastWriteSerial)
                {
                    const auto& vertWrites = spanSt.lastCommittedVertOverwrites;
                    const auto& idxWrites = spanSt.lastCommittedIdxOverwrites;
                    if (!sStickyDxrStaticCache.entries.empty() && (!vertWrites.empty() || !idxWrites.empty()))
                    {
                        auto overlapsSortedIntervals = [](
                            U32 rangeBegin,
                            U32 rangeCount,
                            const std::vector<StaticArenaOverwriteInterval>& ivs) noexcept -> bool {
                            if (rangeCount == 0u || ivs.empty()) return false;
                            const U64 end64 = static_cast<U64>(rangeBegin) + static_cast<U64>(rangeCount);
                            const U32 rangeEnd = (end64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<U32>(end64);
                            const auto it = std::upper_bound(
                                ivs.begin(),
                                ivs.end(),
                                rangeBegin,
                                [](U32 val, const StaticArenaOverwriteInterval& iv) noexcept {
                                    return val < iv.end;
                                });
                            return (it != ivs.end()) && (it->begin < rangeEnd);
                        };
                        bool erasedOverwrittenSticky = false;
                        for (auto it = sStickyDxrStaticCache.entries.begin(); it != sStickyDxrStaticCache.entries.end();)
                        {
                            const auto& r = it->second.part.range;
                            const U32 bv = static_cast<U32>(std::max<S32>(0, r.baseVertex));
                            if (overlapsSortedIntervals(bv, r.vertexCount, vertWrites) ||
                                overlapsSortedIntervals(r.firstIndex, r.indexCount, idxWrites))
                            {
                                it = sStickyDxrStaticCache.entries.erase(it);
                                erasedOverwrittenSticky = true;
                            }
                            else
                            {
                                ++it;
                            }
                        }
                        if (erasedOverwrittenSticky)
                        {
                            sDxrStaticSnapCache.valid = false;
                        }
                    }
                    sStickyDxrStaticCache.lastWriteSerial = curWriteSerial;
                    sStickyDxrStaticCache.lastRecycleEpoch = curRecycleEpoch;
                    sStickyDxrStaticCache.lastUploadedVerts = st.staticArenaGpuUploadedVerts;
                    sStickyDxrStaticCache.lastUploadedIndices = st.staticArenaGpuUploadedIndices;
                }
            }
            const double camOxD = std::isfinite(pktCamOrigin[0]) ? static_cast<double>(pktCamOrigin[0]) : 0.0;
            const double camOyD = std::isfinite(pktCamOrigin[1]) ? static_cast<double>(pktCamOrigin[1]) : 0.0;
            const double camOzD = std::isfinite(pktCamOrigin[2]) ? static_cast<double>(pktCamOrigin[2]) : 0.0;
            const S64 curCamCellX = static_cast<S64>(std::floor(camOxD * (1.0 / 6.0)));
            const S64 curCamCellY = static_cast<S64>(std::floor(camOyD * (1.0 / 6.0)));
            const S64 curCamCellZ = static_cast<S64>(std::floor(camOzD * (1.0 / 6.0)));

            U64 curMaterialDigest = 0xCBF29CE484222325ull;
            U64 curStaticCandCount = 0u;
            if (hasPrecomputedDxrStaticDigest)
            {
                curMaterialDigest = precomputedDxrStaticMaterialDigest;
                curStaticCandCount = precomputedDxrStaticCandCount;
            }
            else
            {
                auto splitmix64Snap = [](U64 x) noexcept -> U64 {
                    x += 0x9E3779B97F4A7C15ull;
                    x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
                    x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
                    return x ^ (x >> 31u);
                };
                auto mixSnapDigest = [](U64 h, U64 v) noexcept -> U64 {
                    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
                    return h;
                };
                auto fBits32 = [](float fv) noexcept -> U32 {
                    U32 b = 0u;
                    std::memcpy(&b, &fv, sizeof(b));
                    return (b == 0x80000000u) ? 0u : b;
                };
                U64 digestSum = 0u;
                U64 digestXor = 0u;
                for (std::size_t di = 0u; di < pktSceneDraws.size(); ++di)
                {
                    const auto& draw = pktSceneDraws[di];
                    // R84 (DXR 6.1) + Wildfire R156 (PT Steg 5): Allow static-arena terrain (192m) and
                    // InvSrcAlpha static translucent glass/curtains (48m / 512 cap, reflection-only 0x01u) into DXR TLAS.
                    const bool isDxrStaticBlendCand =
                        (draw.pipelineKind == 2u) &&
                        (draw.blendMode == 0u) &&
                        (draw.baseColor[3] >= 0.05f) &&
                        !draw.isTerrain;
                    if (!draw.useStaticArena || (draw.isTerrain && draw.dxrSliceVertexCount == 0u) ||
                        draw.isWater || draw.isWaterExclusion ||
                        draw.isParticle || draw.isHudAttachment ||
                        (draw.pipelineKind != 0u && draw.pipelineKind != 1u && !isDxrStaticBlendCand) ||
                        draw.riggedAvatarId != 0u ||
                        (draw.ditherCoverage255 != 0u && draw.ditherCoverage255 != 255u))
                    {
                        continue;
                    }
                    U64 dh = 0xCBF29CE484222325ull;
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(draw.firstIndex) << 32u) | static_cast<U32>(draw.baseVertex));
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(draw.indexCount) << 32u) | draw.dxrSliceVertexCount);
                    dh = mixSnapDigest(dh, draw.dxrSliceRevision);
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(draw.materialFlags) << 32u) | draw.textureSlot);
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(draw.normalTextureSlot) << 32u) | draw.ormTextureSlot);
                    if (bindlessActiveThisFrame && di < stagedPktIdxMap.size() &&
                        stagedPktIdxMap[di] < sStagedDrawPackets.size())
                    {
                        const auto& pkt = sStagedDrawPackets[stagedPktIdxMap[di]];
                        dh = mixSnapDigest(
                            dh,
                            (static_cast<U64>(pkt.srvHeapIndices[0]) << 32u) |
                            ((pkt.srvHeapIndices[1] & 0xFFFFu) << 16u) |
                            (pkt.srvHeapIndices[2] & 0xFFFFu));
                    }
                    else
                    {
                        auto slotStateBits = [&](U32 rawSlot) noexcept -> U64 {
                            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(rawSlot);
                            if (wi >= kDirectNativeWorldTexSlotCount) return 0u;
                            return (testWorldSlotBit(slotPacketValidBits, wi) ? 1u : 0u) |
                                   (testWorldSlotBit(slotExtentReadyBits, wi) ? 2u : 0u) |
                                   (testWorldSlotBit(slotNonBc5BindableBits, wi) ? 4u : 0u);
                        };
                        const U64 texReadyMask =
                            slotStateBits(draw.textureSlot) |
                            (slotStateBits(draw.normalTextureSlot) << 4u) |
                            (slotStateBits(draw.ormTextureSlot) << 8u) |
                            (slotStateBits(draw.emissiveTextureSlot) << 12u);
                        dh = mixSnapDigest(dh, texReadyMask);
                    }
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(fBits32(draw.baseColor[0])) << 32u) | fBits32(draw.baseColor[1]));
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(fBits32(draw.baseColor[2])) << 32u) | fBits32(draw.baseColor[3]));
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(fBits32(draw.pbrEmissiveRgb[0])) << 32u) | fBits32(draw.pbrEmissiveRgb[1]));
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(fBits32(draw.pbrEmissiveRgb[2])) << 32u) | fBits32(draw.pbrEmissiveRgb[3]));
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(fBits32(draw.materialParams[0])) << 32u) | fBits32(draw.materialParams[1]));
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(fBits32(draw.materialParams[2])) << 32u) | fBits32(draw.texCoordScaleBias[2]));
                    dh = mixSnapDigest(
                        dh,
                        (static_cast<U64>(fBits32(draw.texCoordScaleBias[0])) << 32u) | fBits32(draw.texCoordScaleBias[1]));
                    // R82 (D6): Match parallel digest (full 3x3 rotation, dynamic-caster flag, fine world pos)
                    // so moving doors/vehicles/attachments trigger immediate TLAS transform updates.
                    dh = mixSnapDigest(dh, draw.staticWorldTransformHash ^ (draw.isDynamicShadowCaster ? 0xA5A5A5A5ULL : 0ULL));
                    auto qRot10Snap = [](float fv) noexcept -> U64 {
                        return std::isfinite(fv) ? static_cast<U64>(static_cast<S64>(std::llround(static_cast<double>(fv) * 1024.0)) & 0xFFFFLL) : 0ULL;
                    };
                    const U64 rotPackA =
                        qRot10Snap(draw.worldMatrixCamRel[0]) |
                        (qRot10Snap(draw.worldMatrixCamRel[1]) << 16u) |
                        (qRot10Snap(draw.worldMatrixCamRel[2]) << 32u) |
                        (qRot10Snap(draw.worldMatrixCamRel[4]) << 48u);
                    const U64 rotPackB =
                        qRot10Snap(draw.worldMatrixCamRel[5]) |
                        (qRot10Snap(draw.worldMatrixCamRel[6]) << 16u) |
                        (qRot10Snap(draw.worldMatrixCamRel[8]) << 32u) |
                        (qRot10Snap(draw.worldMatrixCamRel[9]) << 48u);
                    dh = mixSnapDigest(dh, rotPackA);
                    dh = mixSnapDigest(dh, rotPackB ^ (qRot10Snap(draw.worldMatrixCamRel[10]) << 17u));
                    const double wx = static_cast<double>(draw.worldMatrixCamRel[3]) + camOxD;
                    const double wy = static_cast<double>(draw.worldMatrixCamRel[7]) + camOyD;
                    const double wz = static_cast<double>(draw.worldMatrixCamRel[11]) + camOzD;
                    const double posQuantScale = draw.isDynamicShadowCaster ? 128.0 : 32.0;
                    const S64 qwx = std::isfinite(wx) ? static_cast<S64>(std::llround(wx * posQuantScale)) : 0;
                    const S64 qwy = std::isfinite(wy) ? static_cast<S64>(std::llround(wy * posQuantScale)) : 0;
                    const S64 qwz = std::isfinite(wz) ? static_cast<S64>(std::llround(wz * posQuantScale)) : 0;
                    dh = mixSnapDigest(dh, static_cast<U64>(qwx));
                    dh = mixSnapDigest(dh, static_cast<U64>(qwy) ^ (static_cast<U64>(qwz) << 16u));
                    const U64 finalItemH = splitmix64Snap(dh);
                    digestSum += finalItemH;
                    digestXor ^= splitmix64Snap(finalItemH ^ 0x9E3779B97F4A7C15ull);
                    ++curStaticCandCount;
                }
                curMaterialDigest = mixSnapDigest(curMaterialDigest, digestSum);
                curMaterialDigest = mixSnapDigest(curMaterialDigest, digestXor);
                curMaterialDigest = mixSnapDigest(curMaterialDigest, curStaticCandCount);
                curMaterialDigest = mixSnapDigest(curMaterialDigest, sWorldTexRoleUpgradeEpoch);
            }
            // Wildfire R151: Track per-draw SRV-8229u matrix slot assignments so cache stays hot while
            // matrices animate on GPU in-place, yet immediately refreshes meta.normalHeapIdx if slots shift.
            if (dxrStaticTexMatrixDigestThisFrame != 0u)
            {
                curMaterialDigest ^= dxrStaticTexMatrixDigestThisFrame;
                curMaterialDigest *= 1099511628211ull;
            }
            // Wildfire R159f: Collect active punctual light world positions (up to 128) so compact enclosing
            // lamp housings (bollards, lanterns, sconces, spotlight cans) can be tagged noLocalLightShadowCaster
            // (0x03 mask: reflect + crisp sun shadow without self-shadowing their own local light) and invalidate
            // the static snapshot cache if lights move or spawn.
            struct DxrLocalLightWorldPos
            {
                float wx = 0.0f;
                float wy = 0.0f;
                float wz = 0.0f;
            };
            static thread_local std::vector<DxrLocalLightWorldPos> sActiveDxrLightWorldPos;
            sActiveDxrLightWorldPos.clear();
            if (pktPunctualLightsPtr && !pktPunctualLightsPtr->empty())
            {
                const std::size_t nLights = std::min<std::size_t>(pktPunctualLightsPtr->size(), kFiredodoMaxPunctualLights);
                sActiveDxrLightWorldPos.reserve(nLights);
                U64 lightHashSum = 0u;
                for (std::size_t li = 0u; li < nLights; ++li)
                {
                    const auto& pl = (*pktPunctualLightsPtr)[li];
                    if (pl.posCamRelAndRadius[3] <= 1e-4f) continue;
                    const float lwx = pl.posCamRelAndRadius[0] + pktCamOrigin[0];
                    const float lwy = pl.posCamRelAndRadius[1] + pktCamOrigin[1];
                    const float lwz = pl.posCamRelAndRadius[2] + pktCamOrigin[2];
                    if (!std::isfinite(lwx) || !std::isfinite(lwy) || !std::isfinite(lwz)) continue;
                    sActiveDxrLightWorldPos.push_back(DxrLocalLightWorldPos{lwx, lwy, lwz});
                    const S64 qlx = static_cast<S64>(std::llround(static_cast<double>(lwx) * 4.0));
                    const S64 qly = static_cast<S64>(std::llround(static_cast<double>(lwy) * 4.0));
                    const S64 qlz = static_cast<S64>(std::llround(static_cast<double>(lwz) * 4.0));
                    U64 lh = 0xCBF29CE484222325ull;
                    lh ^= static_cast<U64>(qlx) + 0x9E3779B97F4A7C15ull + (lh << 6u) + (lh >> 2u);
                    lh ^= static_cast<U64>(qly) + 0x9E3779B97F4A7C15ull + (lh << 6u) + (lh >> 2u);
                    lh ^= static_cast<U64>(qlz) + 0x9E3779B97F4A7C15ull + (lh << 6u) + (lh >> 2u);
                    lightHashSum += lh;
                }
                if (!sActiveDxrLightWorldPos.empty())
                {
                    curMaterialDigest ^= lightHashSum ^ (static_cast<U64>(sActiveDxrLightWorldPos.size()) << 40u);
                    curMaterialDigest *= 1099511628211ull;
                }
            }

            const bool snapBaseMatch =
                sDxrStaticSnapCache.valid &&
                sDxrStaticSnapCache.snapshotEpoch != 0u &&
                !worldTeleportedThisFrame &&
                ng.submittedDxrStaticParts.size() == sDxrStaticSnapCache.cachedPartCount &&
                sDxrStaticSnapCache.staticArenaGen == pktStaticArenaGeneration &&
                st.staticArenaGpuUploadedVerts >= sDxrStaticSnapCache.maxEndVert &&
                st.staticArenaGpuUploadedIndices >= sDxrStaticSnapCache.maxEndIdx &&
                sDxrStaticSnapCache.staticVb == st.directPresentStaticVertexDefault &&
                sDxrStaticSnapCache.staticIb == st.directPresentStaticIndexDefault &&
                sDxrStaticSnapCache.bindlessActive == bindlessActiveThisFrame;
            const bool exactSnapMatch =
                snapBaseMatch &&
                sDxrStaticSnapCache.staticCandCount == curStaticCandCount &&
                sDxrStaticSnapCache.camCellX == curCamCellX &&
                sDxrStaticSnapCache.camCellY == curCamCellY &&
                sDxrStaticSnapCache.camCellZ == curCamCellZ &&
                sDxrStaticSnapCache.fastMaterialDigest == curMaterialDigest;
            const double snapCamDx = camOxD - sDxrStaticSnapCache.lastCamX;
            const double snapCamDy = camOyD - sDxrStaticSnapCache.lastCamY;
            const double snapCamDz = camOzD - sDxrStaticSnapCache.lastCamZ;
            const bool snapCamMoved = (snapCamDx * snapCamDx + snapCamDy * snapCamDy + snapCamDz * snapCamDz) > (0.04 * 0.04);
            float curCamFwdX = -pktViewMatrix[8];
            float curCamFwdY = -pktViewMatrix[9];
            float curCamFwdZ = -pktViewMatrix[10];
            const float curCamFwdLenSq = curCamFwdX * curCamFwdX + curCamFwdY * curCamFwdY + curCamFwdZ * curCamFwdZ;
            const bool hasCurCamFwd = std::isfinite(curCamFwdLenSq) && curCamFwdLenSq > 1e-6f;
            if (hasCurCamFwd)
            {
                const float invCurFwdLen = 1.0f / std::sqrt(curCamFwdLenSq);
                curCamFwdX *= invCurFwdLen;
                curCamFwdY *= invCurFwdLen;
                curCamFwdZ *= invCurFwdLen;
            }
            const bool snapCamRotated =
                hasCurCamFwd &&
                sDxrStaticSnapCache.hasLastCamFwd &&
                ((curCamFwdX * sDxrStaticSnapCache.lastCamFwdX +
                  curCamFwdY * sDxrStaticSnapCache.lastCamFwdY +
                  curCamFwdZ * sDxrStaticSnapCache.lastCamFwdZ) < 0.9995f);
            const double buildCamDx = camOxD - sDxrStaticSnapCache.buildCamX;
            const double buildCamDy = camOyD - sDxrStaticSnapCache.buildCamY;
            const double buildCamDz = camOzD - sDxrStaticSnapCache.buildCamZ;
            const double buildCamDistSq =
                buildCamDx * buildCamDx + buildCamDy * buildCamDy + buildCamDz * buildCamDz;
            const bool movingGeomDigestUnchanged =
                sDxrStaticSnapCache.staticCandCount == curStaticCandCount &&
                sDxrStaticSnapCache.fastMaterialDigest == curMaterialDigest;
            // R82 (D6): Only reuse the cached DXR static snapshot while the camera moves if scene
            // geometry, materials, and object transforms are actually unchanged (never freeze moving
            // vehicles/doors/attachments for 60 frames when the digest changes!).
            const bool movingSnapReuse =
                snapBaseMatch &&
                !exactSnapMatch &&
                (snapCamMoved || snapCamRotated) &&
                (sDxrStaticSnapCache.cachedPartCount > 0u) &&
                movingGeomDigestUnchanged &&
                (buildCamDistSq <= 144.0);
            if (exactSnapMatch || movingSnapReuse)
            {
                staticPartsFromCacheHit = true;
                sDxrStaticSnapCache.movingReuseStreak = 0u;
                sDxrStaticSnapCache.lastCamX = camOxD;
                sDxrStaticSnapCache.lastCamY = camOyD;
                sDxrStaticSnapCache.lastCamZ = camOzD;
                if (exactSnapMatch && hasCurCamFwd)
                {
                    sDxrStaticSnapCache.lastCamFwdX = curCamFwdX;
                    sDxrStaticSnapCache.lastCamFwdY = curCamFwdY;
                    sDxrStaticSnapCache.lastCamFwdZ = curCamFwdZ;
                    sDxrStaticSnapCache.hasLastCamFwd = true;
                }
                ng.submittedDxrStaticSnapshotEpoch = sDxrStaticSnapCache.snapshotEpoch;
            }
            else
            {
                ng.submittedDxrStaticParts.clear();
                ng.submittedDxrStaticSnapshotEpoch = 0u;
                struct DxrStaticCandidate
                {
                    std::size_t drawIndex = 0u;
                    float camRelDist = 0.0f;
                    float centerDist = 0.0f;
                    float worldBoundRadius = 0.0f;
                    firedodo_dxr_static::GeometryRange range{};
                    std::array<float, 12> worldXform{};
                    std::array<float, 3> worldCenter{};
                    bool isAlphaBlend = false;
                };
                static thread_local std::vector<DxrStaticCandidate> sDxrStaticCandidates;
                static thread_local std::vector<DxrStaticCandidate> sDxrStaticBlendCandidates;
                sDxrStaticCandidates.clear();
                sDxrStaticBlendCandidates.clear();
                for (std::size_t di = 0u; di < pktSceneDraws.size(); ++di)
                {
                    const auto& draw = pktSceneDraws[di];
                    // R84 (DXR 6.1) + Wildfire R156 (PT Steg 5): Allow static-arena terrain (192m) and
                    // InvSrcAlpha static translucent glass/curtains (48m / 512 cap, reflection-only 0x01u) into DXR TLAS.
                    const bool isDxrStaticBlendCand =
                        (draw.pipelineKind == 2u) &&
                        (draw.blendMode == 0u) &&
                        (draw.baseColor[3] >= 0.05f) &&
                        !draw.isTerrain;
                    if (!draw.useStaticArena || (draw.isTerrain && draw.dxrSliceVertexCount == 0u) ||
                        draw.isWater || draw.isWaterExclusion ||
                        draw.isParticle || draw.isHudAttachment ||
                        (draw.pipelineKind != 0u && draw.pipelineKind != 1u && !isDxrStaticBlendCand) ||
                        draw.riggedAvatarId != 0u ||
                        (draw.ditherCoverage255 != 0u && draw.ditherCoverage255 != 255u))
                    {
                        continue;
                    }
                    const firedodo_dxr_static::GeometryRange range{
                        draw.firstIndex, draw.indexCount, draw.baseVertex,
                        draw.dxrSliceVertexCount, draw.dxrSliceRevision};
                    std::array<float, 12> partWorldXform{};
                    if (!firedodo_dxr_static::boundedRange(range, st.staticArenaGpuUploadedVerts,
                                                           st.staticArenaGpuUploadedIndices) ||
                        !firedodo_dxr_static::worldTransform(
                            draw.worldMatrixCamRel, pktCamOrigin, partWorldXform))
                    {
                        continue;
                    }
                    const auto& m = draw.worldMatrixCamRel;
                    float cx = m[3];
                    float cy = m[7];
                    float cz = m[11];
                    if (draw.hasLocalCenter &&
                        std::isfinite(draw.localCenter[0]) &&
                        std::isfinite(draw.localCenter[1]) &&
                        std::isfinite(draw.localCenter[2]))
                    {
                        const float lx = draw.localCenter[0];
                        const float ly = draw.localCenter[1];
                        const float lz = draw.localCenter[2];
                        cx += m[0] * lx + m[1] * ly + m[2] * lz;
                        cy += m[4] * lx + m[5] * ly + m[6] * lz;
                        cz += m[8] * lx + m[9] * ly + m[10] * lz;
                    }
                    const float rawCenterDist = std::sqrt(cx * cx + cy * cy + cz * cz);
                    const float safeCenterDist = std::isfinite(rawCenterDist) ? rawCenterDist : 0.0f;
                    const float hx = std::isfinite(draw.worldHalfExtents[0]) ? std::max(0.0f, draw.worldHalfExtents[0]) : 0.0f;
                    const float hy = std::isfinite(draw.worldHalfExtents[1]) ? std::max(0.0f, draw.worldHalfExtents[1]) : 0.0f;
                    const float hz = std::isfinite(draw.worldHalfExtents[2]) ? std::max(0.0f, draw.worldHalfExtents[2]) : 0.0f;
                    const float extRad = std::sqrt(hx * hx + hy * hy + hz * hz);
                    const float rawDist = rawCenterDist - extRad;
                    const float camRelDist = std::isfinite(rawDist)
                        ? rawDist
                        : (std::numeric_limits<float>::max)();
                    if (draw.isTerrain && camRelDist > 192.0f)
                    {
                        continue;
                    }
                    if (isDxrStaticBlendCand && camRelDist > 48.0f)
                    {
                        continue;
                    }
                    DxrStaticCandidate cand{
                        di, camRelDist, safeCenterDist,
                        std::isfinite(extRad) ? extRad : 0.0f,
                        range, partWorldXform,
                        {cx + pktCamOrigin[0], cy + pktCamOrigin[1], cz + pktCamOrigin[2]},
                        isDxrStaticBlendCand};
                    if (isDxrStaticBlendCand)
                    {
                        sDxrStaticBlendCandidates.push_back(cand);
                    }
                    else
                    {
                        sDxrStaticCandidates.push_back(cand);
                    }
                }
                constexpr std::size_t kMaxDxrStaticAlphaBlendParts = 512u;
                auto staticCandCloser = [](const DxrStaticCandidate& a, const DxrStaticCandidate& b) noexcept -> bool {
                    if (a.camRelDist != b.camRelDist)
                    {
                        return a.camRelDist < b.camRelDist;
                    }
                    if (a.isAlphaBlend != b.isAlphaBlend)
                    {
                        return !a.isAlphaBlend;
                    }
                    return a.drawIndex < b.drawIndex;
                };
                if (sDxrStaticBlendCandidates.size() > kMaxDxrStaticAlphaBlendParts)
                {
                    std::nth_element(
                        sDxrStaticBlendCandidates.begin(),
                        sDxrStaticBlendCandidates.begin() + static_cast<std::ptrdiff_t>(kMaxDxrStaticAlphaBlendParts),
                        sDxrStaticBlendCandidates.end(),
                        staticCandCloser);
                    sDxrStaticBlendCandidates.resize(kMaxDxrStaticAlphaBlendParts);
                }
                if (!sDxrStaticBlendCandidates.empty())
                {
                    sDxrStaticCandidates.insert(
                        sDxrStaticCandidates.end(),
                        sDxrStaticBlendCandidates.begin(),
                        sDxrStaticBlendCandidates.end());
                }
                const std::size_t stickyReservedSlots = 512u;
                const std::size_t maxVisibleStaticParts = kMaxDxrStaticParts - stickyReservedSlots;
                if (sDxrStaticCandidates.size() > maxVisibleStaticParts)
                {
                    std::nth_element(
                        sDxrStaticCandidates.begin(),
                        sDxrStaticCandidates.begin() + static_cast<std::ptrdiff_t>(maxVisibleStaticParts),
                        sDxrStaticCandidates.end(),
                        staticCandCloser);
                    sDxrStaticCandidates.resize(maxVisibleStaticParts);
                }
                const U64 curStickySerial = st.directPresentFrameSerial + 1u;
                auto captureSlotTexKey = [&](U32 rawSlot) noexcept -> U64 {
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(rawSlot);
                    if (wi < kDirectNativeWorldTexSlotCount)
                    {
                        return st.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
                    }
                    return 0u;
                };
                auto isSlotTexKeyLive = [&](U32 rawSlot, U64 storedKey) noexcept -> bool {
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(rawSlot);
                    if (wi < kDirectNativeWorldTexSlotCount)
                    {
                        return storedKey != 0u &&
                               st.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == storedKey;
                    }
                    return rawSlot < kDirectNativeWorldTexBaseSlot;
                };
                struct LiveStaticRangeSpan
                {
                    U32 begin = 0u;
                    U32 end = 0u;
                    U64 contentRev = 0u;
                };
                static thread_local std::vector<LiveStaticRangeSpan> sLiveVertSpans;
                static thread_local std::vector<LiveStaticRangeSpan> sLiveIdxSpans;
                static thread_local std::vector<U32> sLiveVertMaxEnd;
                static thread_local std::vector<U32> sLiveIdxMaxEnd;
                sLiveVertSpans.clear();
                sLiveIdxSpans.clear();
                sLiveVertSpans.reserve(sDxrStaticCandidates.size());
                sLiveIdxSpans.reserve(sDxrStaticCandidates.size());
                static thread_local std::unordered_map<StickyDxrStaticKey, U8, StickyDxrStaticKeyHash> sVisibleStickyKeys;
                sVisibleStickyKeys.clear();
                ng.submittedDxrStaticParts.reserve(std::min<std::size_t>(kMaxDxrStaticParts, sDxrStaticCandidates.size() + 256u));
                for (const auto& cand : sDxrStaticCandidates)
                {
                    const auto& draw = pktSceneDraws[cand.drawIndex];
                    {
                        const U32 bv = static_cast<U32>(std::max<S32>(0, cand.range.baseVertex));
                        const U64 vEnd64 = static_cast<U64>(bv) + static_cast<U64>(cand.range.vertexCount);
                        const U32 vEnd = (vEnd64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<U32>(vEnd64);
                        sLiveVertSpans.push_back(LiveStaticRangeSpan{bv, vEnd, cand.range.contentRevision});
                        const U64 iEnd64 = static_cast<U64>(cand.range.firstIndex) + static_cast<U64>(cand.range.indexCount);
                        const U32 iEnd = (iEnd64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<U32>(iEnd64);
                        sLiveIdxSpans.push_back(LiveStaticRangeSpan{cand.range.firstIndex, iEnd, cand.range.contentRevision});
                    }
                    FiredodoDxrStaticPartV1 part{};
                    part.range = cand.range;
                    std::memcpy(part.worldTransform, cand.worldXform.data(), sizeof(part.worldTransform));
                    part.worldCenter[0] = cand.worldCenter[0];
                    part.worldCenter[1] = cand.worldCenter[1];
                    part.worldCenter[2] = cand.worldCenter[2];
                    part.hasWorldCenter = true;
                    // I11 & I3a: Propagate true world AABB diameter from draw.worldHalfExtents because
                    // LLDrawable transforms carry unit scale (1,1,1), which otherwise collapses every
                    // static part radius to ~0.87 m in distant-foliage edge distance and emissive sizing.
                    if (cand.worldBoundRadius > 0.0f && std::isfinite(cand.worldBoundRadius))
                    {
                        part.skinnedAabbExtent = std::clamp(cand.worldBoundRadius * 2.0f, 0.001f, 1048.575f);
                    }
                    FiredodoGpuInstanceMetaV1 meta{};
                    meta.vbArenaKind = 1u;
                    meta.firstIndex = draw.firstIndex;
                    meta.baseVertex = draw.baseVertex;
                    populatePartMaterialAndExtras(cand.drawIndex, draw, meta, part.hdrMaterialExtras);
                    // Wildfire R154c + R159 + R159f: Preserve R153 secondary-hit normal/emissive/sampler bits in
                    // meta.samplerHeapIdx and assign 3-bit hardware DXR InstanceMask:
                    //   - fullbright / no-shadow / alpha-blend: 0x01u (reflection-only, no shadows)
                    //   - compact enclosing lamp housing (bollard, lantern, sconce, spotlight can): 0x03u
                    //     (reflection + crisp sun shadow, skips local punctual light self-shadowing on 0x04u)
                    //   - all other opaque/masked world geometry: 0x07u (reflection + sun + local light shadow)
                    part.noShadowCaster =
                        ((draw.materialFlags & (kMatFlagUnlitFullbright | kSceneRiggedNoShadowFlag)) != 0u) ||
                        cand.isAlphaBlend;
                    part.noLocalLightShadowCaster = false;
                    if (!part.noShadowCaster && !draw.isTerrain && !sActiveDxrLightWorldPos.empty())
                    {
                        const float hx = std::isfinite(draw.worldHalfExtents[0]) ? std::max(0.0f, draw.worldHalfExtents[0]) : 0.0f;
                        const float hy = std::isfinite(draw.worldHalfExtents[1]) ? std::max(0.0f, draw.worldHalfExtents[1]) : 0.0f;
                        const float hz = std::isfinite(draw.worldHalfExtents[2]) ? std::max(0.0f, draw.worldHalfExtents[2]) : 0.0f;
                        const float maxHalf = std::max({hx, hy, hz});
                        if (maxHalf > 1e-4f && maxHalf <= 1.25f)
                        {
                            const bool isSlenderLampPost = (hx <= 0.35f && hy <= 0.35f && hz <= 1.25f);
                            const float marginXy = 0.08f;
                            const float marginZ = isSlenderLampPost ? 0.18f : 0.08f;
                            const float cxW = part.worldCenter[0];
                            const float cyW = part.worldCenter[1];
                            const float czW = part.worldCenter[2];
                            for (const auto& lw : sActiveDxrLightWorldPos)
                            {
                                if (std::fabs(lw.wx - cxW) <= (hx + marginXy) &&
                                    std::fabs(lw.wy - cyW) <= (hy + marginXy) &&
                                    std::fabs(lw.wz - czW) <= (hz + marginZ))
                                {
                                    part.noLocalLightShadowCaster = true;
                                    break;
                                }
                            }
                        }
                    }
                    part.instanceMeta = meta;
                    ng.submittedDxrStaticParts.push_back(part);

                    // Retain opaque/alpha-masked walls, furniture, emissive lamps, and nearby static alpha-blend
                    // overlays (<= 24m) in sticky DXR TLAS cache so curtains/glass behind the camera stay visible
                    // in mirrors without bloating distant ANYHIT traversal.
                    const bool allowStickyStatic =
                        !draw.isTerrain &&
                        !draw.isDynamicShadowCaster &&
                        (!cand.isAlphaBlend || cand.camRelDist <= 24.0f);
                    if (allowStickyStatic)
                    {
                        const StickyDxrStaticKey skey{
                            cand.range.firstIndex, cand.range.baseVertex, cand.range.indexCount,
                            cand.range.vertexCount, cand.range.contentRevision, draw.staticWorldTransformHash};
                        sVisibleStickyKeys[skey] = 1u;
                        constexpr std::size_t kStickyDxrStaticMaxEntries = 4096u;
                        const bool alreadySticky =
                            (sStickyDxrStaticCache.entries.find(skey) != sStickyDxrStaticCache.entries.end());
                        if (cand.camRelDist <= 64.0f)
                        {
                            if (!alreadySticky && sStickyDxrStaticCache.entries.size() >= kStickyDxrStaticMaxEntries &&
                                cand.camRelDist <= 28.0f)
                            {
                                // Wildfire R159f: Replace the oldest off-frustum entry so nearby casters
                                // you walk up to (trees/arches/pillars) are never turned away by a full cache.
                                auto oldestIt = sStickyDxrStaticCache.entries.end();
                                U64 oldestSerial = curStickySerial;
                                for (auto eit = sStickyDxrStaticCache.entries.begin();
                                     eit != sStickyDxrStaticCache.entries.end(); ++eit)
                                {
                                    if (eit->second.lastSeenSerial < oldestSerial)
                                    {
                                        oldestSerial = eit->second.lastSeenSerial;
                                        oldestIt = eit;
                                    }
                                }
                                if (oldestIt != sStickyDxrStaticCache.entries.end())
                                {
                                    sStickyDxrStaticCache.entries.erase(oldestIt);
                                }
                            }
                            if (alreadySticky || sStickyDxrStaticCache.entries.size() < kStickyDxrStaticMaxEntries)
                            {
                                StickyDxrStaticEntry sentry{};
                                sentry.part = part;
                                // Clear per-frame tex-matrix indirection bit on cached off-frustum copy.
                                sentry.part.instanceMeta.normalHeapIdx &= 0x0000FFFFu;
                                sentry.lastSeenSerial = curStickySerial;
                                sentry.baseTexKey = captureSlotTexKey(sentry.part.instanceMeta.baseColorHeapIdx);
                                sentry.normTexKey = captureSlotTexKey(sentry.part.instanceMeta.normalHeapIdx);
                                sentry.ormTexKey = captureSlotTexKey(sentry.part.instanceMeta.ormHeapIdx);
                                const U32 emSlot = (sentry.part.instanceMeta.samplerHeapIdx >> 16u) & 0x7FFFu;
                                sentry.emTexKey = ((sentry.part.instanceMeta.samplerHeapIdx & 8u) != 0u)
                                    ? captureSlotTexKey(emSlot)
                                    : 0u;
                                sentry.isAlphaMasked = (draw.pipelineKind == 1u);
                                sentry.isAlphaBlend = cand.isAlphaBlend;
                                sStickyDxrStaticCache.entries[skey] = sentry;
                            }
                        }
                    }
                }
                // Merge nearby off-frustum static shadow casters retained from recent camera orientations
                // so rotating 360 deg never deletes walls, ceilings, pillars, or trees from DXR TLAS.
                if (!sStickyDxrStaticCache.entries.empty() && ng.submittedDxrStaticParts.size() < kMaxDxrStaticParts)
                {
                    auto prepareLiveSpanIndex = [](
                        std::vector<LiveStaticRangeSpan>& spans,
                        std::vector<U32>& maxEnd) {
                        std::sort(
                            spans.begin(),
                            spans.end(),
                            [](const LiveStaticRangeSpan& a, const LiveStaticRangeSpan& b) noexcept {
                                return (a.begin != b.begin) ? (a.begin < b.begin) : (a.end < b.end);
                            });
                        maxEnd.resize(spans.size());
                        U32 running = 0u;
                        for (std::size_t i = 0u; i < spans.size(); ++i)
                        {
                            running = std::max(running, spans[i].end);
                            maxEnd[i] = running;
                        }
                    };
                    auto conflictsWithLiveSpans = [](
                        U32 eBegin,
                        U32 eCount,
                        U64 eRev,
                        const std::vector<LiveStaticRangeSpan>& spans,
                        const std::vector<U32>& maxEnd) noexcept -> bool {
                        if (eCount == 0u || spans.empty()) return false;
                        const U64 eEnd64 = static_cast<U64>(eBegin) + static_cast<U64>(eCount);
                        const U32 eEnd = (eEnd64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<U32>(eEnd64);
                        const auto it = std::upper_bound(maxEnd.begin(), maxEnd.end(), eBegin);
                        for (std::size_t si = static_cast<std::size_t>(it - maxEnd.begin());
                             si < spans.size() && spans[si].begin < eEnd;
                             ++si)
                        {
                            if (spans[si].end > eBegin && spans[si].contentRev != eRev)
                            {
                                return true;
                            }
                        }
                        return false;
                    };
                    prepareLiveSpanIndex(sLiveVertSpans, sLiveVertMaxEnd);
                    prepareLiveSpanIndex(sLiveIdxSpans, sLiveIdxMaxEnd);

                    constexpr float kStickyRetainMaxDistSq = 56.0f * 56.0f;
                    constexpr float kStickyBlendMaxDistSq = 24.0f * 24.0f;
                    constexpr U64 kStickyRetainTtlFrames = 1800u;
                    constexpr std::size_t kStickyMaxInjectPerFrame = 1024u;
                    constexpr std::size_t kStickyMaxBlendInjectPerFrame = 96u;
                    struct OffFrustumCand
                    {
                        float distSq = 0.0f;
                        bool isAlphaBlend = false;
                        FiredodoDxrStaticPartV1 part{};
                    };
                    static thread_local std::vector<OffFrustumCand> sOffFrustumCands;
                    static thread_local std::vector<OffFrustumCand> sOffFrustumBlendCands;
                    sOffFrustumCands.clear();
                    sOffFrustumBlendCands.clear();
                    for (auto it = sStickyDxrStaticCache.entries.begin(); it != sStickyDxrStaticCache.entries.end();)
                    {
                        auto& entry = it->second;
                        const U32 eBv = static_cast<U32>(std::max<S32>(0, entry.part.range.baseVertex));
                        if (curStickySerial < entry.lastSeenSerial ||
                            (curStickySerial - entry.lastSeenSerial) > kStickyRetainTtlFrames ||
                            !firedodo_dxr_static::boundedRange(
                                entry.part.range, st.staticArenaGpuUploadedVerts, st.staticArenaGpuUploadedIndices) ||
                            conflictsWithLiveSpans(eBv, entry.part.range.vertexCount, entry.part.range.contentRevision, sLiveVertSpans, sLiveVertMaxEnd) ||
                            conflictsWithLiveSpans(entry.part.range.firstIndex, entry.part.range.indexCount, entry.part.range.contentRevision, sLiveIdxSpans, sLiveIdxMaxEnd))
                        {
                            it = sStickyDxrStaticCache.entries.erase(it);
                            continue;
                        }
                        const float dx = entry.part.worldCenter[0] - pktCamOrigin[0];
                        const float dy = entry.part.worldCenter[1] - pktCamOrigin[1];
                        const float dz = entry.part.worldCenter[2] - pktCamOrigin[2];
                        const float dSq = dx * dx + dy * dy + dz * dz;
                        const float entryMaxDistSq = entry.isAlphaBlend ? kStickyBlendMaxDistSq : kStickyRetainMaxDistSq;
                        if (!std::isfinite(dSq) || dSq > entryMaxDistSq)
                        {
                            it = sStickyDxrStaticCache.entries.erase(it);
                            continue;
                        }
                        if (dSq <= (24.0f * 24.0f))
                        {
                            // Keep nearby room walls/lamps/overlays behind the camera warm for mirrors without pinning distant sims.
                            entry.lastSeenSerial = curStickySerial;
                        }
                        if (sVisibleStickyKeys.find(it->first) == sVisibleStickyKeys.end())
                        {
                            FiredodoDxrStaticPartV1 safePart = entry.part;
                            const bool baseLive = isSlotTexKeyLive(safePart.instanceMeta.baseColorHeapIdx, entry.baseTexKey);
                            if ((entry.isAlphaMasked || entry.isAlphaBlend) && !baseLive)
                            {
                                ++it;
                                continue;
                            }
                            if (!baseLive)
                            {
                                safePart.instanceMeta.baseColorHeapIdx = 0u;
                            }
                            if (!isSlotTexKeyLive(safePart.instanceMeta.normalHeapIdx, entry.normTexKey))
                            {
                                safePart.instanceMeta.normalHeapIdx = 0u;
                                safePart.instanceMeta.materialFlags &= ~1u;
                                safePart.instanceMeta.samplerHeapIdx &= ~0x80000000u;
                            }
                            if (!isSlotTexKeyLive(safePart.instanceMeta.ormHeapIdx, entry.ormTexKey))
                            {
                                safePart.instanceMeta.ormHeapIdx = 0u;
                                safePart.instanceMeta.materialFlags &= ~(2u | 8u | 64u);
                            }
                            if ((safePart.instanceMeta.samplerHeapIdx & 8u) != 0u)
                            {
                                const U32 emSlot = (safePart.instanceMeta.samplerHeapIdx >> 16u) & 0x7FFFu;
                                if (!isSlotTexKeyLive(emSlot, entry.emTexKey))
                                {
                                    safePart.instanceMeta.samplerHeapIdx &= ~(8u | (0x7FFFu << 16u));
                                }
                            }
                            if (entry.isAlphaBlend)
                            {
                                sOffFrustumBlendCands.push_back(OffFrustumCand{dSq, true, safePart});
                            }
                            else
                            {
                                sOffFrustumCands.push_back(OffFrustumCand{dSq, false, safePart});
                            }
                        }
                        ++it;
                    }
                    const std::size_t budgetRem = std::min<std::size_t>(
                        kMaxDxrStaticParts - ng.submittedDxrStaticParts.size(), kStickyMaxInjectPerFrame);
                    const std::size_t blendBudget = std::min<std::size_t>(
                        sOffFrustumBlendCands.size(),
                        std::min<std::size_t>(kStickyMaxBlendInjectPerFrame, budgetRem / 4u));
                    const std::size_t opaqueBudget = budgetRem - blendBudget;
                    auto offFrustumCloser = [](const OffFrustumCand& a, const OffFrustumCand& b) noexcept {
                        return a.distSq < b.distSq;
                    };
                    if (sOffFrustumCands.size() > opaqueBudget)
                    {
                        std::nth_element(
                            sOffFrustumCands.begin(),
                            sOffFrustumCands.begin() + static_cast<std::ptrdiff_t>(opaqueBudget),
                            sOffFrustumCands.end(),
                            offFrustumCloser);
                        sOffFrustumCands.resize(opaqueBudget);
                    }
                    for (const auto& ofc : sOffFrustumCands)
                    {
                        ng.submittedDxrStaticParts.push_back(ofc.part);
                    }
                    const std::size_t remAfterOpaque = std::min<std::size_t>(
                        (budgetRem > sOffFrustumCands.size()) ? (budgetRem - sOffFrustumCands.size()) : 0u,
                        kStickyMaxBlendInjectPerFrame);
                    if (sOffFrustumBlendCands.size() > remAfterOpaque)
                    {
                        std::nth_element(
                            sOffFrustumBlendCands.begin(),
                            sOffFrustumBlendCands.begin() + static_cast<std::ptrdiff_t>(remAfterOpaque),
                            sOffFrustumBlendCands.end(),
                            offFrustumCloser);
                        sOffFrustumBlendCands.resize(remAfterOpaque);
                    }
                    for (const auto& ofc : sOffFrustumBlendCands)
                    {
                        ng.submittedDxrStaticParts.push_back(ofc.part);
                    }
                }
                if (ng.submittedDxrStaticParts.size() > 1u)
                {
                    std::sort(
                        ng.submittedDxrStaticParts.begin(),
                        ng.submittedDxrStaticParts.end(),
                        [](const FiredodoDxrStaticPartV1& a, const FiredodoDxrStaticPartV1& b) noexcept -> bool {
                            if (a.range.firstIndex != b.range.firstIndex)
                            {
                                return a.range.firstIndex < b.range.firstIndex;
                            }
                            if (a.range.baseVertex != b.range.baseVertex)
                            {
                                return a.range.baseVertex < b.range.baseVertex;
                            }
                            if (a.range.indexCount != b.range.indexCount)
                            {
                                return a.range.indexCount < b.range.indexCount;
                            }
                            if (a.range.vertexCount != b.range.vertexCount)
                            {
                                return a.range.vertexCount < b.range.vertexCount;
                            }
                            return a.range.contentRevision < b.range.contentRevision;
                        });
                }
                std::size_t snapMaxEndVert = 0u;
                std::size_t snapMaxEndIdx = 0u;
                for (const auto& part : ng.submittedDxrStaticParts)
                {
                    const std::size_t bv = static_cast<std::size_t>(std::max<S32>(0, part.range.baseVertex));
                    snapMaxEndVert = std::max(snapMaxEndVert, bv + part.range.vertexCount);
                    snapMaxEndIdx = std::max(snapMaxEndIdx, static_cast<std::size_t>(part.range.firstIndex) + part.range.indexCount);
                }
                sDxrStaticSnapCache.valid = true;
                if (++sDxrStaticSnapCache.snapshotEpoch == 0u)
                {
                    sDxrStaticSnapCache.snapshotEpoch = 1u;
                }
                sDxrStaticSnapCache.staticArenaGen = pktStaticArenaGeneration;
                sDxrStaticSnapCache.maxEndVert = snapMaxEndVert;
                sDxrStaticSnapCache.maxEndIdx = snapMaxEndIdx;
                sDxrStaticSnapCache.staticVb = st.directPresentStaticVertexDefault;
                sDxrStaticSnapCache.staticIb = st.directPresentStaticIndexDefault;
                sDxrStaticSnapCache.staticCandCount = curStaticCandCount;
                sDxrStaticSnapCache.camCellX = curCamCellX;
                sDxrStaticSnapCache.camCellY = curCamCellY;
                sDxrStaticSnapCache.camCellZ = curCamCellZ;
                sDxrStaticSnapCache.bindlessActive = bindlessActiveThisFrame;
                sDxrStaticSnapCache.fastMaterialDigest = curMaterialDigest;
                sDxrStaticSnapCache.staticGeomDigest = curMaterialDigest;
                sDxrStaticSnapCache.cachedPartCount = ng.submittedDxrStaticParts.size();
                sDxrStaticSnapCache.movingReuseStreak = 0u;
                sDxrStaticSnapCache.buildCamX = camOxD;
                sDxrStaticSnapCache.buildCamY = camOyD;
                sDxrStaticSnapCache.buildCamZ = camOzD;
                sDxrStaticSnapCache.lastCamX = camOxD;
                sDxrStaticSnapCache.lastCamY = camOyD;
                sDxrStaticSnapCache.lastCamZ = camOzD;
                if (hasCurCamFwd)
                {
                    sDxrStaticSnapCache.lastCamFwdX = curCamFwdX;
                    sDxrStaticSnapCache.lastCamFwdY = curCamFwdY;
                    sDxrStaticSnapCache.lastCamFwdZ = curCamFwdZ;
                    sDxrStaticSnapCache.hasLastCamFwd = true;
                }
                else
                {
                    sDxrStaticSnapCache.hasLastCamFwd = false;
                }
                ng.submittedDxrStaticSnapshotEpoch = ng.submittedDxrStaticParts.empty()
                    ? 0u
                    : sDxrStaticSnapCache.snapshotEpoch;
            }
        }
        else
        {
            ng.submittedDxrStaticParts.clear();
            ng.submittedDxrStaticSnapshotEpoch = 0u;
            sDxrStaticSnapCache.valid = false;
            sStickyDxrStaticCache.clear();
        }
        (void)staticPartsFromCacheHit;
        if (gpuSkinnedBuffersReady && gpuSkinBatch.plannedSkinnedCurrVb != nullptr &&
            gpuSkinBatch.plannedRiggedIb != nullptr &&
            gpuSkinBatch.totalSkinnedOutVerts >= 3u && gpuSkinBatch.totalRiggedIndices >= 3u)
        {
            struct SkinnedDxrCand
            {
                float distSq = 0.0f;
                std::size_t drawIdx = 0u;
                U64 avatarId = 0u;
                U32 indexCount = 0u;
                U8 avatarPassRank = 2u;
                bool isAlphaBlend = false;
            };
            static thread_local std::vector<SkinnedDxrCand> sSkinnedDxrCands;
            sSkinnedDxrCands.clear();
            for (std::size_t di = 0u; di < pktSceneDraws.size(); ++di)
            {
                const auto& draw = pktSceneDraws[di];
                // Admit nearby rigged/avatar InvSrcAlpha alpha-blend parts (hair, sheer clothing, lashes)
                // as reflection-only DXR overlays (kMatFlagDxrAlphaBlend, InstanceMask=0x01u) so avatars
                // do not lose translucent hair or garments inside DXR mirrors.
                const bool isDxrSkinnedBlendCand =
                    (draw.pipelineKind == 2u) &&
                    (draw.blendMode == 0u) &&
                    (draw.baseColor[3] >= 0.05f);
                if ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) == 0u ||
                    draw.indexCount < 3u ||
                    draw.dxrSliceVertexCount < 3u ||
                    draw.baseVertex < 0 ||
                    draw.isTerrain || draw.isWater || draw.isWaterExclusion ||
                    draw.isParticle || draw.isHudAttachment ||
                    (draw.pipelineKind != 0u && draw.pipelineKind != 1u && !isDxrSkinnedBlendCand) ||
                    (draw.ditherCoverage255 != 0u && draw.ditherCoverage255 != 255u))
                {
                    continue;
                }
                const std::size_t endVert =
                    static_cast<std::size_t>(draw.baseVertex) + draw.dxrSliceVertexCount;
                const std::size_t endIdx =
                    static_cast<std::size_t>(draw.firstIndex) + draw.indexCount;
                if (endVert > static_cast<std::size_t>(gpuSkinBatch.totalSkinnedOutVerts) ||
                    endIdx > static_cast<std::size_t>(gpuSkinBatch.totalRiggedIndices))
                {
                    continue;
                }
                float dSq = 0.0f;
                if (draw.hasRiggedSortAnchor)
                {
                    const float dx = draw.riggedSortAnchorCamRel[0];
                    const float dy = draw.riggedSortAnchorCamRel[1];
                    const float dz = draw.riggedSortAnchorCamRel[2];
                    dSq = dx * dx + dy * dy + dz * dz;
                }
                else if (draw.hasLocalCenter)
                {
                    const auto& m = draw.worldMatrixCamRel;
                    const float cx = m[0] * draw.localCenter[0] + m[1] * draw.localCenter[1] + m[2] * draw.localCenter[2] + m[3];
                    const float cy = m[4] * draw.localCenter[0] + m[5] * draw.localCenter[1] + m[6] * draw.localCenter[2] + m[7];
                    const float cz = m[8] * draw.localCenter[0] + m[9] * draw.localCenter[1] + m[10] * draw.localCenter[2] + m[11];
                    dSq = cx * cx + cy * cy + cz * cz;
                }
                else
                {
                    const float dx = draw.worldMatrixCamRel[3];
                    const float dy = draw.worldMatrixCamRel[7];
                    const float dz = draw.worldMatrixCamRel[11];
                    dSq = dx * dx + dy * dy + dz * dz;
                }
                if (isDxrSkinnedBlendCand && (!std::isfinite(dSq) || dSq > (28.0f * 28.0f)))
                {
                    continue;
                }
                sSkinnedDxrCands.push_back(SkinnedDxrCand{
                    dSq, di, draw.riggedAvatarId, draw.indexCount,
                    static_cast<U8>(isDxrSkinnedBlendCand ? 3u : 2u),
                    isDxrSkinnedBlendCand});
            }
            // Wildfire R156 (PT Steg 5 + Steg 6): Scale skinned BLAS part budget dynamically by active
            // quality tier (128 / 192 / 256) and apply two-pass avatar-fair prioritization so up to 12
            // opaque/masked submeshes (rank 0) and up to 6 alpha-blend submeshes (rank 1) per nearby
            // avatar (<= 28m) are guaranteed without alpha-blend ever evicting solid avatar bodies.
            const std::size_t maxDxrSkinnedParts = std::clamp<std::size_t>(
                static_cast<std::size_t>(firedodoGetActiveDxrSkinnedPartCap()), 128u, 256u);
            constexpr float kAvatarFairRadiusSq = 28.0f * 28.0f;
            constexpr std::size_t kAvatarFairGuaranteedParts = 12u;
            constexpr std::size_t kAvatarFairGuaranteedBlendParts = 6u;
            if (sSkinnedDxrCands.size() > maxDxrSkinnedParts)
            {
                std::sort(
                    sSkinnedDxrCands.begin(),
                    sSkinnedDxrCands.end(),
                    [](const SkinnedDxrCand& a, const SkinnedDxrCand& b) noexcept {
                        if (a.avatarId != b.avatarId) return a.avatarId < b.avatarId;
                        if (a.isAlphaBlend != b.isAlphaBlend) return !a.isAlphaBlend;
                        if (a.indexCount != b.indexCount) return a.indexCount > b.indexCount;
                        if (a.distSq != b.distSq) return a.distSq < b.distSq;
                        return a.drawIdx < b.drawIdx;
                    });
                std::size_t i = 0u;
                while (i < sSkinnedDxrCands.size())
                {
                    const U64 grpAvatar = sSkinnedDxrCands[i].avatarId;
                    std::size_t j = i + 1u;
                    float minGroupDistSq = sSkinnedDxrCands[i].distSq;
                    while (j < sSkinnedDxrCands.size() && sSkinnedDxrCands[j].avatarId == grpAvatar)
                    {
                        if (sSkinnedDxrCands[j].distSq < minGroupDistSq)
                        {
                            minGroupDistSq = sSkinnedDxrCands[j].distSq;
                        }
                        ++j;
                    }
                    if (grpAvatar == 0u)
                    {
                        for (std::size_t k = i; k < j; ++k)
                        {
                            if (sSkinnedDxrCands[k].distSq <= kAvatarFairRadiusSq)
                            {
                                sSkinnedDxrCands[k].avatarPassRank = sSkinnedDxrCands[k].isAlphaBlend ? 1u : 0u;
                            }
                        }
                    }
                    else if (minGroupDistSq <= kAvatarFairRadiusSq)
                    {
                        std::size_t opaqueGranted = 0u;
                        std::size_t blendGranted = 0u;
                        for (std::size_t k = i; k < j; ++k)
                        {
                            if (!sSkinnedDxrCands[k].isAlphaBlend && opaqueGranted < kAvatarFairGuaranteedParts)
                            {
                                sSkinnedDxrCands[k].avatarPassRank = 0u;
                                ++opaqueGranted;
                            }
                            else if (sSkinnedDxrCands[k].isAlphaBlend && blendGranted < kAvatarFairGuaranteedBlendParts)
                            {
                                sSkinnedDxrCands[k].avatarPassRank = 1u;
                                ++blendGranted;
                            }
                        }
                    }
                    i = j;
                }
            }
            auto skinnedCandCloser = [](const SkinnedDxrCand& a, const SkinnedDxrCand& b) noexcept {
                if (a.avatarPassRank != b.avatarPassRank) return a.avatarPassRank < b.avatarPassRank;
                if (a.distSq != b.distSq) return a.distSq < b.distSq;
                if (a.indexCount != b.indexCount) return a.indexCount > b.indexCount;
                return a.drawIdx < b.drawIdx;
            };
            if (sSkinnedDxrCands.size() > maxDxrSkinnedParts)
            {
                std::partial_sort(
                    sSkinnedDxrCands.begin(),
                    sSkinnedDxrCands.begin() + static_cast<std::ptrdiff_t>(maxDxrSkinnedParts),
                    sSkinnedDxrCands.end(),
                    skinnedCandCloser);
                sSkinnedDxrCands.resize(maxDxrSkinnedParts);
            }
            else if (sSkinnedDxrCands.size() > 1u)
            {
                std::sort(sSkinnedDxrCands.begin(), sSkinnedDxrCands.end(), skinnedCandCloser);
            }
            for (const SkinnedDxrCand& sc : sSkinnedDxrCands)
            {
                const std::size_t di = sc.drawIdx;
                const auto& draw = pktSceneDraws[di];
                FiredodoDxrStaticPartV1 part{};
                const U64 poseRev = (draw.dxrSliceRevision != 0u) ? draw.dxrSliceRevision : 1ull;
                part.range = firedodo_dxr_static::GeometryRange{
                    draw.firstIndex, draw.indexCount, draw.baseVertex,
                    draw.dxrSliceVertexCount, poseRev};
                static constexpr float kIdentity3x4[12] = {
                    1.0f, 0.0f, 0.0f, 0.0f,
                    0.0f, 1.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, 1.0f, 0.0f};
                std::memcpy(part.worldTransform, kIdentity3x4, sizeof(part.worldTransform));
                FiredodoGpuInstanceMetaV1 meta{};
                meta.vbArenaKind = 2u;
                meta.firstIndex = draw.firstIndex;
                meta.baseVertex = draw.baseVertex;
                populatePartMaterialAndExtras(di, draw, meta, part.hdrMaterialExtras);
                // Wildfire R154c: Store skinned AABB diagonal extent and live world center on the part struct
                // instead of clobbering R153 normal/emissive/sampler bits in meta.samplerHeapIdx, and carry
                // fullbright / kSceneRiggedNoShadowFlag into DXR InstanceMask (0x01 vs 0x03).
                const float shx = std::isfinite(draw.worldHalfExtents[0]) ? std::max(0.0f, draw.worldHalfExtents[0]) : 0.0f;
                const float shy = std::isfinite(draw.worldHalfExtents[1]) ? std::max(0.0f, draw.worldHalfExtents[1]) : 0.0f;
                const float shz = std::isfinite(draw.worldHalfExtents[2]) ? std::max(0.0f, draw.worldHalfExtents[2]) : 0.0f;
                const float extDiag = std::sqrt(shx * shx + shy * shy + shz * shz);
                part.skinnedAabbExtent = std::clamp(extDiag, 0.001f, 1048.575f);
                if (draw.hasRiggedSortAnchor)
                {
                    part.worldCenter[0] = draw.riggedSortAnchorCamRel[0] + pktCamOrigin[0];
                    part.worldCenter[1] = draw.riggedSortAnchorCamRel[1] + pktCamOrigin[1];
                    part.worldCenter[2] = draw.riggedSortAnchorCamRel[2] + pktCamOrigin[2];
                    part.hasWorldCenter = true;
                }
                else
                {
                    part.worldCenter[0] = draw.worldMatrixCamRel[3] + pktCamOrigin[0];
                    part.worldCenter[1] = draw.worldMatrixCamRel[7] + pktCamOrigin[1];
                    part.worldCenter[2] = draw.worldMatrixCamRel[11] + pktCamOrigin[2];
                    part.hasWorldCenter = true;
                }
                part.noShadowCaster =
                    ((draw.materialFlags & (kMatFlagUnlitFullbright | kSceneRiggedNoShadowFlag)) != 0u) ||
                    sc.isAlphaBlend;
                part.instanceMeta = meta;
                ng.submittedDxrSkinnedParts.push_back(part);
                ng.submittedDxrSkinnedSliceKeys.push_back(draw.dxrSliceSourceVbo);
                ng.submittedDxrSkinnedPoseHashes.push_back(poseRev);
            }
            if (!ng.submittedDxrSkinnedParts.empty())
            {
                ng.submittedDxrSkinnedVbResource = gpuSkinBatch.plannedSkinnedCurrVb;
                ng.submittedDxrRiggedIbResource = gpuSkinBatch.plannedRiggedIb;
            }
        }
        if (!ng.submittedDxrStaticParts.empty())
        {
            const auto& firstPart = ng.submittedDxrStaticParts[0];
            st.submittedDxrStaticRange = firstPart.range;
            std::memcpy(
                st.submittedDxrStaticWorldTransform.data(),
                firstPart.worldTransform,
                sizeof(st.submittedDxrStaticWorldTransform));
            st.submittedDxrStaticWorldFence = worldFenceVal;
            st.submittedDxrStaticSceneSerial = targetSerial;
        }
        else if (!ng.submittedDxrSkinnedParts.empty())
        {
            st.submittedDxrStaticWorldFence = worldFenceVal;
            st.submittedDxrStaticSceneSerial = targetSerial;
        }
        if (!ng.submittedDxrStaticParts.empty() || !ng.submittedDxrSkinnedParts.empty())
        {
            // Keep world textures referenced by DXR reflections/shadows (including off-frustum
            // pktIdx==0xFFFFFFFF draws and sticky mirror-room parts) marked live every frame so
            // the VRAM budget sweeper does not evict & re-upload them into fallback tex=2.
            static thread_local WorldSlotBitset sDxrUsedOtherBits{};
            static thread_local WorldSlotBitset sDxrUsedNormalBits{};
            sDxrUsedOtherBits.fill(0u);
            sDxrUsedNormalBits.fill(0u);
            auto noteDxrPartTextures = [](const std::vector<FiredodoDxrStaticPartV1>& parts) noexcept {
                for (const auto& part : parts)
                {
                    const auto& meta = part.instanceMeta;
                    auto markSlot = [](U32 rawSlot, WorldSlotBitset& dstBits) noexcept {
                        if (rawSlot >= kDirectNativeWorldTexBaseSlot)
                        {
                            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(rawSlot);
                            if (wi < kDirectNativeWorldTexSlotCount)
                            {
                                setWorldSlotBit(dstBits, wi);
                            }
                        }
                    };
                    markSlot(meta.baseColorHeapIdx, sDxrUsedOtherBits);
                    if ((meta.materialFlags & 1u) != 0u)
                    {
                        markSlot(meta.normalHeapIdx & 0xFFFFu, sDxrUsedNormalBits);
                    }
                    if ((meta.materialFlags & (2u | 8u)) != 0u)
                    {
                        markSlot(meta.ormHeapIdx, sDxrUsedOtherBits);
                    }
                    if ((meta.samplerHeapIdx & 8u) != 0u)
                    {
                        markSlot((meta.samplerHeapIdx >> 16u) & 0x7FFFu, sDxrUsedOtherBits);
                    }
                }
            };
            noteDxrPartTextures(ng.submittedDxrStaticParts);
            noteDxrPartTextures(ng.submittedDxrSkinnedParts);
            const U64 curDxrTexFrame = activeViewerFrameCount64();
            {
                WorldTexRegistryLockGuard regLock(st);
                for (std::size_t wordIdx = 0u; wordIdx < kWorldBitWords; ++wordIdx)
                {
                    U64 w = sDxrUsedOtherBits[wordIdx] | sDxrUsedNormalBits[wordIdx];
                    while (w != 0u)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, w);
                        w &= (w - 1ull);
                        const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                        if (wi < kDirectNativeWorldTexSlotCount &&
                            st.directPresentWorldTexKey[wi] != 0u &&
                            st.directPresentWorldTexLastUsedFrame[wi] != curDxrTexFrame)
                        {
                            st.directPresentWorldTexLastUsedFrame[wi] = curDxrTexFrame;
                            st.directPresentWorldTexLru[wi] = ++st.directPresentWorldTexLruClock;
                        }
                    }
                }
            }
            if (submittedWorldTextures)
            {
                for (std::size_t wordIdx = 0u; wordIdx < kWorldBitWords; ++wordIdx)
                {
                    U64 wn = sDxrUsedNormalBits[wordIdx];
                    while (wn != 0u)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, wn);
                        wn &= (wn - 1ull);
                        const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                        if (wi < kDirectNativeWorldTexSlotCount)
                        {
                            submittedWorldTextures->note(
                                firedodoWorldTexPoolIdxToSrvSlot(wi), D3D12WorldTextureUseSample::Normal);
                        }
                    }
                    U64 wo = sDxrUsedOtherBits[wordIdx];
                    while (wo != 0u)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, wo);
                        wo &= (wo - 1ull);
                        const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                        if (wi < kDirectNativeWorldTexSlotCount)
                        {
                            submittedWorldTextures->note(
                                firedodoWorldTexPoolIdxToSrvSlot(wi), D3D12WorldTextureUseSample::Other);
                        }
                    }
                }
            }
        }
    }

    void DirectNativePresentRecorder::recordDirectUiLayerOnList(ID3D12GraphicsCommandList* targetUiCmdList) noexcept
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
        const auto& pktWaterExclVerts = *pktWaterExclVertsPtr;
        const auto& pktWaterExclIndices = *pktWaterExclIndicesPtr;
        const auto& pktWaterExclDraws = *pktWaterExclDrawsPtr;
        const auto& pktSelectionOutlineVerts = *pktSelectionOutlineVertsPtr;
        const auto& pktSelectionFaceOverlay = *pktSelectionFaceOverlayPtr;
        const auto& pktSelectionOutlines = *pktSelectionOutlinesPtr;
        const auto& pktSelectionMeshVerts = *pktSelectionMeshVertsPtr;
        const auto& pktSelectionMeshIndices = *pktSelectionMeshIndicesPtr;
        const auto& pktRegionWaterEntries = *pktRegionWaterEntriesPtr;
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
        (void)staticArenaBatch; (void)gpuSkinBatch;
        (void)pktSettings; (void)pktSceneDraws; (void)pktImpostorVerts; (void)pktImpostorIndices;
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto runUiClear = [&](ID3D12GraphicsCommandList* cl) noexcept {
            static constexpr float kTransparentUiClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            cl->ClearRenderTargetView(uiLayerRtv, kTransparentUiClear, 0u, nullptr);
            if (!uiDepthResolvedThisFrame && st.directPresentUiDepthD3D12 != nullptr)
            {
                cl->ClearDepthStencilView(uiDsv, D3D12_CLEAR_FLAG_DEPTH, mainDepthClear, 0u, 0u, nullptr);
            }
        };
        if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
        {
            using namespace firedodo_d3d12_render_graph;
            static thread_local FiredodoRenderGraph sUiClearRg{};
            sUiClearRg.reset();

            RgResourceDesc uiDesc{};
            uiDesc.name = "DirectPresentUiLayer";
            uiDesc.resource = st.directPresentUiLayerD3D12;
            uiDesc.initialAccess = RgResourceAccess::ShaderReadAll;
            uiDesc.finalAccess = RgResourceAccess::RenderTarget;
            uiDesc.isPersistentHistory = true;
            uiDesc.isAliasEligible = false;
            const std::uint32_t rUi = sUiClearRg.declareResource(uiDesc);

            const RgPassAccess rtAcc[1] = {{rUi, RgResourceAccess::RenderTarget}};
            auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                (*static_cast<decltype(&runUiClear)>(raw))(cl);
            };
            (void)sUiClearRg.addPass(
                "Main_UiLayerPrepareAndClear", RgQueueKind::Direct, rtAcc, 1u, tramp, &runUiClear);
            if (sUiClearRg.compile(false))
            {
                sUiClearRg.execute(
                    targetUiCmdList, false,
                    &perf.resourceBarrierCalls,
                    &perf.resourceTransitionsCount);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgAlphaWaterExec.fetch_add(1u, std::memory_order_relaxed);
                firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(1u, std::memory_order_relaxed);
            }
        }
        else
        {
            D3D12_RESOURCE_BARRIER uiToRt = {};
            uiToRt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            uiToRt.Transition.pResource = st.directPresentUiLayerD3D12;
            uiToRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            uiToRt.Transition.StateBefore =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            uiToRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            targetUiCmdList->ResourceBarrier(1u, &uiToRt);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            runUiClear(targetUiCmdList);
        }

        // Unified global descriptor heaps remain bound; restore main graphics root signature, frame CBV, and UI render targets.
        targetUiCmdList->SetGraphicsRootSignature(st.directPresentRootSig);
        if (st.directPresentFrameCbvUpload[slot])
        {
            targetUiCmdList->SetGraphicsRootConstantBufferView(
                3u, st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
        }
        targetUiCmdList->SetGraphicsRootDescriptorTable(2u, srvGpuHandle(5u));
        targetUiCmdList->SetGraphicsRootDescriptorTable(4u, defaultWhiteSrv);
        targetUiCmdList->SetGraphicsRootDescriptorTable(5u, defaultWhiteSrv);
        targetUiCmdList->SetGraphicsRootDescriptorTable(6u, defaultWhiteSrv);
        targetUiCmdList->SetGraphicsRootDescriptorTable(7u, srvGpuHandle(kDirectNativeLocalProbeSrvSlot));
        targetUiCmdList->RSSetViewports(1u, &outputVpDesc);
        targetUiCmdList->RSSetScissorRects(1u, &outputScissor);
        targetUiCmdList->OMSetRenderTargets(1u, &uiLayerRtv, FALSE, &uiDsv);

        const auto& faceSelection = pktSelectionFaceOverlay;
        if (renderUiOverlaysAndSelection && !zeroGlStartupOrDisconnected && st.directPresentWorldStarted && dynamicBuffersReady && faceSelection.indexCount != 0u &&
            st.directPresentFaceSelectionPso && faceSelection.textureKey != 0u &&
            drawPacketMatchesWorldTextureSlot(faceSelection.textureSlot))
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(faceSelection.textureSlot);
            bool faceTexReady = false;
            if (wi < kDirectNativeWorldTexSlotCount)
            {
                WorldTexRegistryLockGuard regLock(st);
                faceTexReady =
                    st.directPresentWorldTexKey[wi] == faceSelection.textureKey &&
                    st.directPresentWorldTexResourceInSrvState[wi] &&
                    st.directPresentWorldTexSubmittedExtent[wi] != 0u;
            }
            if (faceTexReady)
            {
                targetUiCmdList->SetPipelineState(st.directPresentFaceSelectionPso);
                targetUiCmdList->IASetVertexBuffers(0u, 1u, &dynamicVbv);
                targetUiCmdList->IASetIndexBuffer(&dynamicIbv);
                targetUiCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                targetUiCmdList->SetGraphicsRoot32BitConstants(0u, 16u, unjitteredViewProj.data(), 0u);
                targetUiCmdList->SetGraphicsRootDescriptorTable(1u, srvGpuHandle(faceSelection.textureSlot));
                targetUiCmdList->DrawIndexedInstanced(faceSelection.indexCount, 1u, faceSelection.firstIndex, 0, 0u);
                ++perf.psoSwitchCount;
                ++perf.rootDescTableCalls;
                if (submittedWorldTextures)
                {
                    submittedWorldTextures->note(faceSelection.textureSlot, D3D12WorldTextureUseSample::Other);
                }
            }
        }

        // R106: In zero-GL native UI mode, render_hud_elements() already invokes
        // LLSelectMgr::renderSilhouettes(false) via the D3D12 UI engine (soft stock glow ribbons
        // for prims + wireframe for meshes). Skip directPresentSelectionOutlinePso when zeroGlNativeUi
        // is active so hard stippled wireframe lines are never double-drawn over prim selection ribbons.
        if (renderUiOverlaysAndSelection && !zeroGlStartupOrDisconnected && !zeroGlNativeUi && st.directPresentWorldStarted && !pktSelectionOutlineVerts.empty() &&
            st.directPresentSelectionOutlinePso)
        {
            const auto& selection = pktSelectionOutlineVerts;
            const U32 vertexBytes = static_cast<U32>(selection.size() * sizeof(FiredodoD3D12SelectionVertex));
            if (ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    vertexBytes,
                    st.directPresentSelectionUpload[slot],
                    st.directPresentSelectionUploadCapBytes[slot],
                    &st.directPresentSelectionMapped[slot]))
            {
                std::memcpy(st.directPresentSelectionMapped[slot], selection.data(), vertexBytes);
                const D3D12_VERTEX_BUFFER_VIEW selectionVbv = {
                    st.directPresentSelectionUpload[slot]->GetGPUVirtualAddress(),
                    vertexBytes,
                    sizeof(FiredodoD3D12SelectionVertex)};
                targetUiCmdList->SetPipelineState(st.directPresentSelectionOutlinePso);
                targetUiCmdList->IASetVertexBuffers(0u, 1u, &selectionVbv);
                targetUiCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
                targetUiCmdList->SetGraphicsRoot32BitConstants(0u, 16u, unjitteredViewProj.data(), 0u);
                const float ndcPerPixel[] = {2.0f / outputVpDesc.Width, 2.0f / outputVpDesc.Height};
                targetUiCmdList->SetGraphicsRoot32BitConstants(0u, 2u, ndcPerPixel, 48u);
                targetUiCmdList->DrawInstanced(static_cast<U32>(selection.size()), 1u, 0u, 0u);
                ++perf.psoSwitchCount;
                perf.dynamicBytesUploaded += vertexBytes;
            }
        }

        bool outlineMeshBufsReady = false;
        D3D12_VERTEX_BUFFER_VIEW outlineMeshVbv = {};
        D3D12_INDEX_BUFFER_VIEW outlineMeshIbv = {};
        U32 riggedOutlineDrawsRecorded = 0u;
        U32 hudOutlineDrawsRecorded = 0u;
        const bool canDrawMeshOutlines =
            renderUiOverlaysAndSelection &&
            !zeroGlStartupOrDisconnected &&
            st.directPresentWorldStarted &&
            !pktSelectionOutlines.empty() &&
            ensureDirectNativeWaveCMeshOutlinePsoLocked(st.directPresentDevice);
        if (canDrawMeshOutlines &&
            !pktSelectionMeshVerts.empty() &&
            !pktSelectionMeshIndices.empty())
        {
            const U32 mVbBytes = static_cast<U32>(
                pktSelectionMeshVerts.size() * sizeof(D3D12NativeSceneVertex));
            const U32 mIbBytes = static_cast<U32>(
                pktSelectionMeshIndices.size() * sizeof(U32));
            if (ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    mVbBytes,
                    ng.selectionMeshVbUpload[slot],
                    ng.selectionMeshVbCapBytes[slot],
                    &ng.selectionMeshVbMapped[slot]) &&
                ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    mIbBytes,
                    ng.selectionMeshIbUpload[slot],
                    ng.selectionMeshIbCapBytes[slot],
                    &ng.selectionMeshIbMapped[slot]))
            {
                std::memcpy(ng.selectionMeshVbMapped[slot], pktSelectionMeshVerts.data(), mVbBytes);
                std::memcpy(ng.selectionMeshIbMapped[slot], pktSelectionMeshIndices.data(), mIbBytes);
                outlineMeshVbv.BufferLocation = ng.selectionMeshVbUpload[slot]->GetGPUVirtualAddress();
                outlineMeshVbv.SizeInBytes = mVbBytes;
                outlineMeshVbv.StrideInBytes = sizeof(D3D12NativeSceneVertex);
                outlineMeshIbv.BufferLocation = ng.selectionMeshIbUpload[slot]->GetGPUVirtualAddress();
                outlineMeshIbv.SizeInBytes = mIbBytes;
                outlineMeshIbv.Format = DXGI_FORMAT_R32_UINT;
                outlineMeshBufsReady = true;
                perf.dynamicBytesUploaded += static_cast<U64>(mVbBytes) + mIbBytes;
            }
        }

        auto recordWaveCMeshOutlineSubset = [&](bool wantHudSpace) noexcept {
            if (!canDrawMeshOutlines) return;
            bool boundRoot = false;
            ID3D12PipelineState* lastOutPso = nullptr;
            U8 lastArenaKind = 0xFFu;
            for (const auto& item : pktSelectionOutlines)
            {
                if (item.isHudSpace != wantHudSpace || item.indexCount < 3u) continue;
                U8 arenaKind = 0u;
                const D3D12_VERTEX_BUFFER_VIEW* vbvPtr = nullptr;
                const D3D12_INDEX_BUFFER_VIEW* ibvPtr = nullptr;
                if (item.useSkinnedArena)
                {
                    if (!gpuSkinnedBuffersReady) continue;
                    arenaKind = 1u;
                    vbvPtr = &gpuSkinnedVbv;
                    ibvPtr = &gpuRiggedIbv;
                }
                else if (item.useStaticArena)
                {
                    if (!staticBuffersReady) continue;
                    arenaKind = 2u;
                    vbvPtr = &staticVbv;
                    ibvPtr = &staticIbv;
                }
                else if (item.useOutlineMeshBuffer)
                {
                    if (!outlineMeshBufsReady) continue;
                    arenaKind = 3u;
                    vbvPtr = &outlineMeshVbv;
                    ibvPtr = &outlineMeshIbv;
                }
                else
                {
                    if (!dynamicBuffersReady) continue;
                    arenaKind = 4u;
                    vbvPtr = &dynamicVbv;
                    ibvPtr = &dynamicIbv;
                }

                ID3D12PipelineState* targetPso = item.isHudSpace
                    ? ng.meshOutlineHudPso
                    : (reverseMainDepthPrepass ? ng.meshOutlineWorldRevPso : ng.meshOutlineWorldStdPso);
                if (!targetPso) continue;

                if (!boundRoot)
                {
                    targetUiCmdList->SetGraphicsRootSignature(ng.meshOutlineRootSig);
                    targetUiCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    targetUiCmdList->RSSetViewports(1u, &outputVpDesc);
                    targetUiCmdList->RSSetScissorRects(1u, &outputScissor);
                    targetUiCmdList->OMSetRenderTargets(1u, &uiLayerRtv, FALSE, &uiDsv);
                    boundRoot = true;
                }
                if (targetPso != lastOutPso)
                {
                    targetUiCmdList->SetPipelineState(targetPso);
                    lastOutPso = targetPso;
                    ++perf.psoSwitchCount;
                }
                if (arenaKind != lastArenaKind)
                {
                    targetUiCmdList->IASetVertexBuffers(0u, 1u, vbvPtr);
                    targetUiCmdList->IASetIndexBuffer(ibvPtr);
                    lastArenaKind = arenaKind;
                }

                WaveCMeshOutlineConstants ocb{};
                std::memcpy(ocb.worldOrClipMat, item.worldMatrixCamRel.data(), sizeof(ocb.worldOrClipMat));
                std::memcpy(ocb.viewProjMat, unjitteredViewProj.data(), sizeof(ocb.viewProjMat));
                std::memcpy(ocb.outlineColor, item.outlineColorRGBA.data(), sizeof(ocb.outlineColor));
                ocb.ndcPerPixelX = 2.0f / std::max(1.0f, outputVpDesc.Width);
                ocb.ndcPerPixelY = 2.0f / std::max(1.0f, outputVpDesc.Height);
                ocb.thicknessPx = std::clamp(item.outlineThicknessPx, 1.0f, 6.0f);
                ocb.reverseZ = reverseMainDepthPrepass ? 1u : 0u;
                targetUiCmdList->SetGraphicsRoot32BitConstants(
                    0u, sizeof(WaveCMeshOutlineConstants) / 4u, &ocb, 0u);

                const U32 startIdx = (item.indexOffset != 0u) ? item.indexOffset : item.firstIndex;
                targetUiCmdList->DrawIndexedInstanced(
                    item.indexCount, 1u, startIdx, item.skinnedVertexOffset, 0u);
                ++st.drawIndexedCallsRecorded;
                ++perf.drawIndexedCount;
                if (item.isHudSpace)
                {
                    ++hudOutlineDrawsRecorded;
                }
                else
                {
                    ++riggedOutlineDrawsRecorded;
                }
            }
            if (boundRoot)
            {
                targetUiCmdList->SetGraphicsRootSignature(st.directPresentRootSig);
                if (st.directPresentFrameCbvUpload[slot])
                {
                    targetUiCmdList->SetGraphicsRootConstantBufferView(
                        3u, st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
                }
                targetUiCmdList->SetGraphicsRootDescriptorTable(2u, srvGpuHandle(5u));
                targetUiCmdList->SetGraphicsRootDescriptorTable(4u, defaultWhiteSrv);
                targetUiCmdList->SetGraphicsRootDescriptorTable(5u, defaultWhiteSrv);
                targetUiCmdList->SetGraphicsRootDescriptorTable(6u, defaultWhiteSrv);
                targetUiCmdList->SetGraphicsRootDescriptorTable(7u, srvGpuHandle(kDirectNativeLocalProbeSrvSlot));
                targetUiCmdList->RSSetViewports(1u, &outputVpDesc);
                targetUiCmdList->RSSetScissorRects(1u, &outputScissor);
                targetUiCmdList->OMSetRenderTargets(1u, &uiLayerRtv, FALSE, &uiDsv);
            }
        };

        recordWaveCMeshOutlineSubset(false);

        const U32 uiVertexLimit = (!renderUiOverlaysAndSelection || zeroGlNativeUi) ? 0u : UINT32_MAX;
        if (uiVertexLimit != 0u)
        {
            const std::size_t rawUiVertCount = activePktSlot
                ? activePktSlot->uiVertices.size()
                : FiredodoD3D12UiBatchRecorder::instance().vertexCount();
            const U32 reqUiVbBytes = static_cast<U32>(
                std::min<std::size_t>(rawUiVertCount, uiVertexLimit) * sizeof(D3D12UiVertex));
            if (reqUiVbBytes > 0u &&
                ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    reqUiVbBytes,
                    st.directPresentUiVertexUpload[slot],
                    st.directPresentUiVertexUploadCapBytes[slot],
                    &st.directPresentUiVertexMapped[slot]))
            {
                static thread_local std::vector<D3D12UiDrawBatch> uiBatches;
                std::array<float, 16> ortho{};
                U32 uiVbBytes = 0u;
                if (activePktSlot)
                {
                    uiBatches = activePktSlot->uiBatches;
                    ortho = activePktSlot->uiOrthoMatrix;
                    const std::size_t maxVertsByCap =
                        st.directPresentUiVertexUploadCapBytes[slot] / sizeof(D3D12UiVertex);
                    const std::size_t copyCount = std::min<std::size_t>(
                        {activePktSlot->uiVertices.size(), uiVertexLimit, maxVertsByCap});
                    uiVbBytes = static_cast<U32>(copyCount * sizeof(D3D12UiVertex));
                    if (uiVbBytes > 0u && st.directPresentUiVertexMapped[slot])
                    {
                        std::memcpy(
                            st.directPresentUiVertexMapped[slot],
                            activePktSlot->uiVertices.data(),
                            uiVbBytes);
                    }
                }
                else
                {
                    uiVbBytes = FiredodoD3D12UiBatchRecorder::instance().snapshotBatchesAndCopyVertices(
                        uiBatches,
                        st.directPresentUiVertexMapped[slot],
                        st.directPresentUiVertexUploadCapBytes[slot],
                        ortho,
                        uiVertexLimit);
                }
                if (uiVbBytes > 0u && !uiBatches.empty())
                {
                    D3D12_VERTEX_BUFFER_VIEW uiVbv = {};
                    uiVbv.BufferLocation = st.directPresentUiVertexUpload[slot]->GetGPUVirtualAddress();
                    uiVbv.SizeInBytes = uiVbBytes;
                    uiVbv.StrideInBytes = sizeof(D3D12UiVertex);

                    targetUiCmdList->SetPipelineState(st.directPresentUiBatchPso);
                    ++perf.psoSwitchCount;
                    targetUiCmdList->IASetVertexBuffers(0u, 1u, &uiVbv);
                    targetUiCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    targetUiCmdList->SetGraphicsRootDescriptorTable(1u, srvGpuHandle(0u));
                    ++perf.rootDescTableCalls;

                    float uiConstants[24] = {};
                    std::memcpy(&uiConstants[0], ortho.data(), 16u * sizeof(float));
                    uiConstants[16] = 0.0f;
                    uiConstants[17] = 0.0f;
                    uiConstants[18] = 1.0f;
                    uiConstants[19] = 1.0f;
                    uiConstants[20] = static_cast<float>(width);
                    uiConstants[21] = static_cast<float>(height);
                    uiConstants[22] = 1.0f;
                    uiConstants[23] = 0.0f;
                    targetUiCmdList->SetGraphicsRoot32BitConstants(0u, 24u, uiConstants, 0u);
                    float lastUiHasTex = 0.0f;
                    float lastUiReadability = 1.0f;
                    bool lastScissorFull = true;
                    D3D12_RECT lastScissorRect = outputScissor;

                    for (const auto& eb : uiBatches)
                    {
                        const float readability = eb.readabilityGuardEnabled ? 1.0f : 0.0f;
                        if (readability != lastUiReadability)
                        {
                            targetUiCmdList->SetGraphicsRoot32BitConstants(0u, 1u, &readability, 22u);
                            lastUiReadability = readability;
                        }
                        const float hasTex = (eb.textureId != 0u) ? 1.0f : 0.0f;
                        if (hasTex != lastUiHasTex)
                        {
                            targetUiCmdList->SetGraphicsRoot32BitConstants(0u, 1u, &hasTex, 23u);
                            lastUiHasTex = hasTex;
                        }

                        if (eb.scissorEnabled)
                        {
                            if (eb.scissorSourceExtent[0] != 0u &&
                                (eb.scissorSourceExtent[0] != width || eb.scissorSourceExtent[1] != height)) continue;
                            const auto& box = eb.scissorRect;
                            if (box[2] <= 0 || box[3] <= 0) continue;
                            const auto clampEdge = [](std::int64_t value, U32 extent) {
                                return static_cast<LONG>(std::clamp<std::int64_t>(value, 0, extent));
                            };
                            const std::int64_t x = box[0], y = box[1];
                            const D3D12_RECT sc = {
                                clampEdge(x, width),
                                clampEdge(static_cast<std::int64_t>(height) - y - box[3], height),
                                clampEdge(x + box[2], width),
                                clampEdge(static_cast<std::int64_t>(height) - y, height)};
                            if (sc.right <= sc.left || sc.bottom <= sc.top) continue;
                            if (lastScissorFull || sc.left != lastScissorRect.left || sc.top != lastScissorRect.top ||
                                sc.right != lastScissorRect.right || sc.bottom != lastScissorRect.bottom)
                            {
                                targetUiCmdList->RSSetScissorRects(1u, &sc);
                                lastScissorRect = sc;
                                lastScissorFull = false;
                            }
                        }
                        else if (!lastScissorFull)
                        {
                            targetUiCmdList->RSSetScissorRects(1u, &outputScissor);
                            lastScissorRect = outputScissor;
                            lastScissorFull = true;
                        }

                        targetUiCmdList->DrawInstanced(eb.vertexCount, 1u, eb.firstVertex, 0u);
                        if (eb.firstVertex == 0u)
                        {
                            st.lastFrameMoveHandleTriangles = std::min(
                                activePktSlot ? activePktSlot->selectionMoveHandleTriangles : st.selectionMoveHandleTriangles,
                                eb.vertexCount / 3u);
                            st.lastFrameRotateHandleTriangles = std::min(
                                activePktSlot ? activePktSlot->selectionRotateHandleTriangles : st.selectionRotateHandleTriangles,
                                eb.vertexCount / 3u);
                            st.lastFrameScaleHandleTriangles = std::min(
                                activePktSlot ? activePktSlot->selectionScaleHandleTriangles : st.selectionScaleHandleTriangles,
                                eb.vertexCount / 3u);
                        }
                        ++st.drawInstancedCallsRecorded;
                        ++st.lastFrameUiDrawCalls;
                        ++perf.drawInstancedCount;
                    }
                    if (!lastScissorFull)
                    {
                        targetUiCmdList->RSSetScissorRects(1u, &outputScissor);
                    }
                }
            }
        }

        if (zeroGlNativeUi && (swapChainBackBuffer || allowOffscreenNativeUi))
        {
            D3D12ScopedPixEvent pixZeroGlUi(targetUiCmdList, L"Pass_NativeD3D12CommonUi");
            const auto tEpUi0 = periodicCollectorActive ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            const U32 nativeUiDraws = replayNativeD3D12UiEngineCommandsLocked(
                st,
                targetUiCmdList,
                slot,
                width,
                height,
                DXGI_FORMAT_R8G8B8A8_UNORM,
                uiLayerRtv,
                uiDsv,
                nativeMainReverseZTrialEnabled(),
                true,
                periodicCollectorActive ? &perf.cpuEpilogueUiScanMs : nullptr);
            if (periodicCollectorActive)
            {
                perf.cpuEpilogueUiReplayMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tEpUi0).count();
            }
            st.drawInstancedCallsRecorded += nativeUiDraws;
            st.lastFrameUiDrawCalls += nativeUiDraws;
            perf.drawInstancedCount += nativeUiDraws;
        }

        recordWaveCMeshOutlineSubset(true);
        ng.wave3cRiggedOutlineDrawsLastFrame.store(riggedOutlineDrawsRecorded, std::memory_order_relaxed);
        ng.wave3cHudOutlineDrawsLastFrame.store(hudOutlineDrawsRecorded, std::memory_order_relaxed);
    }

} // namespace firedodo_d3d12_cutover
