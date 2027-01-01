// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_skin_and_impostors.cpp
 * @brief DirectNativePresentRecorder GPU skinning batch, bindless packet/tex-matrix staging, and Tier 2 avatar impostors (M3e).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_present_recorder_internal.h"
#include "firedodo_d3d12_static_instancing_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"

namespace firedodo_d3d12_scene
{
    void selectLateAvatarLoadingMarkers(U32 frame, S32 packetSlot, U8 readyBuffers, const U32* billboardEpochs,
        U32 packetCount, std::vector<firedodo_d3d12_cutover::FiredodoAvatarImpostorBillboardItem>& selected);
}

namespace firedodo_d3d12_cutover
{
    namespace
    {
        struct RecordedImpostorTile
        {
            U32 slot;
            U32 epoch;
            U8 jelly;
            U8 incompleteTextures;
            U8 incompleteMeshes;
            bool missingSurfaceDetail;
        };

        // Only the recorder (serialized by renderFrameMutex) changes physical tile contents.
        // Scene-side release stops new acquisitions but cannot change a queue-ordered draw.
        std::array<U32, kFiredodoAvatarImpostorMaxSlots> sSubmittedImpostorEpochs{};
        std::array<std::atomic<U32>, kFiredodoAvatarImpostorMaxSlots> sDeferredSurfaceDetailEpoch{};
        std::array<U32, kFiredodoAvatarImpostorMaxSlots> sMainBillboardEpochs{};
        std::vector<U8> sRecordedAvatarLoadingMarkers;
        std::vector<RecordedImpostorTile> sRecordedImpostorTiles;

        U32 recordedImpostorEpoch(U32 slot) noexcept
        {
            for (auto it = sRecordedImpostorTiles.rbegin(); it != sRecordedImpostorTiles.rend(); ++it)
            {
                if (it->slot == slot) return it->epoch;
            }
            return sSubmittedImpostorEpochs[slot];
        }

        bool hasRecordedImpostorTile(const FiredodoAvatarImpostorBillboardItem& bb) noexcept
        {
            return bb.atlasSlot < kFiredodoAvatarImpostorMaxSlots && bb.bakeEpoch != 0u &&
                bb.bakeEpoch == recordedImpostorEpoch(bb.atlasSlot);
        }

        bool packetNeedsPreviousTile(U32 slot, U32 newEpoch,
                                     const std::vector<FiredodoAvatarImpostorBillboardItem>& billboards) noexcept
        {
            const U32 previousEpoch = recordedImpostorEpoch(slot);
            return previousEpoch != 0u && previousEpoch != newEpoch &&
                std::any_of(billboards.begin(), billboards.end(), [&](const auto& bb) {
                    return bb.atlasSlot == slot && bb.bakeEpoch == previousEpoch;
                });
        }
    }

    bool impostorTileNeedsSurfaceDetail(U32 slot, U32 epoch) noexcept
    {
        return slot < sDeferredSurfaceDetailEpoch.size() && epoch != 0u &&
            sDeferredSurfaceDetailEpoch[slot].load(std::memory_order_acquire) == epoch;
    }

    void resetSubmittedImpostorTiles() noexcept
    {
        sSubmittedImpostorEpochs.fill(0u);
        for (auto& epoch : sDeferredSurfaceDetailEpoch) epoch.store(0u, std::memory_order_relaxed);
        sRecordedImpostorTiles.clear();
    }

    void publishSubmittedImpostorTiles() noexcept
    {
        if (sRecordedImpostorTiles.empty()) return;
        for (const auto& tile : sRecordedImpostorTiles)
        {
            sSubmittedImpostorEpochs[tile.slot] = tile.epoch;
            sDeferredSurfaceDetailEpoch[tile.slot].store(tile.missingSurfaceDetail ? tile.epoch : 0u,
                std::memory_order_release);
            sImpostorSlotIsJellyDoll[tile.slot].store(tile.jelly, std::memory_order_relaxed);
            sImpostorSlotIncompleteTextures[tile.slot].store(tile.incompleteTextures, std::memory_order_relaxed);
            sImpostorSlotIncompleteMeshesOrSlices[tile.slot].store(tile.incompleteMeshes, std::memory_order_relaxed);
            sImpostorSlotValidEpoch[tile.slot].store(tile.epoch, std::memory_order_release);
        }
        sRecordedImpostorTiles.clear();
        U32 incompleteMeshSlots = 0u;
        for (std::size_t si = 0u; si < kFiredodoAvatarImpostorMaxSlots; ++si)
        {
            if (sImpostorSlotValidEpoch[si].load(std::memory_order_relaxed) != 0u &&
                sImpostorSlotIncompleteMeshesOrSlices[si].load(std::memory_order_relaxed) != 0u)
            {
                ++incompleteMeshSlots;
            }
        }
        sFas18Telemetry.impostorIncompleteMeshSlotCountLastFrame.store(incompleteMeshSlots, std::memory_order_relaxed);
    }

    const U32* recordedMainBillboardEpochs() noexcept
    {
        return sMainBillboardEpochs.data();
    }

    bool recordedAvatarLoadingMarker(U32 packetIndex) noexcept
    {
        return packetIndex < sRecordedAvatarLoadingMarkers.size() && sRecordedAvatarLoadingMarkers[packetIndex];
    }

    bool DirectNativePresentRecorder::runGpuSkinningBatch()
    {
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
    static const std::vector<FiredodoProxyMaterialDrawEntry> kEmptyProxyMatDraws;
    const auto& pktProxyMaterialDraws = pktProxyMaterialDrawsPtr ? *pktProxyMaterialDrawsPtr : kEmptyProxyMatDraws;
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
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards; (void)pktProxyMaterialDraws;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
    // GPU Compute Avatar Skinning in D3D12_HEAP_TYPE_DEFAULT (64B bind -> 36B curr VB + 16B prevPos SRV)
    gpuSkinBatchStorage.emplace(); auto& gpuSkinBatch = *gpuSkinBatchStorage;
    DirectNativeGpuSkinningBatch::CutoverSkinPacketOverride skinPacketOverride{};
    if (activePktSlot)
    {
        skinPacketOverride.skinJobs = &activePktSlot->skinJobs;
        skinPacketOverride.currPaletteFloat4 = &activePktSlot->currBonePaletteFloat4;
        skinPacketOverride.prevPaletteFloat4 = &activePktSlot->prevBonePaletteFloat4;
        skinPacketOverride.prevDrawWorldMatrices16f = &activePktSlot->prevDrawWorldMatrices16f;
        skinPacketOverride.deltaBindVerts = &activePktSlot->riggedDeltaBindVerts;
        skinPacketOverride.deltaRiggedIndices = &activePktSlot->riggedDeltaRiggedIndices;
        skinPacketOverride.bindVertSpans = &activePktSlot->riggedBindVertSpans;
        skinPacketOverride.riggedIdxSpans = &activePktSlot->riggedIdxSpans;
        skinPacketOverride.skinPacketSerial = activePktSlot->stagedSkinPacketSerial;
        skinPacketOverride.prevDrawWorldMatrixCount = activePktSlot->stagedPrevDrawWorldMatrixCount;
        skinPacketOverride.riggedGen = activePktSlot->stagedRiggedGen;
        skinPacketOverride.totalBindVerts = activePktSlot->stagedTotalBindVerts;
        skinPacketOverride.totalRiggedIndices = activePktSlot->stagedTotalRiggedIndices;
        skinPacketOverride.totalSkinnedOutputVerts = activePktSlot->stagedTotalSkinnedOutputVerts;
        skinPacketOverride.valid = activePktSlot->hasSkinPacket;
        skinPacketOverride.sceneDraws = &pktSceneDraws;
    }
    prevDrawWorldMatrixCount = 0u;
    NativeSceneCpuPhaseScope skinPrepareCpu(cpuProbe, CpuPhase::GpuSkinPrepare);
    if (!gpuSkinBatch.prepare(
            st,
            slot,
            prevDrawWorldMatrixCount,
            cpuProbe,
            activePktSlot ? &skinPacketOverride : nullptr))
    {
        return false;
    }
    skinPrepareCpu.finish();
    NativeSceneCpuPhaseScope skinRecordCpu(cpuProbe, CpuPhase::GpuSkinRecord);
    ID3D12GraphicsCommandList* asyncSkinComputeList = nullptr;
    if (asyncComputeEnabledThisFrame &&
        beginDirectNativeSceneComputePreGfxListLocked(st, slot))
    {
        asyncSkinComputeList = nextGenState().sceneComputeCmdList;
    }
    gpuSkinBatch.record(st, cmdList, perf, asyncSkinComputeList);
    asyncSkinThisFrame = gpuSkinBatch.recordedSkinOnAsyncCompute;
    if (gpuSkinBatch.activeSkinDispatch)
    {
        cmdList->SetGraphicsRootSignature(st.directPresentRootSig);
        if (pbrEmissiveRgb)
        {
            cmdList->SetGraphicsRoot32BitConstants(8u, 4u, lastPbrEmissiveRgb.data(), 0u);
        }
        if (st.directPresentFrameCbvUpload[slot])
        {
            cmdList->SetGraphicsRootConstantBufferView(
                3u, st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
        }
        cmdList->SetGraphicsRootDescriptorTable(4u, defaultWhiteSrv);
        cmdList->SetGraphicsRootDescriptorTable(5u, defaultWhiteSrv);
        cmdList->SetGraphicsRootDescriptorTable(6u, defaultWhiteSrv);
        cmdList->SetGraphicsRootDescriptorTable(7u, srvGpuHandle(kDirectNativeLocalProbeSrvSlot));
        perf.rootDescTableCalls += 4u;
    }
    skinRecordCpu.finish();
    gpuSkinnedBuffersReady = gpuSkinBatch.activeSkinnedArena;
    gpuPreviousSkinnedPositionsReady =
        gpuSkinBatch.activeSkinDispatch && gpuSkinBatch.hasPrevPalette &&
        gpuSkinBatch.plannedSkinnedPrevPos != nullptr;
    gpuSkinnedVbv = gpuSkinBatch.skinnedVbv;
    gpuRiggedIbv = gpuSkinBatch.riggedIbv;
    return true;
    }

    bool DirectNativePresentRecorder::runPrepassTargetPrepBindlessPacketsAndImpostorBakes()
    {
        // A previous command list may have failed to close or submit.
        sRecordedImpostorTiles.clear();
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktImpostorVerts = *pktImpostorVertsPtr;
        const auto& pktImpostorIndices = *pktImpostorIndicesPtr;
        const auto& pktImpostorDraws = *pktImpostorDrawsPtr;
        const auto& pktImpostorJobs = *pktImpostorJobsPtr;
        const auto& pktImpostorBillboards = *pktImpostorBillboardsPtr;
    static const std::vector<FiredodoProxyMaterialDrawEntry> kEmptyProxyMatDraws;
    const auto& pktProxyMaterialDraws = pktProxyMaterialDrawsPtr ? *pktProxyMaterialDrawsPtr : kEmptyProxyMatDraws;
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
        (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards; (void)pktProxyMaterialDraws;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
    NativeSceneCpuPhaseScope packetPreparationCpu(cpuProbe, CpuPhase::PacketPreparation);
    prepassTargetsReadyThisFrame = false;
    prepassRanDraws = false;
    hiZPredicationReady = false;
    hasValidPrevCamRelHistory = false;
    hasValidPrevHiZForStage1 = false;
    recordedGpuDrawPacketCopy = false;
    recordedGpuCullBoundsCopy = false;
    persistentOrderedMainDrawCount32 = 0u;
    preparedDxrInstanceCount = 0u;
    srcPrepassBucketCounts = {};
    srcLitBucketCounts = {};
    bindlessPrepStats = {};
    totalPrepassDraws = sSortedOpaqueDraws.size();
    prevViewProjForCurrCamRel = unjitteredViewProj;

    bool skipPrepassForProof = false;
    if (swapChainBackBuffer && !frameSnapshotFlag && !frameCubeSnapshotFlag && !zeroGlStartupOrDisconnected &&
        st.directPresentWorldStarted && st.directPresentDepthD3D12)
    {
        if (auto* proof = firedodo_rr::currentGuideProofForTest(); proof && proof->skipPrepass && !proof->prepassSkipped)
        {
            proof->prepassSkipped = true;
            skipPrepassForProof = true;
        }
    }
    if (!skipPrepassForProof && !zeroGlStartupOrDisconnected &&
        st.directPresentWorldStarted &&
        st.directPresentDepthD3D12 != nullptr &&
        ensureDirectNativeNextGenTargetsLocked(
            st, renderW, renderH, static_cast<U32>(pureOpaqueDrawCount)))
    {
        prepassTargetsReadyThisFrame = true;
        ng.prevCameraDelta = {0.0f, 0.0f, 0.0f};
        if (sceneBuffersReady &&
            ng.hasPrevCameraHistory &&
            pktLocalProbeSceneRegion == ng.prevWorldRegion)
        {
            const float dCamX = pktCamOrigin[0] - ng.prevCameraOrigin[0];
            const float dCamY = pktCamOrigin[1] - ng.prevCameraOrigin[1];
            const float dCamZ = pktCamOrigin[2] - ng.prevCameraOrigin[2];
            const float dCamSq = dCamX * dCamX + dCamY * dCamY + dCamZ * dCamZ;
            // R79 (C7): Flag hard camera cuts only on large teleports/snaps (>16m, >75 deg, >25% FOV)
            // so normal fast mouse orbit turns, Alt-zoom pans, and brief hitches keep exact rigid-body
            // reprojection without blinking DXR sun shadows off or hard-resetting ReBLUR/ReSTIR history.
            const float curFwdX = -pktViewMatrix[8];
            const float curFwdY = -pktViewMatrix[9];
            const float curFwdZ = -pktViewMatrix[10];
            const float fwdDot =
                curFwdX * ng.prevCameraForward[0] +
                curFwdY * ng.prevCameraForward[1] +
                curFwdZ * ng.prevCameraForward[2];
            const float curProjScaleY = std::fabs(pktProjMatrix[5]);
            const bool fovCut = (ng.prevProjScaleY > 1e-4f && curProjScaleY > 1e-4f) &&
                (std::fabs(curProjScaleY - ng.prevProjScaleY) / std::max(curProjScaleY, 1e-4f) > 0.25f);
            const bool rotCut = std::isfinite(fwdDot) && (fwdDot < 0.2588f);
            if (std::isfinite(dCamSq) && dCamSq <= (16.0f * 16.0f) && !rotCut && !fovCut)
            {
                const std::array<float, 16> currToPrevCamTranslate = {
                    1.0f, 0.0f, 0.0f, dCamX,
                    0.0f, 1.0f, 0.0f, dCamY,
                    0.0f, 0.0f, 1.0f, dCamZ,
                    0.0f, 0.0f, 0.0f, 1.0f};
                prevViewProjForCurrCamRel =
                    multiplyMatrix4x4RowMajor(ng.prevUnjitteredViewProj, currToPrevCamTranslate);
                ng.prevCameraDelta = {dCamX, dCamY, dCamZ};
                hasValidPrevCamRelHistory = true;
            }
        }
        if (hasValidPrevCamRelHistory)
        {
            // R79 (A2): Pre-create far-plane sky velocity PSO on the main thread before any
            // parallel prepass/Hi-Z worker command list records the sky motion-vector fill.
            (void)ensureDirectNativeSkyVelocityPsoLocked(st.directPresentDevice);
        }
        hasValidPrevHiZForStage1 = ng.prevHiZPyramidValid && hasValidPrevCamRelHistory;
    }

    gtaoPassReadyThisFrame = false;
    if (gtaoTargetsReadyThisFrame &&
        prepassTargetsReadyThisFrame &&
        ng.directPresentThinGBufferD3D12 != nullptr &&
        st.directPresentSrvHeap != nullptr &&
        st.directPresentSrvDescriptorSize != 0u &&
        ng.gtaoRtvHeap != nullptr &&
        ng.gtaoRootSig != nullptr &&
        ng.gtaoHorizonPso != nullptr &&
        ng.gtaoBlurPso != nullptr &&
        ng.gtaoRawTex != nullptr &&
        ng.gtaoOcclusionTex != nullptr)
    {
        auto gtaoCpuSrv = [&](U32 idx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            return unifiedSvCpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                slot,
                kUnifiedPostPassesBase + kUnifiedGtaoOffset,
                idx);
        };
        D3D12_SHADER_RESOURCE_VIEW_DESC dSrv = {};
        dSrv.Format = DXGI_FORMAT_R32_FLOAT;
        dSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        dSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        dSrv.Texture2D.MipLevels = 1u;
        st.directPresentDevice->CreateShaderResourceView(st.directPresentDepthD3D12, &dSrv, gtaoCpuSrv(0u));

        D3D12_SHADER_RESOURCE_VIEW_DESC nSrv = dSrv;
        nSrv.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        st.directPresentDevice->CreateShaderResourceView(ng.directPresentThinGBufferD3D12, &nSrv, gtaoCpuSrv(1u));

        D3D12_SHADER_RESOURCE_VIEW_DESC rSrv = dSrv;
        rSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        st.directPresentDevice->CreateShaderResourceView(ng.gtaoRawTex, &rSrv, gtaoCpuSrv(2u));
        gtaoPassReadyThisFrame = true;
    }
    else if (gtaoTargetsReadyThisFrame && st.directPresentFrameCbvMapped[slot])
    {
        auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        mappedCb->punctualAndWaveBCounts[3] &= ~kWaveCFlagGtaoActive;
        mappedCb->gtaoAndDebugAlphaParams[0] = 0.0f;
        ng.wave3cGtaoEffectLastFrame.store(0.0f, std::memory_order_relaxed);
    }

    // R85 (DXR 6.2 + Screen-Space 16-tap PCSS): Prepare unified screen-space sun shadow mask descriptors & CB.
    screenShadowPassReadyThisFrame = false;
    screenShadowPrevDxrTexThisFrame = nullptr;
    screenShadowCurLinDepthTexThisFrame = nullptr;
    screenShadowPrevLinDepthValidThisFrame = false;
    if (screenShadowTargetsReadyThisFrame &&
        prepassTargetsReadyThisFrame &&
        st.directPresentDepthD3D12 != nullptr &&
        st.directPresentShadowDepthD3D12 != nullptr &&
        ng.directPresentThinGBufferD3D12 != nullptr &&
        ng.directPresentVelocityD3D12 != nullptr &&
        ng.screenShadowMaskTex != nullptr &&
        ng.screenShadowLinDepthTex[0] != nullptr &&
        ng.screenShadowLinDepthTex[1] != nullptr &&
        ng.screenShadowRootSig != nullptr &&
        ng.screenShadowPso != nullptr &&
        ng.screenShadowCbUpload[slot] != nullptr &&
        ng.screenShadowCbMapped[slot] != nullptr &&
        st.directPresentFrameCbvMapped[slot] != nullptr &&
        st.directPresentSrvHeap != nullptr &&
        st.directPresentSrvDescriptorSize != 0u)
    {
        const auto* mappedCb =
            static_cast<const D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        const bool csmBitOn = ((mappedCb->punctualAndWaveBCounts[3] & kWaveBFlagCsmArray4Active) != 0u);
        if (csmBitOn && mappedCb->shadowParams[0] > 0.5f)
        {
            ScreenShadowFrameDataCpu ssData{};
            for (U32 ci = 0u; ci < 4u; ++ci)
            {
                std::memcpy(ssData.csmViewProj[ci], mappedCb->csmViewProj[ci].data(), sizeof(ssData.csmViewProj[ci]));
            }
            std::memcpy(ssData.invViewProj, rasterInvViewProj.data(), sizeof(ssData.invViewProj));
            std::memcpy(
                ssData.prevViewProjForCurrCamRel,
                prevViewProjForCurrCamRel.data(),
                sizeof(ssData.prevViewProjForCurrCamRel));
            float lx = mappedCb->pbrSelectedWorldLightAndLightnormY[0];
            float ly = mappedCb->pbrSelectedWorldLightAndLightnormY[1];
            float lz = mappedCb->pbrSelectedWorldLightAndLightnormY[2];
            float lLenSq = lx * lx + ly * ly + lz * lz;
            if (lLenSq <= 1e-12f)
            {
                lx = pktSunDir[0];
                ly = pktSunDir[1];
                lz = pktSunDir[2];
                lLenSq = lx * lx + ly * ly + lz * lz;
            }
            const float invL = (lLenSq > 1e-12f) ? (1.0f / std::sqrt(lLenSq)) : 0.0f;
            ssData.sunDirAndMaxDist[0] = lx * invL;
            ssData.sunDirAndMaxDist[1] = ly * invL;
            ssData.sunDirAndMaxDist[2] = lz * invL;
            ssData.sunDirAndMaxDist[3] = (mappedCb->csmSplits[3] > 20.0f) ? mappedCb->csmSplits[3] : 220.0f;
            std::memcpy(ssData.csmSplits, mappedCb->csmSplits.data(), sizeof(ssData.csmSplits));
            std::memcpy(ssData.shadowParams, mappedCb->shadowParams.data(), sizeof(ssData.shadowParams));
            ssData.rtxShadowParams[0] = std::clamp(pktSettings.renderRtxShadowClarity, 0.5f, 4.0f);
            ssData.rtxShadowParams[1] = std::isfinite(pktSettings.renderRtxShadowPenumbra)
                ? std::clamp(pktSettings.renderRtxShadowPenumbra, 0.0f, 2.5f)
                : 1.0f;
            // Wildfire R150: Extend DXR shadow fusion reach to 64m (CSDxrBindlessTraceMain already traces
            // full-res shadowVis out to 256m) so mid-distance shadows stay crisp ray-traced instead of falling
            // back early to coarse CSM cascades, and fuse at full 1.0 weight when confident so 1-frame CSM
            // double-shadow outlines never leak over moving or static DXR shadows.
            ssData.rtxShadowParams[2] = 64.0f;
            ssData.rtxShadowParams[3] = 1.0f;
            ssData.camNearFar[0] = frameCamNearZ;
            ssData.camNearFar[1] = frameCamFarZ;
            ssData.camNearFar[2] = pktSettings.avatarSunShadowFloorM();
            ssData.camNearFar[3] = 0.0f;
            std::memcpy(ng.screenShadowCbMapped[slot], &ssData, sizeof(ssData));

            extern ID3D12Resource* firedodoGetPrevFrameDxrShadowMaskResource() noexcept;
            ID3D12Resource* validPrevDxrShadow = nullptr;
            if (pktSettings.renderDirectXRaytracing &&
                pktSettings.renderDxrTraceShadowMask &&
                hasValidPrevCamRelHistory &&
                !worldTeleportedThisFrame)
            {
                if (ID3D12Resource* candDxr = firedodoGetPrevFrameDxrShadowMaskResource())
                {
                    const D3D12_RESOURCE_DESC dDesc = candDxr->GetDesc();
                    if (dDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                        dDesc.Width == static_cast<UINT64>(renderW) &&
                        dDesc.Height == renderH)
                    {
                        validPrevDxrShadow = candDxr;
                    }
                }
            }
            screenShadowPrevDxrTexThisFrame = validPrevDxrShadow;
            // Dedicated DLSS-RR-independent linear-depth ping-pong so 2x2 depth-validated DXR shadow
            // reprojection remains active when Pass_ReblurSplitDenoiseDxrSpecAndDiffGi is bypassed.
            const U32 prevLinIdx = ng.screenShadowLinDepthPingPongIdx & 1u;
            const U32 curLinIdx = prevLinIdx ^ 1u;
            ID3D12Resource* const curLinDepthTex = ng.screenShadowLinDepthTex[curLinIdx];
            ID3D12Resource* validPrevLinDepth = nullptr;
            if (validPrevDxrShadow != nullptr &&
                ng.screenShadowLinDepthValid &&
                ng.screenShadowMaskW == renderW &&
                ng.screenShadowMaskH == renderH)
            {
                ID3D12Resource* const candPrevDepth = ng.screenShadowLinDepthTex[prevLinIdx];
                if (candPrevDepth != nullptr)
                {
                    const D3D12_RESOURCE_DESC pdDesc = candPrevDepth->GetDesc();
                    if (pdDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                        pdDesc.Width == static_cast<UINT64>(renderW) &&
                        pdDesc.Height == renderH)
                    {
                        validPrevLinDepth = candPrevDepth;
                    }
                }
            }
            screenShadowCurLinDepthTexThisFrame = curLinDepthTex;
            screenShadowPrevLinDepthValidThisFrame = (validPrevLinDepth != nullptr);

            auto ssCpu = [&](U32 idx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    slot,
                    kUnifiedPostPassesBase + kUnifiedScreenShadowOffset,
                    idx);
            };
            D3D12_SHADER_RESOURCE_VIEW_DESC dSrv = {};
            dSrv.Format = DXGI_FORMAT_R32_FLOAT;
            dSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            dSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            dSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(st.directPresentDepthD3D12, &dSrv, ssCpu(0u));

            D3D12_SHADER_RESOURCE_VIEW_DESC nSrv = dSrv;
            nSrv.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
            st.directPresentDevice->CreateShaderResourceView(ng.directPresentThinGBufferD3D12, &nSrv, ssCpu(1u));

            D3D12_SHADER_RESOURCE_VIEW_DESC csmSrv = {};
            csmSrv.Format = DXGI_FORMAT_R32_FLOAT;
            csmSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            csmSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            csmSrv.Texture2DArray.MipLevels = 1u;
            csmSrv.Texture2DArray.FirstArraySlice = 0u;
            csmSrv.Texture2DArray.ArraySize = kDirectNativeCsmCascadeCount;
            st.directPresentDevice->CreateShaderResourceView(st.directPresentShadowDepthD3D12, &csmSrv, ssCpu(2u));

            D3D12_SHADER_RESOURCE_VIEW_DESC dxrSrv = dSrv;
            const DXGI_FORMAT prevDxrFmt = (validPrevDxrShadow != nullptr)
                ? validPrevDxrShadow->GetDesc().Format
                : DXGI_FORMAT_R16G16B16A16_FLOAT;
            dxrSrv.Format = (prevDxrFmt != DXGI_FORMAT_UNKNOWN && prevDxrFmt != DXGI_FORMAT_R8G8B8A8_TYPELESS)
                ? prevDxrFmt
                : DXGI_FORMAT_R16G16B16A16_FLOAT;
            st.directPresentDevice->CreateShaderResourceView(validPrevDxrShadow, &dxrSrv, ssCpu(3u));

            D3D12_SHADER_RESOURCE_VIEW_DESC velSrv = dSrv;
            velSrv.Format = DXGI_FORMAT_R16G16_FLOAT;
            st.directPresentDevice->CreateShaderResourceView(ng.directPresentVelocityD3D12, &velSrv, ssCpu(4u));

            D3D12_SHADER_RESOURCE_VIEW_DESC bufSrv = {};
            bufSrv.Format = DXGI_FORMAT_UNKNOWN;
            bufSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            bufSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            bufSrv.Buffer.FirstElement = 0u;
            bufSrv.Buffer.NumElements = 1u;
            bufSrv.Buffer.StructureByteStride = sizeof(ScreenShadowFrameDataCpu);
            st.directPresentDevice->CreateShaderResourceView(ng.screenShadowCbUpload[slot], &bufSrv, ssCpu(5u));

            D3D12_SHADER_RESOURCE_VIEW_DESC prevLinDepthSrv = dSrv;
            prevLinDepthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            st.directPresentDevice->CreateShaderResourceView(validPrevLinDepth, &prevLinDepthSrv, ssCpu(6u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC maskUav = {};
            maskUav.Format = DXGI_FORMAT_R8_UNORM;
            maskUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(ng.screenShadowMaskTex, nullptr, &maskUav, ssCpu(7u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC linDepthUav = {};
            linDepthUav.Format = DXGI_FORMAT_R32_FLOAT;
            linDepthUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            st.directPresentDevice->CreateUnorderedAccessView(curLinDepthTex, nullptr, &linDepthUav, ssCpu(8u));

            D3D12_SHADER_RESOURCE_VIEW_DESC albedoSrv = dSrv;
            albedoSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            st.directPresentDevice->CreateShaderResourceView(ng.directPresentPrimaryAlbedoD3D12, &albedoSrv, ssCpu(9u));

            screenShadowPassReadyThisFrame = true;
        }
    }
    if (!screenShadowPassReadyThisFrame && !frameCubeSnapshotFlag)
    {
        ng.screenShadowLinDepthValid = false;
    }
    if (!screenShadowPassReadyThisFrame && screenShadowTargetsReadyThisFrame && st.directPresentFrameCbvMapped[slot])
    {
        auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        mappedCb->punctualAndWaveBCounts[3] &= ~kWaveDFlagScreenShadowMaskActive;
    }
    if ((!hasValidPrevCamRelHistory || worldTeleportedThisFrame) && st.directPresentFrameCbvMapped[slot])
    {
        auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        mappedCb->punctualAndWaveBCounts[3] &= ~kWaveDFlagVolFogFroxelActive;
    }

    // R78 (C2 / Section 5 #12): Log once-on-change why GTAO is active or skipped so perf logs never leave
    // gtao=0 unexplained.
    {
        enum class GtaoDiagState : U32
        {
            Unset = 0u,
            Active = 1u,
            SettingOff = 2u,
            NoPostOrSnapshot = 3u,
            InitFailed = 4u,
            MissingTargetsOrPrepass = 5u,
        };
        const GtaoDiagState curState = [&]() noexcept -> GtaoDiagState {
            if (gtaoPassReadyThisFrame) return GtaoDiagState::Active;
            if (zeroGlStartupOrDisconnected || !st.directPresentWorldStarted || frameCubeSnapshotFlag ||
                pktNoPost || (pktDisplayPolicyPtr && pktDisplayPolicyPtr->noPost))
            {
                return GtaoDiagState::NoPostOrSnapshot;
            }
            if (!pktGtaoEnabled || pktSsaoEffect <= 1e-4f)
            {
                return GtaoDiagState::SettingOff;
            }
            if (ng.gtaoPsoInitFailed)
            {
                return GtaoDiagState::InitFailed;
            }
            return GtaoDiagState::MissingTargetsOrPrepass;
        }();
        static std::atomic<U32> sLastLoggedGtaoState{0u};
        const U32 curVal = static_cast<U32>(curState);
        if (sLastLoggedGtaoState.exchange(curVal, std::memory_order_relaxed) != curVal)
        {
            const char* reason = "unknown";
            switch (curState)
            {
                case GtaoDiagState::Active: reason = "active"; break;
                case GtaoDiagState::SettingOff: reason = "setting_off_or_zero_effect"; break;
                case GtaoDiagState::NoPostOrSnapshot: reason = "nopost_or_cube_snapshot_or_startup"; break;
                case GtaoDiagState::InitFailed: reason = "pso_init_failed"; break;
                case GtaoDiagState::MissingTargetsOrPrepass: reason = "missing_prepass_or_targets"; break;
                default: break;
            }
            LL_INFOS("Firedodo") << "[FiredodoGTAO] state=" << reason
                                 << " pktGtaoEnabled=" << (pktGtaoEnabled ? 1 : 0)
                                 << " ssaoEffect=" << pktSsaoEffect
                                 << " prepassReady=" << (prepassTargetsReadyThisFrame ? 1 : 0)
                                 << " targetsReady=" << (gtaoTargetsReadyThisFrame ? 1 : 0)
                                 << " initFailed=" << (ng.gtaoPsoInitFailed ? 1 : 0) << LL_ENDL;
        }
    }

    rasterPrevViewProjForCurrCamRel = prevViewProjForCurrCamRel;
    if (jitterNdcX != 0.0f || jitterNdcY != 0.0f)
    {
        for (std::size_t col = 0u; col < 4u; ++col)
        {
            rasterPrevViewProjForCurrCamRel[0u + col] += jitterNdcX * prevViewProjForCurrCamRel[12u + col];
            rasterPrevViewProjForCurrCamRel[4u + col] += jitterNdcY * prevViewProjForCurrCamRel[12u + col];
        }
    }

    const bool bindlessWantThisFrame =
        !zeroGlStartupOrDisconnected &&
        (sceneBuffersReady || !pktImpostorJobs.empty() || !pktImpostorBillboards.empty() ||
         pktCloudNoiseSlot != 0u || pktSunSlot != 0u || pktMoonSlot != 0u) &&
        bindlessSceneTrialEnabled() &&
        ng.bindlessHardwareSupported &&
        !ng.bindlessPipelineInitFailed &&
        ng.bindlessSamplerHeap != nullptr &&
        ng.bindlessSceneRootSig != nullptr &&
        ng.bindlessLitOpaqueZeroWritePso[0] != nullptr &&
        ng.bindlessLitMeshFallbackPso != nullptr &&
        ng.bindlessAlphaMaskZeroWritePso != nullptr &&
        ng.bindlessAlphaMaskDepthWritePso != nullptr &&
        ng.bindlessSkyPso != nullptr &&
        ng.bindlessWaterPso != nullptr &&
        ng.bindlessAlphaPso != nullptr &&
        ((!shadowsToRecord && !projShadowsToRecord) || (ng.bindlessShadowPso != nullptr &&
            (!st.directPresentShadowAlphaMaskPso || ng.bindlessShadowAlphaMaskPso != nullptr))) &&
        (!prepassTargetsReadyThisFrame ||
            (ng.bindlessPrepassOpaquePso != nullptr && ng.bindlessPrepassMaskPso != nullptr));

    const bool indirectWantThisFrame =
        bindlessWantThisFrame &&
        prepassTargetsReadyThisFrame &&
        executeIndirectTrialEnabled() &&
        !ng.indirectPipelineInitFailed &&
        ng.bindlessIndirectCmdSig != nullptr &&
        ng.indirectCullRootSig != nullptr &&
        ng.indirectClassifyStage1Pso != nullptr &&
        ng.indirectClassifyStage2Pso != nullptr &&
        ng.indirectBucketPrefixScanPso != nullptr &&
        ng.indirectEmitOrderedPso != nullptr &&
        st.directPresentSrvHeap != nullptr &&
        st.directPresentSrvDescriptorSize != 0u &&
        ng.hiZCsRootSig != nullptr &&
        ng.hiZMip0CsPso != nullptr &&
        ng.hiZDownCsPso != nullptr &&
        ng.directPresentHiZPyramidD3D12 != nullptr &&
        ng.hiZMipCount > 0u;

    sStagedDrawPackets.clear();
    sStagedCullBounds.clear();
    sStagedDxrInstanceMeta.clear();
    sDrawToPacketIdx.clear();
    sDrawToStagedPacketIdx.clear();
    sPrepassDrawMode.clear();

    auto initDefaultDxrMetaEntries = [&](std::vector<FiredodoGpuInstanceMetaV1>& outMeta) {
        FiredodoGpuInstanceMetaV1 defMeta{};
        defMeta.vbArenaKind = 0u;
        defMeta.firstIndex = 0u;
        defMeta.baseVertex = 0;
        defMeta.baseColorHeapIdx = 0u;
        defMeta.normalHeapIdx = 0u;
        defMeta.ormHeapIdx = 0u;
        defMeta.materialFlags = 0u;
        defMeta.samplerHeapIdx = 0u;
        defMeta.baseColor[0] = 1.0f;
        defMeta.baseColor[1] = 1.0f;
        defMeta.baseColor[2] = 1.0f;
        defMeta.baseColor[3] = 1.0f;
        defMeta.uvScaleAndCutoff[0] = 1.0f;
        defMeta.uvScaleAndCutoff[1] = 1.0f;
        defMeta.uvScaleAndCutoff[2] = 0.0f;
        defMeta.uvScaleAndCutoff[3] = 0.0f;
        outMeta.assign(4u, defMeta);
        if (staticBuffersReady)
        {
            outMeta[0].vbArenaKind = 1u;
        }
        if (gpuSkinnedBuffersReady)
        {
            outMeta[3].vbArenaKind = 2u;
            outMeta[3].firstIndex = (gpuSkinBatch.totalRiggedIndices >= 3u) ? 0u : 0xFFFFFFFFu;
        }
    };

    frameWorldMediaSrvSlotSnap = 0u;
    frameWorldMediaActiveRevSnap = 0u;
    if (frameWorldMediaKeySnap != 0u)
    {
        WorldTexRegistryLockGuard regLock(st);
        if (st.worldMedia.key != 0u && worldMediaOwnsSlot(st, st.worldMedia.slot))
        {
            frameWorldMediaSrvSlotSnap = firedodoWorldTexPoolIdxToSrvSlot(st.worldMedia.slot);
            frameWorldMediaActiveRevSnap = wasWorldTexUploadRecorded(st.worldMedia.slot)
                ? st.worldMedia.stagedRevision
                : st.worldMedia.submittedRevision;
        }
    }

    // Fas 19 (Problem C & P0.3): Deduplicate per-draw float2x3 mTextureMatrix (<= 8192 unique),
    // upload to st.directPresentDrawTexMatrixUpload[slot], bind SRV 8229u, and set frameCb flag!
    static std::vector<U32> sProxyMatTexMatrixMeta0Bits;
    sUniqueDrawTexMatrices.clear();
    sDrawToTexMatrixMeta0Bits.clear();
    sProxyMatTexMatrixMeta0Bits.clear();
    dxrStaticTexMatrixDigestThisFrame = 0u;
    drawTexMatrixCountThisFrame = 0u;
    U64 dxrTexMatSum = 0u;
    U64 dxrTexMatXor = 0u;
    U32 texMatrixDrawsCount = 0u;
    const bool shouldScanProxyTexMatrices =
        pktProxyMaterialDrawsAnyTexMatrix && !pktProxyMaterialDraws.empty();
    const bool shouldScanTexMatrices =
        bindlessWantThisFrame &&
        ((!activeDrawsRef.empty() && (!sceneBuffersReady || anyTexMatrixDrawsThisFrame)) ||
         shouldScanProxyTexMatrices);
    if (shouldScanTexMatrices)
    {
        struct TexMatKey
        {
            std::array<U32, 6> bits{};
            bool operator==(const TexMatKey& o) const noexcept { return bits == o.bits; }
        };
        struct TexMatKeyHash
        {
            std::size_t operator()(const TexMatKey& k) const noexcept
            {
                std::size_t h = 0x9E3779B97F4A7C15ull;
                for (U32 b : k.bits)
                {
                    h ^= static_cast<std::size_t>(b) + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
                }
                return h;
            }
        };
        static std::unordered_map<TexMatKey, U32, TexMatKeyHash> sTexMatDedupMap;
        sTexMatDedupMap.clear();
        sDrawToTexMatrixMeta0Bits.assign(activeDrawsRef.size(), 0u);
        for (std::size_t di = 0u; di < activeDrawsRef.size(); ++di)
        {
            const auto& draw = activeDrawsRef[di];
            if (!draw.hasTexMatrix2x3 || firedodoIsIdentityTexMatrix2x3(draw.texMatrix2x3))
            {
                continue;
            }
            TexMatKey key{};
            bool allFinite = true;
            for (std::size_t mi = 0u; mi < 6u; ++mi)
            {
                const float fv = draw.texMatrix2x3[mi];
                if (!std::isfinite(fv)) { allFinite = false; break; }
                U32 b = 0u;
                std::memcpy(&b, &fv, sizeof(b));
                if (b == 0x80000000u) b = 0u;
                key.bits[mi] = b;
            }
            if (!allFinite) continue;

            auto it = sTexMatDedupMap.find(key);
            U32 matIdx = 0u;
            if (it != sTexMatDedupMap.end())
            {
                matIdx = it->second;
            }
            else
            {
                if (sUniqueDrawTexMatrices.size() >= kFiredodoMaxDrawTexMatricesPerFrame)
                {
                    continue;
                }
                matIdx = static_cast<U32>(sUniqueDrawTexMatrices.size());
                FiredodoGpuDrawTexMatrix2x3 gpuTm{};
                gpuTm.rowU[0] = draw.texMatrix2x3[0];
                gpuTm.rowU[1] = draw.texMatrix2x3[1];
                gpuTm.rowU[2] = draw.texMatrix2x3[2];
                gpuTm.rowU[3] = 0.0f;
                gpuTm.rowV[0] = draw.texMatrix2x3[3];
                gpuTm.rowV[1] = draw.texMatrix2x3[4];
                gpuTm.rowV[2] = draw.texMatrix2x3[5];
                gpuTm.rowV[3] = 0.0f;
                sUniqueDrawTexMatrices.push_back(gpuTm);
                sTexMatDedupMap.emplace(key, matIdx);
            }
            sDrawToTexMatrixMeta0Bits[di] = firedodoPackMeta0TexMatrixIndex(matIdx);
            if (draw.useStaticArena &&
                (draw.pipelineKind == 0u || draw.pipelineKind == 1u) &&
                draw.riggedAvatarId == 0u &&
                !draw.isWater && !draw.isWaterExclusion &&
                !draw.isParticle && !draw.isHudAttachment && !draw.hideInMainCameraView)
            {
                U64 h = (static_cast<U64>(draw.firstIndex) << 32u) ^
                        (static_cast<U64>(static_cast<U32>(draw.baseVertex)) << 13u) ^
                        (static_cast<U64>(matIdx + 1u) * 0x9E3779B97F4A7C15ull);
                h ^= (h >> 30u);
                h *= 0xBF58476D1CE4E5B9ull;
                h ^= (h >> 27u);
                dxrTexMatSum += h;
                dxrTexMatXor ^= (h * 0x94D049BB133111EBull);
            }
            ++texMatrixDrawsCount;
        }
        if (shouldScanProxyTexMatrices)
        {
            sProxyMatTexMatrixMeta0Bits.assign(pktProxyMaterialDraws.size(), 0u);
            for (std::size_t pi = 0u; pi < pktProxyMaterialDraws.size(); ++pi)
            {
                const auto& pDraw = pktProxyMaterialDraws[pi];
                if (((pDraw.flags & kProxyMatFlagHasTexMatrix2x3) == 0u) ||
                    firedodoIsIdentityTexMatrix2x3(pDraw.texMatrix2x3))
                {
                    continue;
                }
                TexMatKey key{};
                bool allFinite = true;
                for (std::size_t mi = 0u; mi < 6u; ++mi)
                {
                    const float fv = pDraw.texMatrix2x3[mi];
                    if (!std::isfinite(fv)) { allFinite = false; break; }
                    U32 b = 0u;
                    std::memcpy(&b, &fv, sizeof(b));
                    if (b == 0x80000000u) b = 0u;
                    key.bits[mi] = b;
                }
                if (!allFinite) continue;
                auto it = sTexMatDedupMap.find(key);
                U32 matIdx = 0u;
                if (it != sTexMatDedupMap.end())
                {
                    matIdx = it->second;
                }
                else
                {
                    if (sUniqueDrawTexMatrices.size() >= kFiredodoMaxDrawTexMatricesPerFrame) continue;
                    matIdx = static_cast<U32>(sUniqueDrawTexMatrices.size());
                    FiredodoGpuDrawTexMatrix2x3 gpuTm{};
                    gpuTm.rowU[0] = pDraw.texMatrix2x3[0]; gpuTm.rowU[1] = pDraw.texMatrix2x3[1]; gpuTm.rowU[2] = pDraw.texMatrix2x3[2]; gpuTm.rowU[3] = 0.0f;
                    gpuTm.rowV[0] = pDraw.texMatrix2x3[3]; gpuTm.rowV[1] = pDraw.texMatrix2x3[4]; gpuTm.rowV[2] = pDraw.texMatrix2x3[5]; gpuTm.rowV[3] = 0.0f;
                    sUniqueDrawTexMatrices.push_back(gpuTm);
                    sTexMatDedupMap.emplace(key, matIdx);
                }
                sProxyMatTexMatrixMeta0Bits[pi] = firedodoPackMeta0TexMatrixIndex(matIdx);
                ++texMatrixDrawsCount;
            }
        }
    }
    const U32 uniqueTexMatCount = static_cast<U32>(sUniqueDrawTexMatrices.size());
    bool drawTexMatrixSrvReady = false;
    {
        const U32 allocTexMatElems = std::max<U32>(1u, uniqueTexMatCount);
        if (ensureWave2BMappedUploadBufferLocked(
                st.directPresentDevice,
                st,
                st.directPresentDrawTexMatrixUpload[slot],
                st.directPresentDrawTexMatrixMapped[slot],
                st.directPresentDrawTexMatrixUploadCapBytes[slot],
                allocTexMatElems * static_cast<U32>(sizeof(FiredodoGpuDrawTexMatrix2x3))) &&
            st.directPresentDrawTexMatrixUpload[slot] &&
            st.directPresentDrawTexMatrixMapped[slot])
        {
            auto* dstTexMats =
                static_cast<FiredodoGpuDrawTexMatrix2x3*>(st.directPresentDrawTexMatrixMapped[slot]);
            if (uniqueTexMatCount == 0u)
            {
                dstTexMats[0] = FiredodoGpuDrawTexMatrix2x3{};
            }
            else
            {
                std::memcpy(
                    dstTexMats,
                    sUniqueDrawTexMatrices.data(),
                    static_cast<std::size_t>(uniqueTexMatCount) * sizeof(FiredodoGpuDrawTexMatrix2x3));
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC tmBufSrv = {};
            tmBufSrv.Format = DXGI_FORMAT_UNKNOWN;
            tmBufSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            tmBufSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            tmBufSrv.Buffer.FirstElement = 0u;
            tmBufSrv.Buffer.NumElements = allocTexMatElems;
            tmBufSrv.Buffer.StructureByteStride = sizeof(FiredodoGpuDrawTexMatrix2x3);
            tmBufSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            D3D12_CPU_DESCRIPTOR_HANDLE hTmSrv = frameSrvCpu;
            hTmSrv.ptr += static_cast<SIZE_T>(kDirectNativeDrawTexMatrixSrvSlot) *
                          st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                st.directPresentDrawTexMatrixUpload[slot], &tmBufSrv, hTmSrv);
            drawTexMatrixSrvReady = (uniqueTexMatCount > 0u);
        }
    }
    drawTexMatrixCountThisFrame = drawTexMatrixSrvReady ? uniqueTexMatCount : 0u;
    ng.submittedDxrDrawTexMatrixCount = drawTexMatrixCountThisFrame;
    if (drawTexMatrixCountThisFrame > 0u)
    {
        dxrStaticTexMatrixDigestThisFrame =
            dxrTexMatSum ^ (dxrTexMatXor * 0x9E3779B97F4A7C15ull) ^ 0xA5A55A5Au;
    }
    if (st.directPresentFrameCbvMapped[slot])
    {
        auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        if (drawTexMatrixSrvReady)
        {
            mappedCb->punctualAndWaveBCounts[3] |= kFas19FlagDrawTexMatrixTableActive;
        }
        else
        {
            mappedCb->punctualAndWaveBCounts[3] &= ~kFas19FlagDrawTexMatrixTableActive;
        }
    }
    st.lastUniqueDrawTexMatricesUploaded = drawTexMatrixSrvReady ? uniqueTexMatCount : 0u;
    sFas19Telemetry.gpuTexMatrixDrawsLastFrame.store(
        drawTexMatrixSrvReady ? texMatrixDrawsCount : 0u, std::memory_order_relaxed);
    sFas19Telemetry.gpuTexMatrixUniqueUploadedLastFrame.store(
        st.lastUniqueDrawTexMatricesUploaded, std::memory_order_relaxed);
    sP23CoreDiag.texMatScanSkippedLastFrame.store(
        (bindlessWantThisFrame && !activeDrawsRef.empty() && !shouldScanTexMatrices) ? 1u : 0u,
        std::memory_order_relaxed);
    sP23CoreDiag.texMatDrawsAppliedLastFrame.store(
        drawTexMatrixSrvReady ? texMatrixDrawsCount : 0u, std::memory_order_relaxed);

    if (bindlessWantThisFrame)
    {
        constexpr std::size_t kMaxDxrMetaInstances = 8704u;
        const auto& prevWorldMats16f = gpuSkinStagingScratch().prevDrawWorldMatrices16f;
        const bool riggedAlphaOrdPrep = riggedAlphaOrderedTrialEnabled();

        struct PacketBuildJob
        {
            U32 di = 0u;
            U32 pktIdx = 0u;
            U32 oiOrHint = 0u; // oi when kind == 0; alphaSubPassHint when kind == 2
            U32 csmBoundsIdx = 0xFFFFFFFFu; // slot in sStagedCullBounds for GPU CSM indirect
            U8 kind = 0u;      // 0: opaque/prepass, 1: water, 2: alpha, 3: shadow-opaque, 4: shadow-masked
        };

        struct alignas(64) PacketBuildChunkOut
        {
            WorkerSceneRecordStats stats{};
            std::array<U32, 6> prepassBucketCounts{};
            std::array<U32, 15> litBucketCounts{};
            std::vector<FiredodoGpuInstanceMetaV1> dxrInstances;

            void clear() noexcept
            {
                stats = WorkerSceneRecordStats{};
                prepassBucketCounts.fill(0u);
                litBucketCounts.fill(0u);
                dxrInstances.clear();
            }
        };

        static std::vector<PacketBuildJob> sPacketBuildJobs;
        static std::vector<PacketBuildChunkOut> sPacketBuildChunks;

        sDrawToPacketIdx.assign(activeDrawsRef.size(), 0xFFFFFFFFu);
        sPrepassDrawMode.assign(totalPrepassDraws, 0u);
        sPacketBuildJobs.clear();
        sPacketBuildJobs.reserve(
            totalPrepassDraws + sWaterDrawIndices.size() + sSortedAlphaDraws.size() + sFurShellUpsampleDraws.size() + 64u);

        auto canEmitArenaDraw = [&](const D3D12NativeMeshDrawItem& draw) noexcept -> bool {
            const bool isGpuSkinnedItem = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
            const int wantArenaMode = isGpuSkinnedItem ? 2 : (draw.useStaticArena ? 1 : 0);
            if (wantArenaMode == 2 && !gpuSkinnedBuffersReady) return false;
            if (wantArenaMode == 1 && !staticBuffersReady) return false;
            if (wantArenaMode == 0 && !dynamicBuffersReady) return false;
            return true;
        };

        auto canEmitCameraDraw = [&](const D3D12NativeMeshDrawItem& draw, U32 passStep) noexcept -> bool {
            if (!canEmitArenaDraw(draw)) return false;
            const U32 baseWi = firedodoWorldTexSrvSlotToPoolIdx(draw.textureSlot);
            if (passStep != 1u &&
                (draw.pipelineKind == 1u || draw.pipelineKind == 2u) &&
                baseWi < kDirectNativeWorldTexSlotCount &&
                testWorldSlotBit(slotPacketValidBits, baseWi) &&
                !checkWorldSlotFullChannelsLocal(baseWi, bindlessPrepStats))
            {
                return false;
            }
            return true;
        };

        const U8* const csmCandPtr =
            (gpuCsmIndirectWant && !sDrawCsmCascadeMask.empty()) ? sDrawCsmCascadeMask.data() : nullptr;
        const std::size_t csmCandCount = sDrawCsmCascadeMask.size();
        U32 nextCsmBoundsIdx = indirectWantThisFrame ? static_cast<U32>(totalPrepassDraws) : 0u;
        auto allocExtraCsmBounds = [&](U32 di) noexcept -> U32 {
            if (csmCandPtr && di < csmCandCount &&
                (csmCandPtr[di] & firedodo_d3d12_csm_indirect::kCsmCandEligible) != 0u)
            {
                return nextCsmBoundsIdx++;
            }
            return 0xFFFFFFFFu;
        };

        // Round 138: Reserve contiguous packet indices [0 .. proxyMatPktCount-1] up front for
        // pktProxyMaterialDraws so proxy bucket draws bind basePkt = draw.proxyMaterialFirstSlot
        // in O(1) — zero sProxyFirstSlotToPktBase unordered_map and zero ~8,800 serial job pushes!
        const U32 proxyMatPktCount = static_cast<U32>(pktProxyMaterialDraws.size());
        U32 nextPktIdx = proxyMatPktCount;
        auto allocAndEnqueueDrawJob = [&](U32 di, U32 oiOrHint, U32 csmBIdx, U8 baseKind) noexcept {
            const auto& draw = activeDrawsRef[di];
            if (draw.isProxyPerVertexMaterial &&
                draw.proxyMaterialCount > 0u &&
                static_cast<std::size_t>(draw.proxyMaterialFirstSlot) + static_cast<std::size_t>(draw.proxyMaterialCount) <=
                    static_cast<std::size_t>(proxyMatPktCount))
            {
                const U32 basePkt = draw.proxyMaterialFirstSlot;
                sDrawToPacketIdx[di] = basePkt;
                sPacketBuildJobs.push_back({di, basePkt, oiOrHint, csmBIdx, static_cast<U8>(baseKind | 0x80u)});
                return;
            }
            const U32 pktIdx = nextPktIdx++;
            sDrawToPacketIdx[di] = pktIdx;
            sPacketBuildJobs.push_back({di, pktIdx, oiOrHint, csmBIdx, baseKind});
        };
        for (std::size_t oi = 0u; oi < totalPrepassDraws; ++oi)
        {
            const auto& entry = sSortedOpaqueDraws[oi];
            const auto& draw = activeDrawsRef[entry.di];
            if (entry.pipelineKind == 1u && draw.baseColor[3] <= 1e-4f)
            {
                const U32 rawPreMatFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                const bool authoredMask = pbrAuthoredMaskSceneFlag &&
                    ((rawPreMatFlags & 32u) != 0u) &&
                    ((rawPreMatFlags & kPbrAuthoredMask) != 0u);
                if (authoredMask || draw.texCoordScaleBias[2] > 1e-4f)
                {
                    continue;
                }
            }
            if (!canEmitCameraDraw(draw, 0u))
            {
                continue;
            }
            const U32 bIdx = indirectWantThisFrame ? static_cast<U32>(oi) : allocExtraCsmBounds(entry.di);
            allocAndEnqueueDrawJob(entry.di, static_cast<U32>(oi), bIdx, 0u);
        }

        for (const auto& entry : sMirrorOnlyOpaqueDraws)
        {
            if (entry.di < sDrawToPacketIdx.size() && sDrawToPacketIdx[entry.di] == 0xFFFFFFFFu)
            {
                const auto& mirDraw = activeDrawsRef[entry.di];
                if (canEmitCameraDraw(mirDraw, 0u))
                {
                    allocAndEnqueueDrawJob(entry.di, 0u, allocExtraCsmBounds(entry.di), 5u);
                }
            }
        }

        for (U32 di : sWaterDrawIndices)
        {
            if (di < sDrawToPacketIdx.size() && sDrawToPacketIdx[di] == 0xFFFFFFFFu &&
                canEmitCameraDraw(activeDrawsRef[di], 1u))
            {
                allocAndEnqueueDrawJob(di, 0u, 0xFFFFFFFFu, 1u);
            }
        }

        const float riggedAlphaTwoPassCutoffDistSq = alphaIndirectEnabledThisFrame ? 196.0f : 256.0f;
        for (const auto& entry : sSortedAlphaDraws)
        {
            if (entry.di < sDrawToPacketIdx.size() && sDrawToPacketIdx[entry.di] == 0xFFFFFFFFu)
            {
                const auto& alphaDraw = activeDrawsRef[entry.di];
                if (canEmitCameraDraw(alphaDraw, 2u))
                {
                    const U32 alphaHint =
                        ((alphaDraw.blendMode == 0u) && ((alphaDraw.materialFlags & 128u) != 0u) &&
                         (entry.distSq <= riggedAlphaTwoPassCutoffDistSq))
                        ? (riggedAlphaOrdPrep ? kOrderedRiggedAlphaPass : 1u)
                        : 0u;
                    allocAndEnqueueDrawJob(entry.di, alphaHint, allocExtraCsmBounds(entry.di), 2u);
                }
            }
        }
        for (const auto& entry : sMirrorOnlyAlphaDraws)
        {
            if (entry.di < sDrawToPacketIdx.size() && sDrawToPacketIdx[entry.di] == 0xFFFFFFFFu)
            {
                const auto& alphaDraw = activeDrawsRef[entry.di];
                if (canEmitCameraDraw(alphaDraw, 2u))
                {
                    allocAndEnqueueDrawJob(entry.di, 0u, allocExtraCsmBounds(entry.di), 2u);
                }
            }
        }
        for (const auto& entry : sFurShellUpsampleDraws)
        {
            if (entry.drawIdx < sDrawToPacketIdx.size() && sDrawToPacketIdx[entry.drawIdx] == 0xFFFFFFFFu)
            {
                const auto& furDraw = activeDrawsRef[entry.drawIdx];
                if (canEmitCameraDraw(furDraw, 2u))
                {
                    allocAndEnqueueDrawJob(entry.drawIdx, 0u, allocExtraCsmBounds(entry.drawIdx), 2u);
                }
            }
        }

        if (shadowsToRecord || projShadowsToRecord)
        {
            auto enqueueShadowCasterJobs = [&](const std::vector<U32>& shList, U8 shKind) noexcept {
                for (U32 di : shList)
                {
                    if (di >= sDrawToPacketIdx.size() || sDrawToPacketIdx[di] != 0xFFFFFFFFu) continue;
                    if (!canEmitArenaDraw(activeDrawsRef[di])) continue;
                    allocAndEnqueueDrawJob(di, 0u, allocExtraCsmBounds(di), shKind);
                }
            };
            enqueueShadowCasterJobs(sStaticOpaqueShadowDraws, 3u);
            enqueueShadowCasterJobs(sDynamicOpaqueShadowDraws, 3u);
            enqueueShadowCasterJobs(sStaticMaskedShadowDraws, 4u);
            enqueueShadowCasterJobs(sDynamicMaskedShadowDraws, 4u);
        }

        const bool usePersistentGpuScenePath =
            persistentGpuSceneEnabled() &&
            pktProxyMaterialDraws.empty() &&
            !ng.scatterPipelineInitFailed &&
            ng.scatterSceneRootSig != nullptr &&
            ng.scatterScenePso != nullptr;
        const bool persistentMetaAligned =
            (persistentMetaPtr != nullptr && persistentMetaCount == activeDrawsTotalCount);

        // Round 138/139: When !usePersistentGpuScenePath, pre-ensure ng.gpuDrawPacketUpload[slot]
        // BEFORE parallelFor with allowImmediateShrink=false so even growth frames stream each
        // stack-built FiredodoGpuDrawPacket ONCE directly into ng.gpuDrawPacketUploadMapped[slot]
        // and ensureDirectNativeBindlessAndIndirectBuffersLocked can never shrink-reallocate the
        // upload buffer out from under direct-written packets (which caused R138's stale-buffer GPU hang).
        const U64 wantDirectPktBytes64 =
            (static_cast<U64>(std::max<U32>(1u, nextPktIdx)) * sizeof(FiredodoGpuDrawPacket) + 255ull) & ~255ull;
        // R145: Pre-size active-world packet upload rings to 2 MB (~8K packets) so club entry
        // avoids synchronous 50+ ms CreateCommittedResource step-growth hitches in PacketPreparation.
        const U32 directPktWarmFloorBytes =
            (st.directPresentWorldStarted && nextPktIdx >= 128u) ? (2u * 1024u * 1024u) : 4096u;
        const U32 wantDirectPktBytes32 =
            std::max<U32>(directPktWarmFloorBytes, static_cast<U32>(std::min<U64>(wantDirectPktBytes64, 0x3FFFFFFFull)));
        const bool directWriteUploadEnsured =
            !usePersistentGpuScenePath &&
            nextPktIdx > 0u &&
            wantDirectPktBytes64 <= 0x3FFFFFFFull &&
            st.directPresentDevice != nullptr &&
            ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                wantDirectPktBytes32,
                ng.gpuDrawPacketUpload[slot],
                ng.gpuDrawPacketUploadCapBytes[slot],
                &ng.gpuDrawPacketUploadMapped[slot],
                false,
                cpuProbe);
        const bool directWritePacketsToUpload =
            directWriteUploadEnsured &&
            ng.gpuDrawPacketUpload[slot] != nullptr &&
            ng.gpuDrawPacketUploadMapped[slot] != nullptr &&
            ng.gpuDrawPacketUploadCapBytes[slot] >= wantDirectPktBytes32;
        void* const directWrittenUploadMappedPtr = directWritePacketsToUpload
            ? ng.gpuDrawPacketUploadMapped[slot]
            : nullptr;
        if (!directWritePacketsToUpload)
        {
            sStagedDrawPackets.resize(nextPktIdx);
        }
        const std::size_t totalStagedCullBounds =
            (indirectWantThisFrame || gpuCsmIndirectWant) ? static_cast<std::size_t>(nextCsmBoundsIdx) : 0u;
        if (totalStagedCullBounds > 0u)
        {
            sStagedCullBounds.resize(totalStagedCullBounds);
        }
        initDefaultDxrMetaEntries(sStagedDxrInstanceMeta);
        // Multi-part static DXR uploads its own per-part metadata table (sDxrMultiPartMetaUpload);
        // skip per-draw 4,352-entry fallback metadata packing/copy when DXR is off or static arena is active.
        const bool needPerDrawDxrFallbackMeta =
            !recordCacheOptEnabled() ||
            (FiredodoRenderBridge::getInstance().isDXREnabled() && !staticBuffersReady);
        if (needPerDrawDxrFallbackMeta)
        {
            sStagedDxrInstanceMeta.reserve(std::min<std::size_t>(kMaxDxrMetaInstances, totalPrepassDraws + 4u));
        }

        const PacketBuildJob* const jobsPtr = sPacketBuildJobs.data();
        FiredodoGpuDrawPacket* const stagedPacketsPtr = directWritePacketsToUpload
            ? static_cast<FiredodoGpuDrawPacket*>(directWrittenUploadMappedPtr)
            : sStagedDrawPackets.data();
        FiredodoGpuCullBounds* const stagedCullBoundsPtr =
            (totalStagedCullBounds > 0u) ? sStagedCullBounds.data() : nullptr;
        U8* const prepassDrawModePtr = totalPrepassDraws > 0u ? sPrepassDrawMode.data() : nullptr;
        const OpaqueSortEntry* const sortedOpaquePtr =
            totalPrepassDraws > 0u ? sSortedOpaqueDraws.data() : nullptr;
        const D3D12NativeMeshDrawItem* const drawsDataPtr = activeDrawsRef.data();
        const FiredodoProxyMaterialDrawEntry* const proxyMatDrawsPtr =
            !pktProxyMaterialDraws.empty() ? pktProxyMaterialDraws.data() : nullptr;
        const U32* const proxyMatTexMeta0Ptr =
            drawTexMatrixSrvReady && !sProxyMatTexMatrixMeta0Bits.empty()
                ? sProxyMatTexMatrixMeta0Bits.data()
                : nullptr;
        const std::size_t proxyMatTexMeta0Count = sProxyMatTexMatrixMeta0Bits.size();
        const float* const prevWorldMatsPtr = prevWorldMats16f.data();
        const std::size_t prevWorldMatsFloats = prevWorldMats16f.size();

        const U32* const drawTexMatrixMeta0Ptr =
            drawTexMatrixSrvReady && !sDrawToTexMatrixMeta0Bits.empty()
                ? sDrawToTexMatrixMeta0Bits.data()
                : nullptr;
        const std::size_t drawTexMatrixMeta0Count = sDrawToTexMatrixMeta0Bits.size();
        const U8* const pktEffectiveDynamicPtr =
            !sDrawEffectiveDynamicShadow.empty() ? sDrawEffectiveDynamicShadow.data() : nullptr;
        const std::size_t pktEffectiveDynamicCount = sDrawEffectiveDynamicShadow.size();
        const U8* const pktShadowMapsWithoutPtr = sDrawShadowMapsWithout.data();
        const std::size_t pktShadowMapsWithoutCount = sDrawShadowMapsWithout.size();
        auto shadowMapsWithout = [pktShadowMapsWithoutPtr, pktShadowMapsWithoutCount](std::size_t di) noexcept -> U8 {
            return di < pktShadowMapsWithoutCount ? pktShadowMapsWithoutPtr[di] : U8{0u};
        };

        auto makeWorldShadowDrawItem = [&](
            const D3D12NativeMeshDrawItem& d,
            const FiredodoGpuDrawPacket& worldPkt) noexcept -> D3D12NativeMeshDrawItem
        {
            D3D12NativeMeshDrawItem copy = d;
            copy.worldMatrixCamRel[3] = worldPkt.worldRow0[3];
            copy.worldMatrixCamRel[7] = worldPkt.worldRow1[3];
            copy.worldMatrixCamRel[11] = worldPkt.worldRow2[3];
            if (copy.hasRiggedSortAnchor)
            {
                copy.riggedSortAnchorCamRel[0] += pktCamOrigin[0];
                copy.riggedSortAnchorCamRel[1] += pktCamOrigin[1];
                copy.riggedSortAnchorCamRel[2] += pktCamOrigin[2];
            }
            return copy;
        };

        // Round 138: Dedicated lean packet builder for compact 128-byte Animated Proxy material slots
        // [0 .. proxyMatPktCount-1]. Zero general-scene branches, zero 64-byte prevWorldMat stack copy,
        // and direct sequential streaming into stagedPacketsPtr.
        const float proxyCamNegX = -pktCamOrigin[0];
        const float proxyCamNegY = -pktCamOrigin[1];
        const float proxyCamNegZ = -pktCamOrigin[2];
        auto buildProxyMatPacketRange = [&](
            std::size_t pBeg,
            std::size_t pEnd,
            PacketBuildChunkOut& out) noexcept
        {
            for (std::size_t pi = pBeg; pi < pEnd; ++pi)
            {
                const auto& draw = proxyMatDrawsPtr[pi];
                const U32 texMatMeta0Bits =
                    (proxyMatTexMeta0Ptr && pi < proxyMatTexMeta0Count) ? proxyMatTexMeta0Ptr[pi] : 0u;

                const U32 boundSlot = resolveReadyWorldTexSlotLocal(draw.textureSlot, 2u, true, out.stats);
                const U32 boundNormalSlot = (draw.normalTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.normalTextureSlot, 0u, false, out.stats)
                    : 0u;
                const U32 boundOrmSlot = (draw.ormTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.ormTextureSlot, 0u, true, out.stats)
                    : 0u;
                const U32 boundEmissiveSlot = (draw.emissiveTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.emissiveTextureSlot, 0u, true, out.stats)
                    : 0u;

                const U32 cleanDrawMatFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                U32 effectiveMatFlags = cleanDrawMatFlags & ~kPbrSingleSidedBlend;
                const bool isHashedAlphaDraw = hashedHairAlphaActiveThisFrame &&
                    firedodoIsEligibleHashedAlphaProxyMat(draw);
                if (isHashedAlphaDraw)
                {
                    effectiveMatFlags |= kGpuMeta1HashedAlphaBit;
                }
                float prepassRawCutoff = 0.0f;
                if (draw.pipelineKind == 1u)
                {
                    if (!isHashedAlphaDraw && draw.baseColor[3] > 1e-4f)
                    {
                        float rawCut = draw.texCoordScaleBias[2];
                        if (pbrAuthoredMaskSceneFlag && (cleanDrawMatFlags & 32u) != 0u &&
                            (cleanDrawMatFlags & kPbrAuthoredMask) != 0u && rawCut <= 0.0f)
                        {
                            rawCut = 1.0f / 2048.0f;
                        }
                        if (rawCut > 0.0f)
                        {
                            prepassRawCutoff = rawCut;
                        }
                    }
                }
                else
                {
                    effectiveMatFlags &= ~kPbrAuthoredMask;
                }
                if (boundNormalSlot == 0u) effectiveMatFlags &= ~1u;
                if (boundOrmSlot == 0u) effectiveMatFlags &= ~(2u | 8u);
                if (boundEmissiveSlot == 0u) effectiveMatFlags &= ~4u;

                const bool isPbrCore = ((effectiveMatFlags & (32u | 2048u)) == 32u) && draw.pipelineKind <= 2u;
                const bool usePbrRoleUv = isPbrCore && draw.pbrRoleUvIndex != 0u &&
                    draw.pbrRoleUvIndex <= pbrRoleUvPairCount && ((effectiveMatFlags & (2u | 4u)) != 0u);
                if (usePbrRoleUv) effectiveMatFlags |= kPbrRoleUv;
                if (capturedIblReady && isPbrCore) effectiveMatFlags |= kPbrCapturedIbl;
                const bool usePbrEmissiveRgb = pbrEmissiveRgb && isPbrCore && draw.pbrEmissiveRgb[3] > 0.0f;
                if (usePbrEmissiveRgb) effectiveMatFlags |= kPbrEmissiveRgb;
                if (draw.pipelineKind == 2u) effectiveMatFlags |= 16u;

                FiredodoGpuDrawPacket pkt{};
                pkt.worldRow0[0] = 1.0f; pkt.worldRow0[3] = proxyCamNegX;
                pkt.worldRow1[1] = 1.0f; pkt.worldRow1[3] = proxyCamNegY;
                pkt.worldRow2[2] = 1.0f; pkt.worldRow2[3] = proxyCamNegZ;
                pkt.prevWorldRow0[0] = 1.0f; pkt.prevWorldRow0[3] = proxyCamNegX;
                pkt.prevWorldRow1[1] = 1.0f; pkt.prevWorldRow1[3] = proxyCamNegY;
                pkt.prevWorldRow2[2] = 1.0f; pkt.prevWorldRow2[3] = proxyCamNegZ;
                std::memcpy(pkt.baseColorFactor, draw.baseColor.data(), 4u * sizeof(float));
                std::memcpy(pkt.materialParams, draw.materialParams.data(), 4u * sizeof(float));
                if (usePbrRoleUv)
                {
                    pkt.materialParams[3] = -static_cast<float>(draw.pbrRoleUvIndex);
                }
                pkt.texCoordScaleBias[0] = draw.texCoordScaleBias[0];
                pkt.texCoordScaleBias[1] = draw.texCoordScaleBias[1];
                pkt.texCoordScaleBias[2] = (draw.pipelineKind == 0u || isHashedAlphaDraw)
                    ? 0.0f
                    : (draw.pipelineKind == 2u
                           ? ((draw.blendMode == kFiredodoBlendAdditiveOneOne ||
                               draw.blendMode == kFiredodoBlendModulateDestColor)
                                  ? 0.0f
                                  : 0.01f)
                           : draw.texCoordScaleBias[2]);
                pkt.texCoordScaleBias[3] = static_cast<float>(effectiveMatFlags);
                const bool useLegacySpecRgb = !isPbrCore && (effectiveMatFlags & 2048u) == 0u &&
                    draw.pipelineKind <= 2u && draw.pbrEmissiveRgb[3] < -0.5f;
                if (usePbrEmissiveRgb || useLegacySpecRgb)
                {
                    std::memcpy(pkt.pbrEmissiveRgb, draw.pbrEmissiveRgb.data(), 4u * sizeof(float));
                }
                pkt.srvHeapIndices[0] = boundSlot;
                pkt.srvHeapIndices[1] = boundNormalSlot;
                pkt.srvHeapIndices[2] = boundOrmSlot;
                pkt.srvHeapIndices[3] = boundEmissiveSlot;

                const bool isProxySkinned = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                const bool usePrevSkinned = (draw.flags & kProxyMatFlagUsePrevSkinnedPos) != 0u;
                const U32 prevSkinArenaBits =
                    (isProxySkinned && gpuSkinBatch.plannedSkinnedPrevPos != nullptr)
                        ? ((usePrevSkinned && gpuPreviousSkinnedPositionsReady) ? 2u : 3u)
                        : 0u;
                const U32 skinnedBaseV = (prevSkinArenaBits >= 2u)
                    ? static_cast<U32>(std::max<S32>(0, draw.baseVertex))
                    : 0u;
                pkt.metaPacked[0] = texMatMeta0Bits;
                if ((effectiveMatFlags & 128u) != 0u)
                {
                    const auto pSkinClass = static_cast<firedodo_d3d12_skin_class::SkinClass>(
                        (draw.flags >> kProxyMatSkinClassShift) & 3u);
                    if (pSkinClass == firedodo_d3d12_skin_class::SkinClass::Eye)
                    {
                        pkt.metaPacked[0] |= firedodo_d3d12_skin_class::eyePacketBits(
                            (draw.flags & kProxyMatFlagEyeHasCornea) != 0u);
                    }
                    else
                    {
                        pkt.metaPacked[0] |= firedodo_d3d12_skin_class::packetBits(pSkinClass);
                        if ((draw.flags & kProxyMatFlagFurShell) != 0u)
                        {
                            pkt.metaPacked[0] |= firedodo_d3d12_fur_shell_class::packetBits(
                                true,
                                static_cast<firedodo_d3d12_fur_shell_class::FurShellTier>(
                                    (draw.flags >> kProxyMatHairClassShift) & 3u));
                        }
                        else
                        {
                            pkt.metaPacked[0] |= firedodo_d3d12_hair_class::packetBits(
                                static_cast<firedodo_d3d12_hair_class::HairClass>(
                                    (draw.flags >> kProxyMatHairClassShift) & 3u));
                        }
                    }
                }
                pkt.metaPacked[1] = firedodoPackMetaPackedMatAndDither(
                    effectiveMatFlags, draw.ditherCoverage255, draw.invertBayerDither != 0u);
                const bool pktDynamicShadowCaster =
                    (prevSkinArenaBits >= 2u) || ((effectiveMatFlags & 128u) != 0u);
                pkt.metaPacked[2] =
                    (prevSkinArenaBits << 30u) |
                    (pktDynamicShadowCaster ? kGpuMeta2DynamicShadowCasterBit : 0u) |
                    (skinnedBaseV & kGpuMeta2SkinnedBaseVertMask);
                pkt.metaPacked[3] =
                    static_cast<U32>(floatToFp16Bits(prepassRawCutoff)) |
                    (static_cast<U32>(floatToFp16Bits(firedodoComputeProxyMatShadowMaskCutoff(draw))) << 16u) |
                    firedodo_d3d12_avatar_proxy::kGpuMeta3ProxyPerVertexMatBit;

                stagedPacketsPtr[pi] = pkt;

                if (submittedWorldTextures)
                {
                    noteSubmittedWorldSlotLocal(out.stats, boundSlot, D3D12WorldTextureUseSample::Other);
                    if ((effectiveMatFlags & 1u) != 0u)
                        noteSubmittedWorldSlotLocal(out.stats, boundNormalSlot, D3D12WorldTextureUseSample::Normal);
                    if ((effectiveMatFlags & 2u) != 0u || (effectiveMatFlags & (4096u | 8u)) == 8u)
                        noteSubmittedWorldSlotLocal(out.stats, boundOrmSlot, D3D12WorldTextureUseSample::Other);
                    if ((effectiveMatFlags & 4u) != 0u)
                        noteSubmittedWorldSlotLocal(out.stats, boundEmissiveSlot, D3D12WorldTextureUseSample::Other);
                }
            }
        };

        auto buildPacketJobRange = [&](
            std::size_t jBeg,
            std::size_t jEnd,
            PacketBuildChunkOut& out) noexcept
        {
            for (std::size_t ji = jBeg; ji < jEnd; ++ji)
            {
                const PacketBuildJob job = jobsPtr[ji];
                const bool isProxyBucketSkipPktWrite = ((job.kind & 0x80u) != 0u);
                const U8 effKind = static_cast<U8>(job.kind & 0x7Fu);
                const auto& draw = drawsDataPtr[job.di];
                const U32 texMatMeta0Bits =
                    (drawTexMatrixMeta0Ptr && job.di < drawTexMatrixMeta0Count) ? drawTexMatrixMeta0Ptr[job.di] : 0u;

                if (effKind == 3u || effKind == 4u)
                {
                    FiredodoGpuDrawPacket pkt{};
                    std::memcpy(pkt.worldRow0, &draw.worldMatrixCamRel[0], 4u * sizeof(float));
                    std::memcpy(pkt.worldRow1, &draw.worldMatrixCamRel[4], 4u * sizeof(float));
                    std::memcpy(pkt.worldRow2, &draw.worldMatrixCamRel[8], 4u * sizeof(float));
                    if (usePersistentGpuScenePath)
                    {
                        if ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                        {
                            // GPU-skinned vertices are already in exact world coordinates (camRel was -pktCamOrigin).
                            pkt.worldRow0[3] = 0.0f;
                            pkt.worldRow1[3] = 0.0f;
                            pkt.worldRow2[3] = 0.0f;
                        }
                        else if (persistentMetaAligned && persistentMetaPtr[job.di].hasExactWorldTranslation)
                        {
                            const float* exactWorldT = persistentMetaPtr[job.di].worldTranslation;
                            pkt.worldRow0[3] = exactWorldT[0];
                            pkt.worldRow1[3] = exactWorldT[1];
                            pkt.worldRow2[3] = exactWorldT[2];
                        }
                        else
                        {
                            pkt.worldRow0[3] += pktCamOrigin[0];
                            pkt.worldRow1[3] += pktCamOrigin[1];
                            pkt.worldRow2[3] += pktCamOrigin[2];
                        }
                    }
                    std::memcpy(pkt.prevWorldRow0, pkt.worldRow0, 4u * sizeof(float));
                    std::memcpy(pkt.prevWorldRow1, pkt.worldRow1, 4u * sizeof(float));
                    std::memcpy(pkt.prevWorldRow2, pkt.worldRow2, 4u * sizeof(float));
                    std::memcpy(pkt.baseColorFactor, draw.baseColor.data(), 4u * sizeof(float));
                    std::memcpy(pkt.materialParams, draw.materialParams.data(), 4u * sizeof(float));
                    pkt.texCoordScaleBias[0] = draw.texCoordScaleBias[0];
                    pkt.texCoordScaleBias[1] = draw.texCoordScaleBias[1];
                    pkt.texCoordScaleBias[2] = draw.texCoordScaleBias[2];
                    const U32 cleanFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                    pkt.texCoordScaleBias[3] = static_cast<float>(cleanFlags);
                    pkt.srvHeapIndices[0] = (effKind == 4u)
                        ? resolveReadyWorldTexSlotLocal(draw.textureSlot, 2u, true, out.stats)
                        : 2u;
                    const bool shSkinned = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                    const U32 shArenaBits = shSkinned
                        ? ((gpuSkinBatch.plannedSkinnedPrevPos != nullptr) ? 2u : 0u)
                        : (draw.useStaticArena ? 1u : 0u);
                    const U32 shSkinnedBaseV = (shArenaBits == 2u)
                        ? static_cast<U32>(std::max<S32>(0, draw.baseVertex))
                        : 0u;
                    const bool shDynamicCaster =
                        draw.isDynamicShadowCaster ||
                        (pktEffectiveDynamicPtr != nullptr && job.di < pktEffectiveDynamicCount && pktEffectiveDynamicPtr[job.di] != 0u) ||
                        shSkinned || ((cleanFlags & 128u) != 0u);
                    pkt.metaPacked[0] = texMatMeta0Bits;
                    pkt.metaPacked[1] = firedodoPackMetaPackedMatAndDither(
                        cleanFlags, draw.ditherCoverage255, draw.invertBayerDither != 0u);
                    pkt.metaPacked[2] =
                        (shArenaBits << 30u) |
                        (shDynamicCaster ? kGpuMeta2DynamicShadowCasterBit : 0u) |
                        (draw.isAttachment ? kGpuMeta2AvatarAttachmentBit : 0u) |
                        (shSkinnedBaseV & kGpuMeta2SkinnedBaseVertMask);
                    pkt.metaPacked[3] =
                        static_cast<U32>(floatToFp16Bits(computeShadowMaskCutoff(draw))) << 16u;
                    if (!isProxyBucketSkipPktWrite)
                    {
                        stagedPacketsPtr[job.pktIdx] = pkt;
                    }
                    if (effKind == 4u && submittedWorldTextures)
                        noteSubmittedWorldSlotLocal(out.stats, pkt.srvHeapIndices[0], D3D12WorldTextureUseSample::Other);
                    if (stagedCullBoundsPtr && csmCandPtr && job.csmBoundsIdx != 0xFFFFFFFFu && job.di < csmCandCount)
                    {
                        const D3D12NativeMeshDrawItem shDraw = usePersistentGpuScenePath
                            ? makeWorldShadowDrawItem(draw, pkt)
                            : draw;
                        firedodo_d3d12_csm_indirect::populateShadowCullBoundsFromDraw(
                            stagedCullBoundsPtr[job.csmBoundsIdx], job.pktIdx, shDraw,
                            shSkinned ? 2u : (draw.useStaticArena ? 1u : 0u), csmCandPtr[job.di], false,
                            shadowMapsWithout(job.di));
                        if (usePersistentGpuScenePath)
                        {
                            stagedCullBoundsPtr[job.csmBoundsIdx].cullFlags |=
                                firedodo_d3d12_gpu_scene::kCullFlagSkipMainIndirect;
                        }
                    }
                    continue;
                }

                const U32 passStep = (effKind == 5u) ? 0u : static_cast<U32>(effKind);
                const U32 alphaSubPassHint = (effKind == 2u) ? job.oiOrHint : 0u;
                float prepassRawCutoff = 0.0f;
                U8 preMode = 1u;

                if (effKind == 0u)
                {
                    const auto& entry = sortedOpaquePtr[job.oiOrHint];
                    const bool hasBayerClip = firedodoIsBayerDitherActive(draw.ditherCoverage255);
                    if (hasBayerClip)
                    {
                        preMode = 2u;
                    }
                    const bool isHashedAlphaEntry = hashedHairAlphaActiveThisFrame &&
                        entry.pipelineKind == 1u &&
                        firedodoIsEligibleHashedAlphaDraw(draw);
                    if (isHashedAlphaEntry)
                    {
                        preMode = 2u;
                        prepassRawCutoff = 0.0f;
                    }
                    else if (entry.pipelineKind == 1u && (draw.pipelineKind == 1u || draw.texCoordScaleBias[2] > 0.0f ||
                        ((draw.materialFlags & 32u) != 0u && (draw.materialFlags & kPbrAuthoredMask) != 0u)))
                    {
                        const U32 rawPreMatFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                        const bool isGltfPbrMask = (rawPreMatFlags & 32u) != 0u;
                        const bool authoredMask = pbrAuthoredMaskSceneFlag && isGltfPbrMask &&
                            (rawPreMatFlags & kPbrAuthoredMask) != 0u;
                        float rawCut = draw.texCoordScaleBias[2];
                        if (authoredMask && rawCut <= 0.0f)
                        {
                            rawCut = 1.0f / 2048.0f;
                        }
                        if (draw.baseColor[3] > 1e-4f && rawCut > 0.0f)
                        {
                            prepassRawCutoff = rawCut;
                            preMode = 2u;
                        }
                    }
                    prepassDrawModePtr[job.oiOrHint] = preMode;
                }

                const bool isGpuSkinnedItem = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                const int wantArenaMode = isGpuSkinnedItem ? 2 : (draw.useStaticArena ? 1 : 0);

                const U32 boundSlot = resolveReadyWorldTexSlotLocal(
                    draw.textureSlot, 2u, passStep != 1u, out.stats);
                const U32 boundNormalSlot = (draw.normalTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.normalTextureSlot, 0u, false, out.stats)
                    : 0u;
                const U32 boundOrmSlot = (passStep != 1u && draw.ormTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.ormTextureSlot, 0u, true, out.stats)
                    : 0u;
                const U32 boundEmissiveSlot = (passStep != 1u && draw.emissiveTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(draw.emissiveTextureSlot, 0u, true, out.stats)
                    : 0u;

                const U32 cleanDrawMatFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                U32 effectiveMatFlags = cleanDrawMatFlags;
                effectiveMatFlags &= ~kPbrSingleSidedBlend;
                const bool isHashedAlphaDraw = hashedHairAlphaActiveThisFrame &&
                    firedodoIsEligibleHashedAlphaDraw(draw);
                if (isHashedAlphaDraw)
                {
                    effectiveMatFlags |= kGpuMeta1HashedAlphaBit;
                }
                if (draw.pipelineKind != 1u) effectiveMatFlags &= ~kPbrAuthoredMask;
                if (boundNormalSlot == 0u) effectiveMatFlags &= ~1u;
                if (boundOrmSlot == 0u) effectiveMatFlags &= ~(2u | 8u);
                if (boundEmissiveSlot == 0u) effectiveMatFlags &= ~4u;

                const bool usePbrRoleUv = draw.pbrRoleUvIndex != 0u &&
                    draw.pbrRoleUvIndex <= pbrRoleUvPairCount && draw.pipelineKind <= 2u &&
                    (effectiveMatFlags & (32u | 2048u)) == 32u &&
                    (effectiveMatFlags & (2u | 4u)) != 0u;
                if (usePbrRoleUv)
                {
                    effectiveMatFlags |= kPbrRoleUv;
                }
                const bool useCapturedIbl = capturedIblReady &&
                    (effectiveMatFlags & (32u | 2048u)) == 32u && draw.pipelineKind <= 2u;
                if (useCapturedIbl)
                {
                    effectiveMatFlags |= kPbrCapturedIbl;
                }
                const bool usePbrEmissiveRgb = pbrEmissiveRgb && draw.pbrEmissiveRgb[3] > 0.0f &&
                    (effectiveMatFlags & (32u | 2048u)) == 32u && draw.pipelineKind <= 2u;
                if (usePbrEmissiveRgb)
                {
                    effectiveMatFlags |= kPbrEmissiveRgb;
                }
                if (draw.pipelineKind == 2u)
                {
                    effectiveMatFlags |= 16u;
                    if (useLegacyAlphaNearGeometry(
                            legacyAlphaNearGeometry,
                            draw.hasLocalCenter,
                            draw.isTerrain,
                            draw.pipelineKind,
                            effectiveMatFlags,
                            passStep,
                            alphaSubPassHint) &&
                        legacyAlphaMayCrossNearAfterPull(
                            unjitteredViewProj,
                            draw.worldMatrixCamRel,
                            draw.localCenter,
                            draw.worldHalfExtents))
                    {
                        effectiveMatFlags |= kLegacyAlphaNearGeometry;
                        ++out.stats.legacyAlphaNearGeometryDraws;
                    }
                }

                bool hasPrevWorldOverride = false;
                std::array<float, 16> prevWorldMat = draw.worldMatrixCamRel;
                if (job.di < prevDrawWorldMatrixCount &&
                    static_cast<std::size_t>(job.di + 1u) * 16u <= prevWorldMatsFloats)
                {
                    std::memcpy(
                        prevWorldMat.data(),
                        prevWorldMatsPtr + static_cast<std::size_t>(job.di) * 16u,
                        16u * sizeof(float));
                    hasPrevWorldOverride = true;
                }

                FiredodoGpuDrawPacket pkt{};
                std::memcpy(pkt.worldRow0, &draw.worldMatrixCamRel[0], 4u * sizeof(float));
                std::memcpy(pkt.worldRow1, &draw.worldMatrixCamRel[4], 4u * sizeof(float));
                std::memcpy(pkt.worldRow2, &draw.worldMatrixCamRel[8], 4u * sizeof(float));
                if (usePersistentGpuScenePath)
                {
                    if ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                    {
                        // GPU-skinned vertices are already in exact world coordinates (camRel was -pktCamOrigin).
                        pkt.worldRow0[3] = 0.0f;
                        pkt.worldRow1[3] = 0.0f;
                        pkt.worldRow2[3] = 0.0f;
                    }
                    else if (persistentMetaAligned && persistentMetaPtr[job.di].hasExactWorldTranslation)
                    {
                        const float* exactWorldT = persistentMetaPtr[job.di].worldTranslation;
                        pkt.worldRow0[3] = exactWorldT[0];
                        pkt.worldRow1[3] = exactWorldT[1];
                        pkt.worldRow2[3] = exactWorldT[2];
                    }
                    else
                    {
                        pkt.worldRow0[3] += pktCamOrigin[0];
                        pkt.worldRow1[3] += pktCamOrigin[1];
                        pkt.worldRow2[3] += pktCamOrigin[2];
                    }
                }
                if (hasPrevWorldOverride && !isGpuSkinnedItem)
                {
                    std::memcpy(pkt.prevWorldRow0, &prevWorldMat[0], 4u * sizeof(float));
                    std::memcpy(pkt.prevWorldRow1, &prevWorldMat[4], 4u * sizeof(float));
                    std::memcpy(pkt.prevWorldRow2, &prevWorldMat[8], 4u * sizeof(float));
                    if (usePersistentGpuScenePath)
                    {
                        pkt.prevWorldRow0[3] += pktCamOrigin[0];
                        pkt.prevWorldRow1[3] += pktCamOrigin[1];
                        pkt.prevWorldRow2[3] += pktCamOrigin[2];
                    }
                }
                else
                {
                    std::memcpy(pkt.prevWorldRow0, pkt.worldRow0, 4u * sizeof(float));
                    std::memcpy(pkt.prevWorldRow1, pkt.worldRow1, 4u * sizeof(float));
                    std::memcpy(pkt.prevWorldRow2, pkt.worldRow2, 4u * sizeof(float));
                }
                std::memcpy(pkt.baseColorFactor, draw.baseColor.data(), 4u * sizeof(float));
                std::memcpy(pkt.materialParams, draw.materialParams.data(), 4u * sizeof(float));
                if (usePbrRoleUv)
                {
                    pkt.materialParams[3] = -static_cast<float>(draw.pbrRoleUvIndex);
                }
                if (draw.isPlanarMirrorReceiver)
                {
                    effectiveMatFlags |= kMatFlagPlanarMirrorReceiver;
                }
                pkt.texCoordScaleBias[0] = draw.texCoordScaleBias[0];
                pkt.texCoordScaleBias[1] = draw.texCoordScaleBias[1];
                pkt.texCoordScaleBias[2] = (passStep == 1u || draw.pipelineKind == 0u || isHashedAlphaDraw)
                    ? 0.0f
                    : (draw.pipelineKind == 2u
                           ? ((draw.blendMode == kFiredodoBlendAdditiveOneOne ||
                               draw.blendMode == kFiredodoBlendModulateDestColor)
                                  ? 0.0f
                                  : 0.01f)
                           : draw.texCoordScaleBias[2]);
                pkt.texCoordScaleBias[3] = static_cast<float>(effectiveMatFlags);
                const bool useLegacySpecRgb = ((effectiveMatFlags & (32u | 2048u)) == 0u) &&
                    draw.pipelineKind <= 2u && draw.pbrEmissiveRgb[3] < -0.5f;
                if (usePbrEmissiveRgb || useLegacySpecRgb)
                {
                    std::memcpy(pkt.pbrEmissiveRgb, draw.pbrEmissiveRgb.data(), 4u * sizeof(float));
                }
                pkt.srvHeapIndices[0] = boundSlot;
                pkt.srvHeapIndices[1] = boundNormalSlot;
                pkt.srvHeapIndices[2] = boundOrmSlot;
                pkt.srvHeapIndices[3] = boundEmissiveSlot;

                // Tag GPU-skinned draws with mode 2 (valid prevSkinnedPos) or mode 3 (retained pose:
                // prevLocalPos == currLocalPos, while skinnedBaseV remains valid for smooth vertex tangents in .w).
                const U32 prevSkinArenaBits =
                    (wantArenaMode == 2 && gpuSkinBatch.plannedSkinnedPrevPos != nullptr)
                        ? ((draw.usePreviousSkinnedPosition && gpuPreviousSkinnedPositionsReady) ? 2u : 3u)
                        : (wantArenaMode == 1 ? 1u : 0u);
                const U32 skinnedBaseV = (prevSkinArenaBits >= 2u)
                    ? static_cast<U32>(std::max<S32>(0, draw.baseVertex))
                    : 0u;
                U32 debugMetaBits = 0u;
                if ((draw.materialFlags & kMatFlagDebugAlphaRed) != 0u || draw.debugAlphaMode == 1u)
                {
                    debugMetaBits |= kGpuMeta0DebugAlphaRed;
                }
                if ((draw.materialFlags & kMatFlagDebugAlphaBlue) != 0u || draw.debugAlphaMode == 2u)
                {
                    debugMetaBits |= kGpuMeta0DebugAlphaBlue;
                }
                if ((draw.materialFlags & kMatFlagWorldHighlight) != 0u || draw.debugAlphaMode == 3u)
                {
                    debugMetaBits |= kGpuMeta0WorldHighlight;
                }
                if (debugMetaBits != 0u)
                {
                    ++out.stats.debugAlphaDraws;
                }
                const U32 particleMetaBit =
                    (draw.isParticle || (draw.materialFlags & kMatFlagParticleDraw) != 0u)
                        ? kGpuMeta0ParticleDraw
                        : 0u;
                const U32 terrainRegionBits = ((effectiveMatFlags & 2048u) != 0u)
                    ? ((static_cast<U32>(draw.terrainRegionIndex) & 31u) << 3u)
                    : 0u;
                pkt.metaPacked[0] =
                    terrainRegionBits |
                    debugMetaBits |
                    particleMetaBit |
                    texMatMeta0Bits;
                if ((effectiveMatFlags & 2048u) == 0u)
                {
                    if ((effectiveMatFlags & 128u) != 0u)
                    {
                        // A rigged draw has no terrain region; bits 3..4 say skin/clothes/eye,
                        // bits 5..7 hold either HairClass (bit 7 == 0), FurShell + tier (bit 7 == 1),
                        // or bit 5 = external cornea overlay when SkinClass == Eye.
                        const auto resolvedSkinClass = firedodo_d3d12_skin_class::classOnAvatar(
                            draw.skinClass, draw.ownerBodyIsBaked, draw.isKnownNonSkinOrgan);
                        if (resolvedSkinClass == firedodo_d3d12_skin_class::SkinClass::Eye)
                        {
                            pkt.metaPacked[0] |= firedodo_d3d12_skin_class::eyePacketBits(
                                draw.ownerHasEyeCorneaOverlay || draw.isEyeCorneaOverlayCandidate);
                        }
                        else
                        {
                            pkt.metaPacked[0] |= firedodo_d3d12_skin_class::packetBits(resolvedSkinClass);
                            if (draw.isFurShell)
                            {
                                pkt.metaPacked[0] |= firedodo_d3d12_fur_shell_class::packetBits(true, draw.furShellTier);
                            }
                            else
                            {
                                pkt.metaPacked[0] |= firedodo_d3d12_hair_class::packetBits(draw.hairClass);
                            }
                        }
                    }
                    else if (draw.isAttachment && draw.skinClass == firedodo_d3d12_skin_class::SkinClass::Eye)
                    {
                        pkt.metaPacked[0] |= firedodo_d3d12_skin_class::eyePacketBits(
                            draw.ownerHasEyeCorneaOverlay || draw.isEyeCorneaOverlayCandidate);
                    }
                    else if (draw.isFurShell)
                    {
                        pkt.metaPacked[0] |= firedodo_d3d12_fur_shell_class::packetBits(true, draw.furShellTier);
                    }
                    else if (draw.isAttachment && draw.hairClass != firedodo_d3d12_hair_class::HairClass::None)
                    {
                        pkt.metaPacked[0] |= firedodo_d3d12_hair_class::packetBits(draw.hairClass);
                    }
                }
                pkt.metaPacked[1] = firedodoPackMetaPackedMatAndDither(
                    effectiveMatFlags, draw.ditherCoverage255, draw.invertBayerDither != 0u);
                const bool pktDynamicShadowCaster =
                    draw.isDynamicShadowCaster ||
                    (pktEffectiveDynamicPtr != nullptr && job.di < pktEffectiveDynamicCount && pktEffectiveDynamicPtr[job.di] != 0u) ||
                    (prevSkinArenaBits >= 2u) ||
                    ((effectiveMatFlags & 128u) != 0u);
                pkt.metaPacked[2] =
                    (prevSkinArenaBits << 30u) |
                    (pktDynamicShadowCaster ? kGpuMeta2DynamicShadowCasterBit : 0u) |
                    (draw.isAttachment ? kGpuMeta2AvatarAttachmentBit : 0u) |
                    (skinnedBaseV & kGpuMeta2SkinnedBaseVertMask);
                pkt.metaPacked[3] =
                    static_cast<U32>(floatToFp16Bits(prepassRawCutoff)) |
                    (static_cast<U32>(floatToFp16Bits(computeShadowMaskCutoff(draw))) << 16u);

                if (!isProxyBucketSkipPktWrite)
                {
                    stagedPacketsPtr[job.pktIdx] = pkt;
                }

                if (submittedWorldTextures)
                {
                    noteSubmittedWorldSlotLocal(
                        out.stats,
                        boundSlot,
                        (passStep == 1u) ? D3D12WorldTextureUseSample::Normal : D3D12WorldTextureUseSample::Other);
                    if ((effectiveMatFlags & 1u) != 0u)
                    {
                        noteSubmittedWorldSlotLocal(out.stats, boundNormalSlot, D3D12WorldTextureUseSample::Normal);
                    }
                    if (passStep != 1u)
                    {
                        if ((effectiveMatFlags & 2u) != 0u || (effectiveMatFlags & (4096u | 8u)) == 8u)
                        {
                            noteSubmittedWorldSlotLocal(out.stats, boundOrmSlot, D3D12WorldTextureUseSample::Other);
                        }
                        if ((effectiveMatFlags & 4u) != 0u && draw.materialParams[2] > 0.0f)
                        {
                            noteSubmittedWorldSlotLocal(out.stats, boundEmissiveSlot, D3D12WorldTextureUseSample::Other);
                        }
                    }
                }
                if (traceWorldDraws)
                {
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(boundSlot);
                    if (wi < kDirectNativeWorldTexSlotCount)
                    {
                        const U64 key = frameWorldTexKeySnapAt(wi);
                        for (std::size_t ti = 0u; ti < tracedWorldKeys.size(); ++ti)
                        {
                            if (tracedWorldKeys[ti] != 0u && key == tracedWorldKeys[ti])
                            {
                                out.stats.tracedWorldDrawSlots[ti] = boundSlot;
                            }
                        }
                    }
                }
                if (traceWorldDraws && (effectiveMatFlags & 1u) != 0u)
                {
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(boundNormalSlot);
                    if (wi < kDirectNativeWorldTexSlotCount)
                    {
                        const U64 key = frameWorldTexKeySnapAt(wi);
                        if (textureTrace.matchesKey(key) && worldTexRoleOf(key) != WorldTexRole::Unknown)
                        {
                            out.stats.bc5TrialNormalDrawSlot = boundNormalSlot;
                        }
                    }
                }
                if (frameWorldMediaSrvSlotSnap != 0u &&
                    swapChainBackBuffer &&
                    st.directPresentWorldStarted &&
                    passStep != 1u &&
                    boundSlot == frameWorldMediaSrvSlotSnap)
                {
                    out.stats.recordedWorldMediaRevision =
                        std::max(out.stats.recordedWorldMediaRevision, frameWorldMediaActiveRevSnap);
                }
                if (usePbrEmissiveRgb) ++out.stats.pbrEmissiveRgbDraws;
                if (useCapturedIbl) ++out.stats.pbrCapturedIblEligibleDraws;
                if ((effectiveMatFlags & kPbrAuthoredMask) != 0u) ++out.stats.pbrAuthoredMaskDraws;
                if (usePbrRoleUv) ++out.stats.pbrRoleUvDraws;

                if (effKind == 0u && indirectWantThisFrame)
                {
                    ++out.stats.drawIndexedCount;
                    ++out.stats.threeDDrawCalls;
                    if (draw.useStaticArena || isGpuSkinnedItem)
                    {
                        ++out.stats.staticDrawsFromArena;
                    }
                    else
                    {
                        ++out.stats.dynamicDrawsUploaded;
                    }

                    const auto& entry = sortedOpaquePtr[job.oiOrHint];
                    const U32 arenaIdx = static_cast<U32>(entry.arenaMode) % 3u;
                    const U32 prepassBucket = ((preMode == 2u) ? 3u : 0u) + arenaIdx;
                    const bool litUseMaskPso = (entry.pipelineKind == 1u) || (preMode == 2u);
                    const U32 litBucket =
                        (litUseMaskPso
                             ? 12u
                             : (static_cast<U32>(entry.specializedKind & 3u) * 3u)) +
                        arenaIdx;
                    ++out.prepassBucketCounts[prepassBucket];
                    ++out.litBucketCounts[litBucket];

                    FiredodoGpuCullBounds cbnd{};
                    cbnd.indexCount = draw.indexCount;
                    cbnd.firstIndex = draw.firstIndex;
                    cbnd.baseVertex = draw.baseVertex;
                    cbnd.drawPacketIdx = job.pktIdx;
                    cbnd.packedBuckets = (prepassBucket & 0xFFFFu) | ((litBucket & 0xFFFFu) << 16u);
                    cbnd.prevExtentPad = (arenaIdx == 2u) ? 0.25f : 0.0f;

                    U32 cFlags = 0u;
                    if (draw.isTerrain) cFlags |= 2u;
                    if (arenaIdx == 0u) cFlags |= 4u;
                    if (arenaIdx == 2u) cFlags |= 8u;
                    if (!draw.isTerrain)
                    {
                        if (draw.useStaticArena && !isGpuSkinnedItem && (cleanDrawMatFlags & 128u) == 0u && !pktDynamicShadowCaster)
                        {
                            cFlags |= kGpuCullFlagStaticShadowCaster;
                        }
                        else
                        {
                            cFlags |= kGpuCullFlagDynamicShadowCaster;
                        }
                    }

                    if (entry.hasValidCullBounds != 0u && !draw.isTerrain)
                    {
                        const float hx = draw.worldHalfExtents[0];
                        const float hy = draw.worldHalfExtents[1];
                        const float hz = draw.worldHalfExtents[2];
                        if (std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz) &&
                            hx >= 0.0f && hy >= 0.0f && hz >= 0.0f)
                        {
                            float curCx = entry.cx;
                            float curCy = entry.cy;
                            float curCz = entry.cz;
                            float prevCx = prevWorldMat[3];
                            float prevCy = prevWorldMat[7];
                            float prevCz = prevWorldMat[11];
                            if (usePersistentGpuScenePath)
                            {
                                curCx = pkt.worldRow0[3];
                                curCy = pkt.worldRow1[3];
                                curCz = pkt.worldRow2[3];
                                prevCx = pkt.prevWorldRow0[3];
                                prevCy = pkt.prevWorldRow1[3];
                                prevCz = pkt.prevWorldRow2[3];
                                if (draw.hasLocalCenter)
                                {
                                    const float vx = draw.localCenter[0];
                                    const float vy = draw.localCenter[1];
                                    const float vz = draw.localCenter[2];
                                    curCx += vx * pkt.worldRow0[0] + vy * pkt.worldRow0[1] + vz * pkt.worldRow0[2];
                                    curCy += vx * pkt.worldRow1[0] + vy * pkt.worldRow1[1] + vz * pkt.worldRow1[2];
                                    curCz += vx * pkt.worldRow2[0] + vy * pkt.worldRow2[1] + vz * pkt.worldRow2[2];
                                    prevCx += vx * pkt.prevWorldRow0[0] + vy * pkt.prevWorldRow0[1] + vz * pkt.prevWorldRow0[2];
                                    prevCy += vx * pkt.prevWorldRow1[0] + vy * pkt.prevWorldRow1[1] + vz * pkt.prevWorldRow1[2];
                                    prevCz += vx * pkt.prevWorldRow2[0] + vy * pkt.prevWorldRow2[1] + vz * pkt.prevWorldRow2[2];
                                }
                            }
                            else if (draw.hasLocalCenter)
                            {
                                const float vx = draw.localCenter[0];
                                const float vy = draw.localCenter[1];
                                const float vz = draw.localCenter[2];
                                prevCx += vx * prevWorldMat[0] + vy * prevWorldMat[1] + vz * prevWorldMat[2];
                                prevCy += vx * prevWorldMat[4] + vy * prevWorldMat[5] + vz * prevWorldMat[6];
                                prevCz += vx * prevWorldMat[8] + vy * prevWorldMat[9] + vz * prevWorldMat[10];
                            }
                            cbnd.minCamRel[0] = curCx - hx;
                            cbnd.minCamRel[1] = curCy - hy;
                            cbnd.minCamRel[2] = curCz - hz;
                            cbnd.maxCamRel[0] = curCx + hx;
                            cbnd.maxCamRel[1] = curCy + hy;
                            cbnd.maxCamRel[2] = curCz + hz;

                            const float dxPrev = prevCx - curCx;
                            const float dyPrev = prevCy - curCy;
                            const float dzPrev = prevCz - curCz;
                            if (std::isfinite(dxPrev) && std::isfinite(dyPrev) && std::isfinite(dzPrev) &&
                                (dxPrev * dxPrev + dyPrev * dyPrev + dzPrev * dzPrev) <= (16.0f * 16.0f))
                            {
                                cbnd.prevDeltaCamRel[0] = dxPrev;
                                cbnd.prevDeltaCamRel[1] = dyPrev;
                                cbnd.prevDeltaCamRel[2] = dzPrev;
                            }
                            cFlags |= 1u;
                            if (std::max({hx, hy, hz}) >= 64.0f)
                            {
                                cFlags |= 2u;
                            }
                        }
                    }
                    cbnd.cullFlags = cFlags;
                    if (csmCandPtr && job.di < csmCandCount &&
                        (csmCandPtr[job.di] & firedodo_d3d12_csm_indirect::kCsmCandEligible) != 0u)
                    {
                        const D3D12NativeMeshDrawItem shDraw = usePersistentGpuScenePath
                            ? makeWorldShadowDrawItem(draw, pkt)
                            : draw;
                        firedodo_d3d12_csm_indirect::populateShadowCullBoundsFromDraw(
                            cbnd, job.pktIdx, shDraw, static_cast<U32>(wantArenaMode), csmCandPtr[job.di], true,
                            shadowMapsWithout(job.di));
                    }
                    stagedCullBoundsPtr[job.oiOrHint] = cbnd;
                }
                else if (stagedCullBoundsPtr && csmCandPtr && job.csmBoundsIdx != 0xFFFFFFFFu && job.di < csmCandCount)
                {
                    const D3D12NativeMeshDrawItem shDraw = usePersistentGpuScenePath
                        ? makeWorldShadowDrawItem(draw, pkt)
                        : draw;
                    firedodo_d3d12_csm_indirect::populateShadowCullBoundsFromDraw(
                        stagedCullBoundsPtr[job.csmBoundsIdx], job.pktIdx, shDraw,
                        static_cast<U32>(wantArenaMode), csmCandPtr[job.di], false,
                        shadowMapsWithout(job.di));
                    if (usePersistentGpuScenePath)
                    {
                        stagedCullBoundsPtr[job.csmBoundsIdx].cullFlags |=
                            firedodo_d3d12_gpu_scene::kCullFlagSkipMainIndirect;
                    }
                }

                if (needPerDrawDxrFallbackMeta &&
                    effKind == 0u &&
                    (wantArenaMode == 1 || wantArenaMode == 2) &&
                    out.dxrInstances.size() < kMaxDxrMetaInstances)
                {
                    FiredodoGpuInstanceMetaV1 instMeta{};
                    instMeta.vbArenaKind = static_cast<U32>(wantArenaMode);
                    instMeta.firstIndex = draw.firstIndex;
                    instMeta.baseVertex = draw.baseVertex;
                    instMeta.baseColorHeapIdx = boundSlot;
                    instMeta.normalHeapIdx = boundNormalSlot;
                    instMeta.ormHeapIdx = boundOrmSlot;
                    instMeta.materialFlags = effectiveMatFlags;
                    instMeta.samplerHeapIdx = 0u;
                    std::memcpy(instMeta.baseColor, draw.baseColor.data(), 4u * sizeof(float));
                    const bool isTerrainUv = (effectiveMatFlags & 2048u) != 0u;
                    instMeta.uvScaleAndCutoff[0] = isTerrainUv ? draw.texCoordScaleBias[0] : 1.0f;
                    instMeta.uvScaleAndCutoff[1] = isTerrainUv ? draw.texCoordScaleBias[1] : 1.0f;
                    instMeta.uvScaleAndCutoff[2] = pkt.texCoordScaleBias[2];
                    instMeta.uvScaleAndCutoff[3] = std::clamp(draw.materialParams[0], 0.001f, 1.0f);
                    out.dxrInstances.push_back(instMeta);
                }
            }
        };

        auto mergePacketChunkOut = [&](const PacketBuildChunkOut& chunk) {
            bindlessPrepStats.drawIndexedCount += chunk.stats.drawIndexedCount;
            bindlessPrepStats.threeDDrawCalls += chunk.stats.threeDDrawCalls;
            bindlessPrepStats.staticDrawsFromArena += chunk.stats.staticDrawsFromArena;
            bindlessPrepStats.dynamicDrawsUploaded += chunk.stats.dynamicDrawsUploaded;
            bindlessPrepStats.textureKeyRejectChecks += chunk.stats.textureKeyRejectChecks;
            bindlessPrepStats.recordedWorldMediaRevision = std::max(
                bindlessPrepStats.recordedWorldMediaRevision,
                chunk.stats.recordedWorldMediaRevision);
            bindlessPrepStats.legacyAlphaNearGeometryDraws += chunk.stats.legacyAlphaNearGeometryDraws;
            bindlessPrepStats.pbrEmissiveRgbDraws += chunk.stats.pbrEmissiveRgbDraws;
            bindlessPrepStats.pbrCapturedIblEligibleDraws += chunk.stats.pbrCapturedIblEligibleDraws;
            bindlessPrepStats.pbrAuthoredMaskDraws += chunk.stats.pbrAuthoredMaskDraws;
            bindlessPrepStats.pbrRoleUvDraws += chunk.stats.pbrRoleUvDraws;
            bindlessPrepStats.debugAlphaDraws += chunk.stats.debugAlphaDraws;
            for (std::size_t ti = 0u; ti < tracedWorldDrawSlots.size(); ++ti)
            {
                if (chunk.stats.tracedWorldDrawSlots[ti] != 0u)
                {
                    bindlessPrepStats.tracedWorldDrawSlots[ti] = chunk.stats.tracedWorldDrawSlots[ti];
                }
            }
            if (chunk.stats.bc5TrialNormalDrawSlot != 0u)
            {
                bindlessPrepStats.bc5TrialNormalDrawSlot = chunk.stats.bc5TrialNormalDrawSlot;
            }
            for (std::size_t w = 0u; w < kWorldBitWords; ++w)
            {
                bindlessPrepStats.roleUpgradeBits[w] |= chunk.stats.roleUpgradeBits[w];
                bindlessPrepStats.usedNormalSlotBits[w] |= chunk.stats.usedNormalSlotBits[w];
                bindlessPrepStats.usedOtherSlotBits[w] |= chunk.stats.usedOtherSlotBits[w];
            }
            for (std::size_t b = 0u; b < srcPrepassBucketCounts.size(); ++b)
            {
                srcPrepassBucketCounts[b] += chunk.prepassBucketCounts[b];
            }
            for (std::size_t b = 0u; b < srcLitBucketCounts.size(); ++b)
            {
                srcLitBucketCounts[b] += chunk.litBucketCounts[b];
            }
            if (!chunk.dxrInstances.empty() && sStagedDxrInstanceMeta.size() < kMaxDxrMetaInstances)
            {
                const std::size_t room = kMaxDxrMetaInstances - sStagedDxrInstanceMeta.size();
                const std::size_t take = std::min<std::size_t>(room, chunk.dxrInstances.size());
                sStagedDxrInstanceMeta.insert(
                    sStagedDxrInstanceMeta.end(),
                    chunk.dxrInstances.begin(),
                    chunk.dxrInstances.begin() + take);
            }
        };

        const std::size_t totalProxyWork = static_cast<std::size_t>(proxyMatPktCount);
        const std::size_t totalJobs = sPacketBuildJobs.size();
        const std::size_t totalWorkItems = totalProxyWork + totalJobs;
        constexpr std::size_t kMinParallelPacketJobs = 512u;
        constexpr std::size_t kPacketChunkJobs = 256u;
        if (totalWorkItems >= kMinParallelPacketJobs)
        {
            const std::size_t numChunks =
                std::min<std::size_t>(16u, (totalWorkItems + kPacketChunkJobs - 1u) / kPacketChunkJobs);
            const std::size_t itemsPerChunk = (totalWorkItems + numChunks - 1u) / numChunks;
            if (sPacketBuildChunks.size() < numChunks)
            {
                sPacketBuildChunks.resize(numChunks);
            }
            PacketBuildChunkOut* const chunksPtr = sPacketBuildChunks.data();
            const std::size_t chunksCap = sPacketBuildChunks.size();
            FiredodoD3D12MultiCorePool::instance().parallelFor(
                numChunks, [&](std::size_t ci) noexcept {
                    if (ci >= chunksCap) return;
                    auto& chunk = chunksPtr[ci];
                    chunk.clear();
                    const std::size_t wBeg = ci * itemsPerChunk;
                    const std::size_t wEnd = std::min<std::size_t>(totalWorkItems, wBeg + itemsPerChunk);
                    if (wBeg < totalProxyWork)
                    {
                        buildProxyMatPacketRange(wBeg, std::min<std::size_t>(wEnd, totalProxyWork), chunk);
                    }
                    if (wEnd > totalProxyWork)
                    {
                        const std::size_t jBeg = (wBeg > totalProxyWork) ? (wBeg - totalProxyWork) : 0u;
                        const std::size_t jEnd = wEnd - totalProxyWork;
                        if (jBeg < jEnd)
                        {
                            if (needPerDrawDxrFallbackMeta)
                            {
                                chunk.dxrInstances.reserve(std::min<std::size_t>(kMaxDxrMetaInstances, jEnd - jBeg));
                            }
                            buildPacketJobRange(jBeg, jEnd, chunk);
                        }
                    }
                }, cpuProbe);
            for (std::size_t ci = 0u; ci < numChunks; ++ci)
            {
                mergePacketChunkOut(chunksPtr[ci]);
            }
        }
        else if (totalWorkItems > 0u)
        {
            static PacketBuildChunkOut sSinglePacketChunk;
            sSinglePacketChunk.clear();
            if (totalProxyWork > 0u)
            {
                buildProxyMatPacketRange(0u, totalProxyWork, sSinglePacketChunk);
            }
            if (totalJobs > 0u)
            {
                sSinglePacketChunk.dxrInstances.reserve(std::min<std::size_t>(kMaxDxrMetaInstances, totalJobs));
                buildPacketJobRange(0u, totalJobs, sSinglePacketChunk);
            }
            mergePacketChunkOut(sSinglePacketChunk);
        }

        indirectDoubleSidedStaticOis.clear();
        indirectDoubleSidedStaticMaskOis.clear();
        if (ng.opaqueBackCullActive && indirectWantThisFrame && stagedCullBoundsPtr && sortedOpaquePtr)
        {
            for (std::size_t oi = 0u; oi < totalPrepassDraws; ++oi)
            {
                const auto& entry = sortedOpaquePtr[oi];
                if (entry.arenaMode == 1u &&
                    entry.di < activeDrawsTotalCount &&
                    drawsDataPtr[entry.di].opaqueDoubleSidedOrMirrored)
                {
                    if (entry.pipelineKind == 0u && prepassDrawModePtr && prepassDrawModePtr[oi] == 1u)
                    {
                        stagedCullBoundsPtr[oi].cullFlags |= firedodo_d3d12_gpu_scene::kCullFlagSkipMainIndirect;
                        indirectDoubleSidedStaticOis.push_back(static_cast<U32>(oi));
                    }
                    else if (entry.pipelineKind == 1u && prepassDrawModePtr && prepassDrawModePtr[oi] == 2u)
                    {
                        stagedCullBoundsPtr[oi].cullFlags |= firedodo_d3d12_gpu_scene::kCullFlagSkipMainIndirect;
                        indirectDoubleSidedStaticMaskOis.push_back(static_cast<U32>(oi));
                    }
                }
            }
        }

        U32 maxDrawsPerBucket = 1u;
        for (U32 c : srcPrepassBucketCounts) maxDrawsPerBucket = std::max(maxDrawsPerBucket, c);
        for (U32 c : srcLitBucketCounts) maxDrawsPerBucket = std::max(maxDrawsPerBucket, c);

        const U32 pktCount32 = nextPktIdx;
        const U32 cullCount32 = static_cast<U32>(sStagedCullBounds.size());
        const U32 dxrMetaCount32 = static_cast<U32>(sStagedDxrInstanceMeta.size());
        const bool needIndirectBufs =
            (indirectWantThisFrame && totalPrepassDraws > 0u) || (gpuCsmIndirectWant && cullCount32 > 0u);

        bool persistentBufsReadyThisFrame = false;
        U32 effectiveCullCount32 = cullCount32;
        U32 orderedMainCount = 0u;
        static thread_local std::vector<U32> sOrderedPersistentMainSlots;
        sOrderedPersistentMainSlots.clear();
        if (usePersistentGpuScenePath)
        {
            if (!ng.gpuSceneDrawPacketsDefault || !ng.gpuSceneCullBoundsDefault || !ng.gpuSceneLodTableDefault)
            {
                ng.persistentSceneAllocator.resetAll();
            }
            ng.persistentSceneAllocator.beginFrame();

            static std::vector<U8> sJobIsStaticFlag;
            sJobIsStaticFlag.assign(totalJobs, 0u);
            static thread_local std::vector<U32> sJobDstSlot;
            sJobDstSlot.assign(totalJobs, 0xFFFFFFFFu);
            sDrawToStagedPacketIdx = sDrawToPacketIdx;
            // Shadow-only packets (effKind 3=opaque, 4=masked) hardcode albedo=2u or omit PBR/normal/ORM/emissive.
            // Never let DXR reflections/GI read them via sDrawToStagedPacketIdx.
            for (std::size_t ji = 0u; ji < totalJobs; ++ji)
            {
                const U8 scKind = static_cast<U8>(jobsPtr[ji].kind & 0x7Fu);
                if (scKind == 3u || scKind == 4u)
                {
                    const U32 shDi = jobsPtr[ji].di;
                    if (shDi < sDrawToStagedPacketIdx.size())
                    {
                        sDrawToStagedPacketIdx[shDi] = 0xFFFFFFFFu;
                    }
                }
            }

            auto buildSceneRecordFromJob = [&](
                std::size_t ji,
                firedodo_d3d12_gpu_scene::FiredodoGpuScenePacketData& outPkt,
                firedodo_d3d12_gpu_scene::FiredodoGpuSceneBoundsData& outBnd,
                firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry& outLod,
                std::uint64_t& outKey64) noexcept -> bool
            {
                const PacketBuildJob& job = jobsPtr[ji];
                std::memcpy(&outPkt, &sStagedDrawPackets[job.pktIdx], sizeof(outPkt));
                const U8 scKind = static_cast<U8>(job.kind & 0x7Fu);
                if (scKind == 6u)
                {
                    outBnd = firedodo_d3d12_gpu_scene::FiredodoGpuSceneBoundsData{};
                    outBnd.cullFlags = firedodo_d3d12_gpu_scene::kCullFlagSkipMainIndirect;
                    outLod = firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry{};
                    return false;
                }
                if (scKind == 0u && job.oiOrHint < cullCount32)
                {
                    std::memcpy(&outBnd, &sStagedCullBounds[job.oiOrHint], sizeof(outBnd));
                }
                else if (job.csmBoundsIdx != 0xFFFFFFFFu && job.csmBoundsIdx < cullCount32)
                {
                    std::memcpy(&outBnd, &sStagedCullBounds[job.csmBoundsIdx], sizeof(outBnd));
                    outBnd.cullFlags |= firedodo_d3d12_gpu_scene::kCullFlagSkipMainIndirect;
                }
                else
                {
                    outBnd = firedodo_d3d12_gpu_scene::FiredodoGpuSceneBoundsData{};
                    outBnd.indexCount = drawsDataPtr[job.di].indexCount;
                    outBnd.firstIndex = drawsDataPtr[job.di].firstIndex;
                    outBnd.baseVertex = drawsDataPtr[job.di].baseVertex;
                    outBnd.cullFlags = firedodo_d3d12_gpu_scene::kCullFlagSkipMainIndirect;
                }
                const auto& srcDraw = drawsDataPtr[job.di];
                const bool drawEligibleForStaticSlot =
                    srcDraw.useStaticArena &&
                    !srcDraw.hideInMainCameraView &&
                    !srcDraw.isTerrain &&
                    !srcDraw.isWater &&
                    !srcDraw.isParticle &&
                    !srcDraw.isHudAttachment &&
                    !srcDraw.isDynamicShadowCaster &&
                    (srcDraw.materialFlags & (128u | kFiredodoGpuSkinnedArenaFlag)) == 0u;
                if (persistentMetaAligned && drawEligibleForStaticSlot)
                {
                    const auto& pm = persistentMetaPtr[job.di];
                    if (pm.isStaticPersistable && pm.persistentKey64 != 0u)
                    {
                        outLod = pm.lodEntry;
                        if (srcDraw.pipelineKind == 0u && srcDraw.shadowIndexCount >= 3u &&
                            (outLod.sceneFlags & firedodo_d3d12_gpu_scene::kSceneLodFlagMultiLodActive) == 0u)
                        {
                            outLod.lodFirstIndex[0] = srcDraw.shadowFirstIndex;
                            outLod.lodIndexCount[0] = srcDraw.shadowIndexCount;
                            outLod.sceneFlags |= firedodo_d3d12_gpu_scene::kSceneLodFlagDedicatedShadowIb;
                        }
                        outKey64 = pm.persistentKey64;
                        return true;
                    }
                }
                outLod = firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry{};
                if (srcDraw.pipelineKind == 0u && srcDraw.shadowIndexCount >= 3u)
                {
                    outLod.lodFirstIndex[0] = srcDraw.shadowFirstIndex;
                    outLod.lodIndexCount[0] = srcDraw.shadowIndexCount;
                    outLod.sceneFlags |= firedodo_d3d12_gpu_scene::kSceneLodFlagDedicatedShadowIb;
                }
                outKey64 = 0u;
                return false;
            };

            firedodo_d3d12_gpu_scene::FiredodoGpuScenePacketData tmpPkt{};
            firedodo_d3d12_gpu_scene::FiredodoGpuSceneBoundsData tmpBnd{};
            firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry tmpLod{};
            std::uint64_t tmpKey64 = 0u;

            // Round 11: Stash dynamic records built in Pass 1 instead of calling
            // buildSceneRecordFromJob() a second time for every dynamic job in Pass 2.
            struct PendingDynSceneRecord
            {
                std::size_t ji = 0u;
                firedodo_d3d12_gpu_scene::FiredodoGpuScenePacketData pkt{};
                firedodo_d3d12_gpu_scene::FiredodoGpuSceneBoundsData bnd{};
                firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry lod{};
            };
            static thread_local std::vector<PendingDynSceneRecord> sPendingDynSceneRecords;
            sPendingDynSceneRecords.clear();

            for (std::size_t ji = 0u; ji < totalJobs; ++ji)
            {
                if (buildSceneRecordFromJob(ji, tmpPkt, tmpBnd, tmpLod, tmpKey64))
                {
                    sJobIsStaticFlag[ji] = 1u;
                    const U32 dstSlot = ng.persistentSceneAllocator.upsertStaticDraw(tmpKey64, tmpPkt, tmpBnd, tmpLod);
                    sJobDstSlot[ji] = dstSlot;
                    sDrawToPacketIdx[jobsPtr[ji].di] = dstSlot;
                }
                else
                {
                    sPendingDynSceneRecords.push_back(PendingDynSceneRecord{ji, tmpPkt, tmpBnd, tmpLod});
                }
            }
            ng.persistentSceneAllocator.endStaticAndTombstoneRemoved();
            for (const PendingDynSceneRecord& dynRec : sPendingDynSceneRecords)
            {
                const U32 dstSlot = ng.persistentSceneAllocator.appendDynamicDraw(
                    dynRec.pkt, dynRec.bnd, dynRec.lod);
                sJobDstSlot[dynRec.ji] = dstSlot;
                sDrawToPacketIdx[jobsPtr[dynRec.ji].di] = dstSlot;
            }

            const U32 totalActiveSlots = std::max<U32>(1u, ng.persistentSceneAllocator.totalActiveSlots());
            sOrderedPersistentMainSlots.reserve(totalPrepassDraws);
            for (std::size_t ji = 0u; ji < totalJobs; ++ji)
            {
                if (jobsPtr[ji].kind == 0u)
                {
                    const U32 dstSlot = sJobDstSlot[ji];
                    if (dstSlot < totalActiveSlots)
                    {
                        sOrderedPersistentMainSlots.push_back(dstSlot);
                    }
                }
            }
            orderedMainCount = static_cast<U32>(sOrderedPersistentMainSlots.size());
            const U32 dPktCnt = static_cast<U32>(ng.persistentSceneAllocator.dirtyPacketUpdates().size());
            const U32 dBndCnt = static_cast<U32>(ng.persistentSceneAllocator.dirtyBoundsUpdates().size());
            const U32 dLodCnt = static_cast<U32>(ng.persistentSceneAllocator.dirtyLodUpdates().size());
            persistentBufsReadyThisFrame = ensurePersistentGpuSceneBuffersLocked(
                st, ng, cmdList, slot, totalActiveSlots, dPktCnt, dBndCnt, dLodCnt, orderedMainCount);
            if (persistentBufsReadyThisFrame)
            {
                effectiveCullCount32 = totalActiveSlots;
            }
        }
        else if (!directWritePacketsToUpload)
        {
            sDrawToStagedPacketIdx = sDrawToPacketIdx;
            for (std::size_t ji = 0u; ji < totalJobs; ++ji)
            {
                const U8 scKind = static_cast<U8>(jobsPtr[ji].kind & 0x7Fu);
                if (scKind == 3u || scKind == 4u)
                {
                    const U32 shDi = jobsPtr[ji].di;
                    if (shDi < sDrawToStagedPacketIdx.size())
                    {
                        sDrawToStagedPacketIdx[shDi] = 0xFFFFFFFFu;
                    }
                }
            }
        }

        const U32 indirectMaxDrawsPerBucket =
            (pktSettings.renderSmoothLodTransitions && persistentBufsReadyThisFrame)
                ? std::min<U32>(maxDrawsPerBucket * 2u, 0x00400000u)
                : maxDrawsPerBucket;
        const bool bindlessBuffersReady = ensureDirectNativeBindlessAndIndirectBuffersLocked(
            st,
            slot,
            persistentBufsReadyThisFrame ? 1u : std::max<U32>(1u, pktCount32),
            effectiveCullCount32,
            indirectMaxDrawsPerBucket,
            dxrMetaCount32,
            needIndirectBufs || persistentBufsReadyThisFrame,
            persistentBufsReadyThisFrame ? ng.gpuSceneCullBoundsDefault : nullptr,
            cpuProbe);
        // Round 139 defense-in-depth: Never allow bindless execution if direct-written packets were
        // unexpectedly relocated or sStagedDrawPackets has fewer than pktCount32 live elements.
        const bool directWritePacketsStillValid =
            !directWritePacketsToUpload ||
            (ng.gpuDrawPacketUploadMapped[slot] != nullptr &&
             ng.gpuDrawPacketUploadMapped[slot] == directWrittenUploadMappedPtr);
        const bool stagedPacketsReadyForUpload =
            persistentBufsReadyThisFrame ||
            pktCount32 == 0u ||
            (directWritePacketsToUpload
                 ? directWritePacketsStillValid
                 : (sStagedDrawPackets.size() >= static_cast<std::size_t>(pktCount32)));
        if (!stagedPacketsReadyForUpload)
        {
            LL_WARNS("Firedodo")
                << "[D3D12PacketPrepGuard] directWriteInvalidated pktCount=" << pktCount32
                << " stagedSize=" << sStagedDrawPackets.size()
                << " directWrite=" << (directWritePacketsToUpload ? 1 : 0)
                << " mappedMatch=" << (directWritePacketsStillValid ? 1 : 0) << LL_ENDL;
        }
        if (bindlessBuffersReady &&
            stagedPacketsReadyForUpload &&
            ng.bindlessPassCbMapped[slot] &&
            ng.gpuDrawPacketUploadMapped[slot] &&
            ng.dxrInstanceMetaMapped[slot] &&
            (!(needIndirectBufs && !persistentBufsReadyThisFrame) || ng.gpuCullBoundsUploadMapped[slot]))
        {
            bindlessActiveThisFrame = true;
            persistentSceneActiveThisFrame = persistentBufsReadyThisFrame;
            persistentSceneDrawCount32 = persistentBufsReadyThisFrame ? effectiveCullCount32 : 0u;
            persistentOrderedMainDrawCount32 = persistentBufsReadyThisFrame ? orderedMainCount : 0u;
            indirectActiveThisFrame = indirectWantThisFrame;
            perf.indirectActiveThisFrame = indirectActiveThisFrame;
            prepassRanDraws = prepassTargetsReadyThisFrame && totalPrepassDraws > 0u;

            constexpr std::size_t kBindlessPassCbStrideBytes =
                (sizeof(FiredodoBindlessPassFrameCB) + 255u) & ~std::size_t{255u};
            auto* const passCbBaseBytes = static_cast<std::uint8_t*>(ng.bindlessPassCbMapped[slot]);

            FiredodoBindlessPassFrameCB passCb{};
            std::memcpy(passCb.unjitteredViewProj, rasterViewProj.data(), sizeof(passCb.unjitteredViewProj));
            std::memcpy(
                passCb.prevViewProjForCurrCamRel,
                rasterPrevViewProjForCurrCamRel.data(),
                sizeof(passCb.prevViewProjForCurrCamRel));
            std::memcpy(
                passCb.activeShadowViewProj,
                activeShadowViewProj.data(),
                sizeof(passCb.activeShadowViewProj));
            passCb.frameSunDirAndIntensity[0] = pktSunDir[0];
            passCb.frameSunDirAndIntensity[1] = pktSunDir[1];
            passCb.frameSunDirAndIntensity[2] = pktSunDir[2];
            passCb.frameSunDirAndIntensity[3] = 1.25f;
            passCb.frameCameraOriginAndTime[0] = pktCamOrigin[0];
            passCb.frameCameraOriginAndTime[1] = pktCamOrigin[1];
            passCb.frameCameraOriginAndTime[2] = pktCamOrigin[2];
            passCb.frameCameraOriginAndTime[3] = timeSec;
            passCb.viewportAndNearZ[0] = static_cast<float>(renderW);
            passCb.viewportAndNearZ[1] = static_cast<float>(renderH);
            passCb.viewportAndNearZ[2] = 0.05f;
            passCb.viewportAndNearZ[3] = 512.0f;
            passCb.globalSrvSlots[0] = 5u;
            passCb.globalSrvSlots[1] = kDirectNativeLocalProbeSrvSlot;
            passCb.globalSrvSlots[2] = kPbrBrdfLutSrvSlot;
            passCb.globalSrvSlots[3] =
                kPbrRoleUvSrvSlot | (kDirectNativeLocalProbeIrradianceSrvSlot << 16u);
            std::memcpy(passCbBaseBytes, &passCb, sizeof(passCb));

            // Slots [1..4]: per-cascade CSM shadow PassFrameCBs (activeShadowViewProj = st.csmViewProj[ci])
            for (std::size_t ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
            {
                FiredodoBindlessPassFrameCB shCb = passCb;
                std::memcpy(shCb.unjitteredViewProj, st.csmViewProj[ci].data(), sizeof(shCb.unjitteredViewProj));
                std::memcpy(shCb.activeShadowViewProj, st.csmViewProj[ci].data(), sizeof(shCb.activeShadowViewProj));
                shCb.viewportAndNearZ[0] = static_cast<float>(activeShadowDim);
                shCb.viewportAndNearZ[1] = static_cast<float>(activeShadowDim);
                std::memcpy(passCbBaseBytes + (1u + ci) * kBindlessPassCbStrideBytes, &shCb, sizeof(shCb));
            }

            // Slot [5]: Planar Hero Mirror PassFrameCB (jitter-aligned with rasterViewProj at DLSS scales)
            {
                FiredodoBindlessPassFrameCB mirCb = passCb;
                std::memcpy(mirCb.unjitteredViewProj, planarMirrorJitteredViewProj.data(), sizeof(mirCb.unjitteredViewProj));
                std::memcpy(mirCb.prevViewProjForCurrCamRel, planarMirrorJitteredViewProj.data(), sizeof(mirCb.prevViewProjForCurrCamRel));
                mirCb.viewportAndNearZ[0] = static_cast<float>(std::max<U32>(1u, ng.planarMirrorWidth));
                mirCb.viewportAndNearZ[1] = static_cast<float>(std::max<U32>(1u, ng.planarMirrorHeight));
                std::memcpy(passCbBaseBytes + 5u * kBindlessPassCbStrideBytes, &mirCb, sizeof(mirCb));
            }

            // Slots [6..7]: Bindless Sky PassFrameCBs (uUnjitteredViewProj holds InvViewProj for NDC -> world ray!)
            {
                FiredodoBindlessPassFrameCB skyCb = passCb;
                std::memcpy(skyCb.unjitteredViewProj, rasterInvViewProj.data(), sizeof(skyCb.unjitteredViewProj));
                std::memcpy(passCbBaseBytes + 6u * kBindlessPassCbStrideBytes, &skyCb, sizeof(skyCb));

                FiredodoBindlessPassFrameCB mirSkyCb = passCb;
                std::array<float, 16> mirInvVp = rasterInvViewProj;
                if (planarMirrorTargetsReadyThisFrame)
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
                        mirInvVp = multiplyMatrix4x4RowMajor(reflRotOnly, rasterInvViewProj);
                    }
                    else
                    {
                        (void)invertMatrix4x4RowMajor(planarMirrorJitteredViewProj, mirInvVp);
                    }
                }
                std::memcpy(mirSkyCb.unjitteredViewProj, mirInvVp.data(), sizeof(mirSkyCb.unjitteredViewProj));
                mirSkyCb.viewportAndNearZ[0] = static_cast<float>(std::max<U32>(1u, ng.planarMirrorWidth));
                mirSkyCb.viewportAndNearZ[1] = static_cast<float>(std::max<U32>(1u, ng.planarMirrorHeight));
                std::memcpy(passCbBaseBytes + 7u * kBindlessPassCbStrideBytes, &mirSkyCb, sizeof(mirSkyCb));
            }

            // Slots [8..9]: Projector shadow PassFrameCBs
            for (U32 pi = 0u; pi < kDirectNativeProjectorShadowSlotCount; ++pi)
            {
                FiredodoBindlessPassFrameCB projCb = passCb;
                std::memcpy(
                    projCb.unjitteredViewProj,
                    pktProjectorViewProjs[pi].data(),
                    sizeof(projCb.unjitteredViewProj));
                std::memcpy(
                    projCb.activeShadowViewProj,
                    pktProjectorViewProjs[pi].data(),
                    sizeof(projCb.activeShadowViewProj));
                projCb.viewportAndNearZ[0] = static_cast<float>(kDirectNativeProjectorShadowMapDim);
                projCb.viewportAndNearZ[1] = static_cast<float>(kDirectNativeProjectorShadowMapDim);
                std::memcpy(
                    passCbBaseBytes + static_cast<std::size_t>(8u + pi) * kBindlessPassCbStrideBytes,
                    &projCb,
                    sizeof(projCb));
            }

            std::memcpy(
                ng.dxrInstanceMetaMapped[slot],
                sStagedDxrInstanceMeta.data(),
                static_cast<std::size_t>(dxrMetaCount32) * sizeof(FiredodoGpuInstanceMetaV1));
            preparedDxrInstanceCount = dxrMetaCount32;

            constexpr D3D12_RESOURCE_STATES kReadBoth =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            if (persistentSceneActiveThisFrame)
            {
                const auto& dirtyPkts = ng.persistentSceneAllocator.dirtyPacketUpdates();
                const auto& dirtyBnds = ng.persistentSceneAllocator.dirtyBoundsUpdates();
                const auto& dirtyLods = ng.persistentSceneAllocator.dirtyLodUpdates();
                const U32 dPktCnt = static_cast<U32>(dirtyPkts.size());
                const U32 dBndCnt = static_cast<U32>(dirtyBnds.size());
                const U32 dLodCnt = static_cast<U32>(dirtyLods.size());
                const bool hasAnyDirty = (dPktCnt > 0u || dBndCnt > 0u || dLodCnt > 0u);

                if (dPktCnt > 0u && ng.gpuSceneDirtyPktMapped[slot])
                {
                    std::memcpy(
                        ng.gpuSceneDirtyPktMapped[slot],
                        dirtyPkts.data(),
                        static_cast<std::size_t>(dPktCnt) * sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuDirtyPacketUpdate));
                }
                if (dBndCnt > 0u && ng.gpuSceneDirtyBoundsMapped[slot])
                {
                    std::memcpy(
                        ng.gpuSceneDirtyBoundsMapped[slot],
                        dirtyBnds.data(),
                        static_cast<std::size_t>(dBndCnt) * sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuDirtyBoundsUpdate));
                }
                if (dLodCnt > 0u && ng.gpuSceneDirtyLodMapped[slot])
                {
                    std::memcpy(
                        ng.gpuSceneDirtyLodMapped[slot],
                        dirtyLods.data(),
                        static_cast<std::size_t>(dLodCnt) * sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuDirtyLodUpdate));
                }

                U64 orderedBytes = 0u;
                if (persistentOrderedMainDrawCount32 > 0u && ng.gpuSceneOrderedSlotsMapped[slot])
                {
                    orderedBytes = static_cast<U64>(persistentOrderedMainDrawCount32) * sizeof(U32);
                    std::memcpy(
                        ng.gpuSceneOrderedSlotsMapped[slot],
                        sOrderedPersistentMainSlots.data(),
                        static_cast<std::size_t>(orderedBytes));
                }

                const U64 dirtyBytesTotal = ng.persistentSceneAllocator.dirtyUploadBytesTotal();
                perf.dynamicBytesUploaded += dirtyBytesTotal + orderedBytes;
                ng.lastPersistentDirtyPackets = dPktCnt;
                ng.lastPersistentDirtyBounds = dBndCnt;
                ng.lastPersistentDirtyLods = dLodCnt;
                ng.lastPersistentDirtyBytes = dirtyBytesTotal;

                const bool canAsyncStage1Cull =
                    !hasAnyDirty &&
                    asyncComputeEnabledThisFrame &&
                    indirectActiveThisFrame &&
                    totalPrepassDraws > 0u &&
                    persistentSceneDrawCount32 > 0u &&
                    persistentOrderedMainDrawCount32 > 0u &&
                    ng.gpuSceneOrderedSlotsUpload[slot] != nullptr &&
                    (!hasValidPrevHiZForStage1 || ng.directPresentHiZPyramidD3D12 != nullptr) &&
                    !ng.gpuSceneCullBoundsInSrvState &&
                    !ng.gpuSceneLodTableInSrvState &&
                    !ng.indirectVisFlagsInSrvState[0] &&
                    !ng.indirectGroupCountsInSrvState &&
                    !ng.indirectGroupOffsetsInSrvState &&
                    !ng.indirectBucketCountsInArgState &&
                    !ng.indirectArgsInArgState &&
                    st.directPresentSrvHeap != nullptr &&
                    st.directPresentSrvDescriptorSize != 0u &&
                    ng.indirectCullRootSig != nullptr &&
                    ng.indirectClassifyStage1Pso != nullptr &&
                    ng.indirectBucketPrefixScanPso != nullptr &&
                    ng.indirectEmitOrderedPso != nullptr &&
                    beginDirectNativeSceneComputePreGfxListLocked(st, slot);

                if (hasAnyDirty)
                {
                    D3D12_RESOURCE_BARRIER toUav[3] = {};
                    toUav[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toUav[0].Transition.pResource = ng.gpuSceneDrawPacketsDefault;
                    toUav[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toUav[0].Transition.StateBefore = ng.gpuSceneDrawPacketsInSrvState
                        ? kReadBoth
                        : D3D12_RESOURCE_STATE_COMMON;
                    toUav[0].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

                    toUav[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toUav[1].Transition.pResource = ng.gpuSceneCullBoundsDefault;
                    toUav[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toUav[1].Transition.StateBefore = ng.gpuSceneCullBoundsInSrvState
                        ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                        : D3D12_RESOURCE_STATE_COMMON;
                    toUav[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

                    toUav[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toUav[2].Transition.pResource = ng.gpuSceneLodTableDefault;
                    toUav[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toUav[2].Transition.StateBefore = ng.gpuSceneLodTableInSrvState
                        ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                        : D3D12_RESOURCE_STATE_COMMON;
                    toUav[2].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

                    cmdList->ResourceBarrier(3u, toUav);
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += 3u;

                    D3D12ScopedPixEvent pixScatter(cmdList, L"Pass_ScatterPersistentGpuSceneUpdates");
                    const firedodo_d3d12_gpu_scene::FiredodoScatterSceneConstants scConsts{
                        dPktCnt, dBndCnt, dLodCnt, 0u};
                    cmdList->SetComputeRootSignature(ng.scatterSceneRootSig);
                    cmdList->SetPipelineState(ng.scatterScenePso);
                    ++perf.psoSwitchCount;
                    cmdList->SetComputeRoot32BitConstants(0u, 4u, &scConsts, 0u);
                    cmdList->SetComputeRootShaderResourceView(1u, ng.gpuSceneDirtyPktUpload[slot]->GetGPUVirtualAddress());
                    cmdList->SetComputeRootShaderResourceView(2u, ng.gpuSceneDirtyBoundsUpload[slot]->GetGPUVirtualAddress());
                    cmdList->SetComputeRootShaderResourceView(3u, ng.gpuSceneDirtyLodUpload[slot]->GetGPUVirtualAddress());
                    cmdList->SetComputeRootUnorderedAccessView(4u, ng.gpuSceneDrawPacketsDefault->GetGPUVirtualAddress());
                    cmdList->SetComputeRootUnorderedAccessView(5u, ng.gpuSceneCullBoundsDefault->GetGPUVirtualAddress());
                    cmdList->SetComputeRootUnorderedAccessView(6u, ng.gpuSceneLodTableDefault->GetGPUVirtualAddress());

                    const U32 maxDirty = std::max(dPktCnt, std::max(dBndCnt, dLodCnt));
                    cmdList->Dispatch((maxDirty + 63u) / 64u, 1u, 1u);

                    D3D12_RESOURCE_BARRIER postScatter[3] = {};
                    postScatter[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    postScatter[0].Transition.pResource = ng.gpuSceneDrawPacketsDefault;
                    postScatter[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    postScatter[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    postScatter[0].Transition.StateAfter = kReadBoth;

                    postScatter[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    postScatter[1].Transition.pResource = ng.gpuSceneCullBoundsDefault;
                    postScatter[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    postScatter[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    postScatter[1].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

                    postScatter[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    postScatter[2].Transition.pResource = ng.gpuSceneLodTableDefault;
                    postScatter[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    postScatter[2].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    postScatter[2].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

                    cmdList->ResourceBarrier(3u, postScatter);
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += 3u;
                }
                else
                {
                    D3D12_RESOURCE_BARRIER srvBars[3] = {};
                    UINT nSrvBars = 0u;
                    if (!ng.gpuSceneDrawPacketsInSrvState)
                    {
                        srvBars[nSrvBars].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        srvBars[nSrvBars].Transition.pResource = ng.gpuSceneDrawPacketsDefault;
                        srvBars[nSrvBars].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                        srvBars[nSrvBars].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                        srvBars[nSrvBars].Transition.StateAfter = kReadBoth;
                        ++nSrvBars;
                    }
                    if (!canAsyncStage1Cull && !ng.gpuSceneCullBoundsInSrvState)
                    {
                        srvBars[nSrvBars].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        srvBars[nSrvBars].Transition.pResource = ng.gpuSceneCullBoundsDefault;
                        srvBars[nSrvBars].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                        srvBars[nSrvBars].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                        srvBars[nSrvBars].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                        ++nSrvBars;
                    }
                    if (!canAsyncStage1Cull && !ng.gpuSceneLodTableInSrvState)
                    {
                        srvBars[nSrvBars].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        srvBars[nSrvBars].Transition.pResource = ng.gpuSceneLodTableDefault;
                        srvBars[nSrvBars].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                        srvBars[nSrvBars].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                        srvBars[nSrvBars].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                        ++nSrvBars;
                    }
                    if (nSrvBars > 0u)
                    {
                        cmdList->ResourceBarrier(nSrvBars, srvBars);
                        ++perf.resourceBarrierCalls;
                        perf.resourceTransitionsCount += nSrvBars;
                    }
                }

                recordedGpuSceneUpdatesThisFrame = true;

                if (canAsyncStage1Cull)
                {
                    ID3D12GraphicsCommandList* const scList = ng.sceneComputeCmdList;
                    D3D12ScopedPixEvent pixAsyncS1(scList, L"Pass_AsyncPreGfx_Stage1CullClassify");
                    auto makeComputeBufTrans = [](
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

                    const D3D12_RESOURCE_BARRIER s1AsyncEnter[7] = {
                        makeComputeBufTrans(
                            ng.gpuSceneCullBoundsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                        makeComputeBufTrans(
                            ng.gpuSceneLodTableDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                        makeComputeBufTrans(
                            ng.indirectVisFlagsDefault[0],
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectGroupCountsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectGroupOffsetsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectBucketCountsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectArgsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
                    scList->ResourceBarrier(7u, s1AsyncEnter);

                    struct AsyncStage1CullCbConsts44
                    {
                        float currVp[16];
                        float prevVpForCamRel[16];
                        U32 mip0W;
                        U32 mip0H;
                        U32 mipCount;
                        U32 drawCount;
                        U32 cullModeFlags;
                        float nearZ;
                        U32 maxDrawsPerBucket;
                        U32 bucketCountAndBase;
                        float cameraOriginWorld[3];
                        float lodFactor;
                    };
                    const U32 cullDrawCount32 = persistentOrderedMainDrawCount32;
                    const UINT numCullGroups = static_cast<UINT>((cullDrawCount32 + 63u) / 64u);
                    AsyncStage1CullCbConsts44 s1Cb{};
                    std::memcpy(s1Cb.currVp, rasterViewProj.data(), sizeof(s1Cb.currVp));
                    std::memcpy(s1Cb.prevVpForCamRel, prevViewProjForCurrCamRel.data(), sizeof(s1Cb.prevVpForCamRel));
                    s1Cb.mip0W = renderW;
                    s1Cb.mip0H = renderH;
                    s1Cb.mipCount = ng.hiZMipCount;
                    s1Cb.drawCount = cullDrawCount32;
                    const U32 asyncStaticInstBit = firedodo_d3d12_static_instancing::staticInstancingEnabled()
                        ? firedodo_d3d12_static_instancing::kIndirectCullModeStaticInstancing
                        : 0u;
                    if (asyncStaticInstBit != 0u)
                    {
                        firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.gpuIndirectInstDispatches.fetch_add(1u, std::memory_order_relaxed);
                    }
                    const U32 asyncSmoothLodBit = pktSettings.renderSmoothLodTransitions
                        ? firedodo_d3d12_gpu_scene::kIndirectCullModeSmoothLodCrossfade
                        : 0u;
                    s1Cb.cullModeFlags =
                        (reverseMainDepthPrepass ? 1u : 0u) |
                        (hasValidPrevHiZForStage1 ? 2u : 0u) |
                        firedodo_d3d12_gpu_scene::kIndirectCullModeWorldSpaceAndLod |
                        firedodo_d3d12_gpu_scene::kIndirectCullModeOrderedSlotIndirection |
                        asyncStaticInstBit |
                        asyncSmoothLodBit;
                    s1Cb.nearZ = 0.05f;
                    s1Cb.maxDrawsPerBucket = ng.indirectArgsMaxDrawsPerBucket;
                    s1Cb.bucketCountAndBase = 6u | (0u << 16u);
                    s1Cb.cameraOriginWorld[0] = pktCamOrigin[0];
                    s1Cb.cameraOriginWorld[1] = pktCamOrigin[1];
                    s1Cb.cameraOriginWorld[2] = pktCamOrigin[2];
                    s1Cb.lodFactor = activeVolumeLodFactor;

                    scList->SetComputeRootSignature(ng.indirectCullRootSig);
                    scList->SetComputeRoot32BitConstants(0u, 44u, &s1Cb, 0u);
                    scList->SetComputeRootShaderResourceView(3u, ng.gpuSceneLodTableDefault->GetGPUVirtualAddress());
                    scList->SetComputeRootShaderResourceView(4u, ng.gpuSceneOrderedSlotsUpload[slot]->GetGPUVirtualAddress());

                    scList->SetPipelineState(ng.indirectClassifyStage1Pso);
                    scList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 0u));
                    scList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 4u));
                    scList->Dispatch(numCullGroups, 1u, 1u);

                    const D3D12_RESOURCE_BARRIER s1ClsToScan[2] = {
                        makeComputeBufTrans(
                            ng.indirectVisFlagsDefault[0],
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                        makeComputeBufTrans(
                            ng.indirectGroupCountsDefault,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
                    scList->ResourceBarrier(2u, s1ClsToScan);

                    scList->SetPipelineState(ng.indirectBucketPrefixScanPso);
                    scList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 8u));
                    scList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 12u));
                    scList->Dispatch(1u, 1u, 1u);

                    const D3D12_RESOURCE_BARRIER s1ScanToEmit = makeComputeBufTrans(
                        ng.indirectGroupOffsetsDefault,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    scList->ResourceBarrier(1u, &s1ScanToEmit);

                    scList->SetPipelineState(ng.indirectEmitOrderedPso);
                    scList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 16u));
                    scList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 20u));
                    scList->Dispatch(numCullGroups, 1u, 1u);

                    const D3D12_RESOURCE_BARRIER s1AsyncExit[7] = {
                        makeComputeBufTrans(
                            ng.gpuSceneCullBoundsDefault,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.gpuSceneLodTableDefault,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectVisFlagsDefault[0],
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectGroupCountsDefault,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectGroupOffsetsDefault,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectBucketCountsDefault,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectArgsDefault,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_COMMON)};
                    scList->ResourceBarrier(7u, s1AsyncExit);

                    perf.resourceBarrierCalls += 4u;
                    perf.resourceTransitionsCount += 17u;
                    perf.psoSwitchCount += 3u;
                    perf.rootDescTableCalls += 6u;
                    asyncStage1CullThisFrame = true;
                }
                gpuCsmIndirectActiveThisFrame =
                    bindlessActiveThisFrame && gpuCsmIndirectWant && shadowsToRecord &&
                    (persistentSceneDrawCount32 == 0u || recordedGpuSceneUpdatesThisFrame);
            }
            else if (pktCount32 > 0u)
            {
                const UINT64 pktCopyBytes =
                    static_cast<UINT64>(pktCount32) * sizeof(FiredodoGpuDrawPacket);
                constexpr UINT64 kParallelUploadMinBytes = 128ull * 1024ull;
                constexpr UINT64 kParallelUploadChunkBytes = 128ull * 1024ull;
                const bool packetsAlreadyDirectWritten =
                    directWritePacketsToUpload &&
                    ng.gpuDrawPacketUploadMapped[slot] != nullptr &&
                    ng.gpuDrawPacketUploadMapped[slot] == directWrittenUploadMappedPtr;
                if (!packetsAlreadyDirectWritten &&
                    sStagedDrawPackets.size() >= static_cast<std::size_t>(pktCount32))
                {
                    if (recordCacheOptEnabled() && pktCopyBytes >= (kParallelUploadMinBytes * 2ull))
                    {
                        auto* const dstPktBytes = static_cast<U8*>(ng.gpuDrawPacketUploadMapped[slot]);
                        const auto* const srcPktBytes = reinterpret_cast<const U8*>(sStagedDrawPackets.data());
                        const std::size_t numChunks = static_cast<std::size_t>(
                            (pktCopyBytes + kParallelUploadChunkBytes - 1ull) / kParallelUploadChunkBytes);
                        FiredodoD3D12MultiCorePool::instance().parallelFor(
                            numChunks, [&](std::size_t ci) noexcept {
                                const UINT64 off = static_cast<UINT64>(ci) * kParallelUploadChunkBytes;
                                const UINT64 len = std::min<UINT64>(kParallelUploadChunkBytes, pktCopyBytes - off);
                                std::memcpy(dstPktBytes + off, srcPktBytes + off, static_cast<std::size_t>(len));
                            }, cpuProbe);
                    }
                    else
                    {
                        std::memcpy(ng.gpuDrawPacketUploadMapped[slot], sStagedDrawPackets.data(), pktCopyBytes);
                    }
                }
                perf.dynamicBytesUploaded += pktCopyBytes;

                UINT64 cullCopyBytes = 0u;
                if (needIndirectBufs && cullCount32 > 0u)
                {
                    cullCopyBytes = static_cast<UINT64>(cullCount32) * sizeof(FiredodoGpuCullBounds);
                    if (recordCacheOptEnabled() && cullCopyBytes >= (kParallelUploadMinBytes * 2ull))
                    {
                        auto* const dstCullBytes = static_cast<U8*>(ng.gpuCullBoundsUploadMapped[slot]);
                        const auto* const srcCullBytes = reinterpret_cast<const U8*>(sStagedCullBounds.data());
                        const std::size_t numChunks = static_cast<std::size_t>(
                            (cullCopyBytes + kParallelUploadChunkBytes - 1ull) / kParallelUploadChunkBytes);
                        FiredodoD3D12MultiCorePool::instance().parallelFor(
                            numChunks, [&](std::size_t ci) noexcept {
                                const UINT64 off = static_cast<UINT64>(ci) * kParallelUploadChunkBytes;
                                const UINT64 len = std::min<UINT64>(kParallelUploadChunkBytes, cullCopyBytes - off);
                                std::memcpy(dstCullBytes + off, srcCullBytes + off, static_cast<std::size_t>(len));
                            }, cpuProbe);
                    }
                    else
                    {
                        std::memcpy(ng.gpuCullBoundsUploadMapped[slot], sStagedCullBounds.data(), cullCopyBytes);
                    }
                    perf.dynamicBytesUploaded += cullCopyBytes;
                }

                const bool canAsyncStage1Cull =
                    asyncComputeEnabledThisFrame &&
                    indirectActiveThisFrame &&
                    totalPrepassDraws > 0u &&
                    cullCopyBytes > 0u &&
                    (!hasValidPrevHiZForStage1 || ng.directPresentHiZPyramidD3D12 != nullptr) &&
                    !ng.gpuCullBoundsDefaultInSrvState &&
                    !ng.indirectVisFlagsInSrvState[0] &&
                    !ng.indirectGroupCountsInSrvState &&
                    !ng.indirectGroupOffsetsInSrvState &&
                    !ng.indirectBucketCountsInArgState &&
                    !ng.indirectArgsInArgState &&
                    st.directPresentSrvHeap != nullptr &&
                    st.directPresentSrvDescriptorSize != 0u &&
                    ng.indirectCullRootSig != nullptr &&
                    ng.indirectClassifyStage1Pso != nullptr &&
                    ng.indirectBucketPrefixScanPso != nullptr &&
                    ng.indirectEmitOrderedPso != nullptr &&
                    beginDirectNativeSceneComputePreGfxListLocked(st, slot);

                D3D12_RESOURCE_BARRIER preCopyBars[2] = {};
                UINT preCopyBarCount = 0u;
                preCopyBars[preCopyBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preCopyBars[preCopyBarCount].Transition.pResource = ng.gpuDrawPacketDefault;
                preCopyBars[preCopyBarCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preCopyBars[preCopyBarCount].Transition.StateBefore = ng.gpuDrawPacketDefaultInSrvState
                    ? kReadBoth
                    : D3D12_RESOURCE_STATE_COMMON;
                preCopyBars[preCopyBarCount].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                ++preCopyBarCount;

                if (cullCopyBytes > 0u && !canAsyncStage1Cull)
                {
                    preCopyBars[preCopyBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preCopyBars[preCopyBarCount].Transition.pResource = ng.gpuCullBoundsDefault;
                    preCopyBars[preCopyBarCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    preCopyBars[preCopyBarCount].Transition.StateBefore = ng.gpuCullBoundsDefaultInSrvState
                        ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                        : D3D12_RESOURCE_STATE_COMMON;
                    preCopyBars[preCopyBarCount].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                    ++preCopyBarCount;
                }

                cmdList->ResourceBarrier(preCopyBarCount, preCopyBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += preCopyBarCount;

                cmdList->CopyBufferRegion(
                    ng.gpuDrawPacketDefault, 0u, ng.gpuDrawPacketUpload[slot], 0u, pktCopyBytes);
                recordedGpuDrawPacketCopy = true;

                D3D12_RESOURCE_BARRIER postCopyBars[2] = {};
                UINT postCopyBarCount = 0u;
                postCopyBars[postCopyBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postCopyBars[postCopyBarCount].Transition.pResource = ng.gpuDrawPacketDefault;
                postCopyBars[postCopyBarCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                postCopyBars[postCopyBarCount].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                postCopyBars[postCopyBarCount].Transition.StateAfter = kReadBoth;
                ++postCopyBarCount;

                if (cullCopyBytes > 0u && !canAsyncStage1Cull)
                {
                    cmdList->CopyBufferRegion(
                        ng.gpuCullBoundsDefault, 0u, ng.gpuCullBoundsUpload[slot], 0u, cullCopyBytes);
                    recordedGpuCullBoundsCopy = true;

                    postCopyBars[postCopyBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    postCopyBars[postCopyBarCount].Transition.pResource = ng.gpuCullBoundsDefault;
                    postCopyBars[postCopyBarCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    postCopyBars[postCopyBarCount].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                    postCopyBars[postCopyBarCount].Transition.StateAfter =
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    ++postCopyBarCount;
                }

                cmdList->ResourceBarrier(postCopyBarCount, postCopyBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += postCopyBarCount;

                if (canAsyncStage1Cull)
                {
                    ID3D12GraphicsCommandList* const scList = ng.sceneComputeCmdList;
                    D3D12ScopedPixEvent pixAsyncS1(scList, L"Pass_AsyncPreGfx_Stage1CullClassify");
                    auto makeComputeBufTrans = [](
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

                    const D3D12_RESOURCE_BARRIER boundsToCopy = makeComputeBufTrans(
                        ng.gpuCullBoundsDefault,
                        D3D12_RESOURCE_STATE_COMMON,
                        D3D12_RESOURCE_STATE_COPY_DEST);
                    scList->ResourceBarrier(1u, &boundsToCopy);
                    scList->CopyBufferRegion(
                        ng.gpuCullBoundsDefault, 0u, ng.gpuCullBoundsUpload[slot], 0u, cullCopyBytes);

                    const D3D12_RESOURCE_BARRIER s1AsyncEnter[6] = {
                        makeComputeBufTrans(
                            ng.gpuCullBoundsDefault,
                            D3D12_RESOURCE_STATE_COPY_DEST,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                        makeComputeBufTrans(
                            ng.indirectVisFlagsDefault[0],
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectGroupCountsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectGroupOffsetsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectBucketCountsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                        makeComputeBufTrans(
                            ng.indirectArgsDefault,
                            D3D12_RESOURCE_STATE_COMMON,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
                    scList->ResourceBarrier(6u, s1AsyncEnter);

                    struct AsyncStage1CullCbConsts44
                    {
                        float currVp[16];
                        float prevVpForCamRel[16];
                        U32 mip0W;
                        U32 mip0H;
                        U32 mipCount;
                        U32 drawCount;
                        U32 cullModeFlags;
                        float nearZ;
                        U32 maxDrawsPerBucket;
                        U32 bucketCountAndBase;
                        float cameraOriginWorld[3];
                        float lodFactor;
                    };
                    const U32 cullDrawCount32 = static_cast<U32>(totalPrepassDraws);
                    const UINT numCullGroups = static_cast<UINT>((cullDrawCount32 + 63u) / 64u);
                    AsyncStage1CullCbConsts44 s1Cb{};
                    std::memcpy(s1Cb.currVp, rasterViewProj.data(), sizeof(s1Cb.currVp));
                    std::memcpy(s1Cb.prevVpForCamRel, prevViewProjForCurrCamRel.data(), sizeof(s1Cb.prevVpForCamRel));
                    s1Cb.mip0W = renderW;
                    s1Cb.mip0H = renderH;
                    s1Cb.mipCount = ng.hiZMipCount;
                    s1Cb.drawCount = cullDrawCount32;
                    const U32 asyncStaticInstBit2 = firedodo_d3d12_static_instancing::staticInstancingEnabled()
                        ? firedodo_d3d12_static_instancing::kIndirectCullModeStaticInstancing
                        : 0u;
                    if (asyncStaticInstBit2 != 0u)
                    {
                        firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.gpuIndirectInstDispatches.fetch_add(1u, std::memory_order_relaxed);
                    }
                    s1Cb.cullModeFlags =
                        (reverseMainDepthPrepass ? 1u : 0u) | (hasValidPrevHiZForStage1 ? 2u : 0u) | asyncStaticInstBit2;
                    s1Cb.nearZ = 0.05f;
                    s1Cb.maxDrawsPerBucket = ng.indirectArgsMaxDrawsPerBucket;
                    s1Cb.bucketCountAndBase = 6u | (0u << 16u);
                    s1Cb.cameraOriginWorld[0] = pktCamOrigin[0];
                    s1Cb.cameraOriginWorld[1] = pktCamOrigin[1];
                    s1Cb.cameraOriginWorld[2] = pktCamOrigin[2];
                    s1Cb.lodFactor = activeVolumeLodFactor;

                    scList->SetComputeRootSignature(ng.indirectCullRootSig);
                    scList->SetComputeRoot32BitConstants(0u, 44u, &s1Cb, 0u);
                    scList->SetComputeRootShaderResourceView(3u, ng.gpuCullBoundsDefault->GetGPUVirtualAddress());
                    scList->SetComputeRootShaderResourceView(4u, ng.gpuCullBoundsDefault->GetGPUVirtualAddress());

                    scList->SetPipelineState(ng.indirectClassifyStage1Pso);
                    scList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 0u));
                    scList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 4u));
                    scList->Dispatch(numCullGroups, 1u, 1u);

                    const D3D12_RESOURCE_BARRIER s1ClsToScan[2] = {
                        makeComputeBufTrans(
                            ng.indirectVisFlagsDefault[0],
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                        makeComputeBufTrans(
                            ng.indirectGroupCountsDefault,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
                    scList->ResourceBarrier(2u, s1ClsToScan);

                    scList->SetPipelineState(ng.indirectBucketPrefixScanPso);
                    scList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 8u));
                    scList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 12u));
                    scList->Dispatch(1u, 1u, 1u);

                    const D3D12_RESOURCE_BARRIER s1ScanToEmit = makeComputeBufTrans(
                        ng.indirectGroupOffsetsDefault,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    scList->ResourceBarrier(1u, &s1ScanToEmit);

                    scList->SetPipelineState(ng.indirectEmitOrderedPso);
                    scList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 16u));
                    scList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 20u));
                    scList->Dispatch(numCullGroups, 1u, 1u);

                    // Decay/exit strictly to COMMON on COMPUTE; DIRECT will transition into INDIRECT_ARGUMENT / SRV after fence wait.
                    const D3D12_RESOURCE_BARRIER s1AsyncExit[6] = {
                        makeComputeBufTrans(
                            ng.gpuCullBoundsDefault,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectVisFlagsDefault[0],
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectGroupCountsDefault,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectGroupOffsetsDefault,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectBucketCountsDefault,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_COMMON),
                        makeComputeBufTrans(
                            ng.indirectArgsDefault,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_COMMON)};
                    scList->ResourceBarrier(6u, s1AsyncExit);

                    perf.resourceBarrierCalls += 5u;
                    perf.resourceTransitionsCount += 16u;
                    perf.psoSwitchCount += 3u;
                    perf.rootDescTableCalls += 6u;
                    recordedGpuCullBoundsCopy = true;
                    asyncStage1CullThisFrame = true;
                }
            }
            gpuCsmIndirectActiveThisFrame =
                bindlessActiveThisFrame && gpuCsmIndirectWant && shadowsToRecord &&
                (persistentSceneActiveThisFrame
                     ? (persistentSceneDrawCount32 == 0u || recordedGpuSceneUpdatesThisFrame)
                     : (cullCount32 == 0u || recordedGpuCullBoundsCopy));
        }
        else
        {
            sDrawToPacketIdx.clear();
            sDrawToStagedPacketIdx.clear();
            sPrepassDrawMode.clear();
            bindlessPrepStats = WorkerSceneRecordStats{};
        }
    }

    if (ng.sceneComputeCmdListOpen && ng.sceneComputeQueue && ng.sceneComputeCmdList && ng.sceneComputeFence)
    {
        if (ng.sceneComputeTsQueryHeap && ng.sceneComputeTsReadback)
        {
            const U32 tsBase = slot * DirectNativeNextGenState::kSceneComputeTsSlotsPerFrame;
            ng.sceneComputeCmdList->EndQuery(
                ng.sceneComputeTsQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                tsBase + 1u);
            ng.sceneComputeCmdList->ResolveQueryData(
                ng.sceneComputeTsQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                tsBase + 0u,
                2u,
                ng.sceneComputeTsReadback,
                static_cast<UINT64>(tsBase + 0u) * sizeof(UINT64));
            ng.sceneComputeTsValidMask[slot] |= 1u;
        }
        const HRESULT hrPreGfxClose = ng.sceneComputeCmdList->Close();
        ng.sceneComputeCmdListOpen = false;
        if (FAILED(hrPreGfxClose))
        {
            (void)drainDirectNativeSceneComputeQueueLocked(st, "pregfx-compute-close-fail", true);
            return false;
        }
        if (st.directPresentFence &&
            st.directPresentFenceValue > 0u &&
            st.directPresentFence->GetCompletedValue() < st.directPresentFenceValue &&
            FAILED(ng.sceneComputeQueue->Wait(st.directPresentFence, st.directPresentFenceValue)))
        {
            (void)drainDirectNativeSceneComputeQueueLocked(st, "pregfx-compute-prevgfx-wait-fail", true);
            return false;
        }
        ID3D12CommandList* scLists[] = {ng.sceneComputeCmdList};
        ng.sceneComputeQueue->ExecuteCommandLists(1u, scLists);
        preGfxComputeSigVal = ++ng.sceneComputeFenceValue;
        ng.sceneComputeSlotFenceValues[slot] = preGfxComputeSigVal;
        if (FAILED(ng.sceneComputeQueue->Signal(ng.sceneComputeFence, preGfxComputeSigVal)))
        {
            (void)drainDirectNativeSceneComputeQueueLocked(st, "pregfx-compute-signal-fail", true);
            return false;
        }
        preGfxComputeSubmitted = true;
        if (earlyPreGfxComputeSubmittedPtr) *earlyPreGfxComputeSubmittedPtr = true;
        ++perf.executeCommandListsCount;

        // Emit post-compute DIRECT transitions on cmdList (executes after directPresentQueue->Wait(sceneComputeFence)).
        D3D12_RESOURCE_BARRIER postAsyncBars[12] = {};
        UINT postAsyncCount = 0u;
        auto pushPostAsync = [&](
            ID3D12Resource* res,
            D3D12_RESOURCE_STATES afterState) noexcept
        {
            if (!res || postAsyncCount >= 12u) return;
            postAsyncBars[postAsyncCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postAsyncBars[postAsyncCount].Transition.pResource = res;
            postAsyncBars[postAsyncCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            postAsyncBars[postAsyncCount].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
            postAsyncBars[postAsyncCount].Transition.StateAfter = afterState;
            ++postAsyncCount;
        };
        if (gpuSkinBatch.needsDirectPostComputeSkinBarriers)
        {
            constexpr D3D12_RESOURCE_STATES kSkinnedCurrReadyPost =
                D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER |
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            pushPostAsync(gpuSkinBatch.plannedSkinnedCurrVb, kSkinnedCurrReadyPost);
            pushPostAsync(gpuSkinBatch.plannedSkinnedPrevPos, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (asyncClusterThisFrame)
        {
            constexpr D3D12_RESOURCE_STATES kClusterSrvStatePost =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            pushPostAsync(ng.clusterGridDefault[slot], kClusterSrvStatePost);
            pushPostAsync(ng.clusterIndexDefault[slot], kClusterSrvStatePost);
            ng.clusterDataState[slot] = kClusterSrvStatePost;
        }
        if (asyncStage1CullThisFrame)
        {
            pushPostAsync(activeCullBoundsBuffer(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            if (persistentSceneActiveThisFrame && ng.gpuSceneLodTableDefault)
            {
                pushPostAsync(ng.gpuSceneLodTableDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            pushPostAsync(ng.indirectVisFlagsDefault[0], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            pushPostAsync(ng.indirectGroupCountsDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            pushPostAsync(ng.indirectGroupOffsetsDefault, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            pushPostAsync(ng.indirectBucketCountsDefault, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
            pushPostAsync(ng.indirectArgsDefault, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        }
        if (postAsyncCount > 0u)
        {
            cmdList->ResourceBarrier(postAsyncCount, postAsyncBars);
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += postAsyncCount;
        }
    }

    packetPreparationCpu.finish();
    preDrawSetupCpuStorage.emplace(cpuProbe, NativeSceneCpuPhase::PreDrawSetup);
    // Compute smooth post-skinned per-vertex MikkTSpace tangents for active normal-mapped & hair rigged draws
    // into plannedSkinnedPrevPos[v].w (preserving .xyz previous positions for DLSS motion vectors) so curved
    // and tapered PBR hair ribbons / avatar meshes shade seamlessly across quad diagonals without facet seams.
    if (bindlessActiveThisFrame &&
        !zeroGlStartupOrDisconnected &&
        gpuSkinBatch.activeSkinnedArena &&
        gpuSkinBatch.plannedSkinnedCurrVb != nullptr &&
        gpuSkinBatch.plannedSkinnedPrevPos != nullptr &&
        gpuSkinBatch.plannedRiggedIb != nullptr &&
        gpuSkinBatch.totalSkinnedOutVerts > 0u &&
        gpuSkinBatch.totalRiggedIndices >= 3u &&
        ng.skinnedTangentCsRootSig != nullptr &&
        ng.skinnedTangentClearCsPso != nullptr &&
        ng.skinnedTangentAccumCsPso != nullptr &&
        ng.skinnedTangentFinalizeCsPso != nullptr)
    {
        struct GpuTangentJob16
        {
            U32 baseVert;
            U32 count;
            U32 firstIndex;
            U32 subJobsPerRow;
        };
        struct TriRangeKey
        {
            U32 baseVert;
            U32 firstIndex;
            U32 indexCount;
            bool operator<(const TriRangeKey& o) const noexcept
            {
                if (baseVert != o.baseVert) return baseVert < o.baseVert;
                if (firstIndex != o.firstIndex) return firstIndex < o.firstIndex;
                return indexCount < o.indexCount;
            }
            bool operator==(const TriRangeKey& o) const noexcept
            {
                return baseVert == o.baseVert && firstIndex == o.firstIndex && indexCount == o.indexCount;
            }
        };
        struct VertInterval
        {
            U32 lo;
            U32 hi;
            bool operator<(const VertInterval& o) const noexcept
            {
                return (lo != o.lo) ? (lo < o.lo) : (hi < o.hi);
            }
        };
        static thread_local std::vector<VertInterval> sTanVertRanges;
        static thread_local std::vector<TriRangeKey> sTanTriRanges;
        static thread_local std::vector<GpuTangentJob16> sTanJobs;
        sTanVertRanges.clear();
        sTanTriRanges.clear();
        sTanJobs.clear();

        const U32 totalSkinnedVerts = gpuSkinBatch.totalSkinnedOutVerts;
        const U32 totalRigIndices = gpuSkinBatch.totalRiggedIndices;
        for (const auto& draw : activeDrawsRef)
        {
            if ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) == 0u) continue;
            if (draw.baseVertex < 0 || draw.indexCount < 3u || draw.dxrSliceVertexCount == 0u) continue;
            const bool needsSmoothTangent =
                ((draw.materialFlags & 1u) != 0u) ||
                (draw.normalTextureSlot != 0u) ||
                (draw.hairClass != firedodo_d3d12_hair_class::HairClass::None) ||
                draw.isFurShell ||
                draw.isProxyPerVertexMaterial;
            if (!needsSmoothTangent) continue;
            const U32 baseV = static_cast<U32>(draw.baseVertex);
            if (baseV >= totalSkinnedVerts || draw.firstIndex >= totalRigIndices) continue;
            const U32 vEnd = std::min<U32>(totalSkinnedVerts, baseV + draw.dxrSliceVertexCount);
            const U32 iCount = std::min<U32>(draw.indexCount, totalRigIndices - draw.firstIndex);
            if (vEnd <= baseV || iCount < 3u) continue;
            sTanVertRanges.push_back(VertInterval{baseV, vEnd});
            sTanTriRanges.push_back(TriRangeKey{baseV, draw.firstIndex, (iCount / 3u) * 3u});
        }

        if (!sTanVertRanges.empty() && !sTanTriRanges.empty())
        {
            std::sort(sTanVertRanges.begin(), sTanVertRanges.end());
            std::size_t mergedVertCount = 0u;
            for (const auto& iv : sTanVertRanges)
            {
                if (mergedVertCount > 0u && iv.lo <= sTanVertRanges[mergedVertCount - 1u].hi)
                {
                    sTanVertRanges[mergedVertCount - 1u].hi = std::max(sTanVertRanges[mergedVertCount - 1u].hi, iv.hi);
                }
                else
                {
                    sTanVertRanges[mergedVertCount++] = iv;
                }
            }
            sTanVertRanges.resize(mergedVertCount);

            std::sort(sTanTriRanges.begin(), sTanTriRanges.end());
            sTanTriRanges.erase(std::unique(sTanTriRanges.begin(), sTanTriRanges.end()), sTanTriRanges.end());

            constexpr U32 kTanSubJobsPerRow = 16384u;
            for (const auto& iv : sTanVertRanges)
            {
                const U32 span = iv.hi - iv.lo;
                for (U32 off = 0u; off < span; off += 256u)
                {
                    sTanJobs.push_back(GpuTangentJob16{
                        iv.lo + off,
                        std::min<U32>(span - off, 256u),
                        0u,
                        kTanSubJobsPerRow});
                }
            }
            const U32 vertSubJobCount = static_cast<U32>(sTanJobs.size());
            for (const auto& tr : sTanTriRanges)
            {
                const U32 triCount = tr.indexCount / 3u;
                for (U32 off = 0u; off < triCount; off += 256u)
                {
                    sTanJobs.push_back(GpuTangentJob16{
                        tr.baseVert,
                        std::min<U32>(triCount - off, 256u),
                        tr.firstIndex + off * 3u,
                        kTanSubJobsPerRow});
                }
            }
            const U32 triSubJobCount = static_cast<U32>(sTanJobs.size()) - vertSubJobCount;

            const U64 reqAccumBytes =
                ((std::max<U64>(65536ull, static_cast<U64>(totalSkinnedVerts)) * 16ull) + 65535ull) & ~65535ull;
            bool accumReady = (ng.skinnedTangentAccumDefault != nullptr && ng.skinnedTangentAccumCapBytes >= reqAccumBytes);
            if (!accumReady && st.directPresentDevice != nullptr)
            {
                const U64 allocBytes = std::max<U64>(reqAccumBytes, ng.skinnedTangentAccumCapBytes * 2ull);
                D3D12_HEAP_PROPERTIES hp = {};
                hp.Type = D3D12_HEAP_TYPE_DEFAULT;
                D3D12_RESOURCE_DESC rd = {};
                rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rd.Width = allocBytes;
                rd.Height = 1u;
                rd.DepthOrArraySize = 1u;
                rd.MipLevels = 1u;
                rd.SampleDesc.Count = 1u;
                rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                ID3D12Resource* freshAccum = nullptr;
                if (SUCCEEDED(st.directPresentDevice->CreateCommittedResource(
                        &hp,
                        D3D12_HEAP_FLAG_NONE,
                        &rd,
                        D3D12_RESOURCE_STATE_COMMON,
                        nullptr,
                        __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&freshAccum))) &&
                    freshAccum != nullptr)
                {
                    if (ng.skinnedTangentAccumDefault != nullptr)
                    {
                        if (!firedodoDeferReleaseD3D12ObjectOnNativeFence(
                                ng.skinnedTangentAccumDefault, ng.skinnedTangentAccumCapBytes))
                        {
                            ng.skinnedTangentAccumDefault->Release();
                        }
                    }
                    ng.skinnedTangentAccumDefault = freshAccum;
                    ng.skinnedTangentAccumCapBytes = allocBytes;
                    ng.skinnedTangentAccumInUav = false;
                    accumReady = true;
                }
            }

            const U32 jobsBytes = static_cast<U32>(sTanJobs.size() * sizeof(GpuTangentJob16));
            if (accumReady &&
                vertSubJobCount > 0u &&
                triSubJobCount > 0u &&
                jobsBytes > 0u &&
                ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    std::max<U32>(jobsBytes, 4096u),
                    ng.skinnedTangentJobsUpload[slot],
                    ng.skinnedTangentJobsCapBytes[slot],
                    &ng.skinnedTangentJobsMapped[slot]) &&
                ng.skinnedTangentJobsMapped[slot] != nullptr)
            {
                std::memcpy(ng.skinnedTangentJobsMapped[slot], sTanJobs.data(), jobsBytes);

                D3D12ScopedPixEvent pixTan(cmdList, L"Pass_GpuComputeRiggedSmoothTangents");
                D3D12_RESOURCE_BARRIER tanPre[3] = {};
                UINT tanPreCount = 0u;
                auto pushTanTrans = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES bef, D3D12_RESOURCE_STATES aft) {
                    tanPre[tanPreCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    tanPre[tanPreCount].Transition.pResource = r;
                    tanPre[tanPreCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    tanPre[tanPreCount].Transition.StateBefore = bef;
                    tanPre[tanPreCount].Transition.StateAfter = aft;
                    ++tanPreCount;
                };
                pushTanTrans(gpuSkinBatch.plannedRiggedIb, D3D12_RESOURCE_STATE_INDEX_BUFFER, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                pushTanTrans(gpuSkinBatch.plannedSkinnedPrevPos, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                if (!ng.skinnedTangentAccumInUav)
                {
                    pushTanTrans(ng.skinnedTangentAccumDefault, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    ng.skinnedTangentAccumInUav = true;
                }
                cmdList->ResourceBarrier(tanPreCount, tanPre);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += tanPreCount;

                cmdList->SetComputeRootSignature(ng.skinnedTangentCsRootSig);
                cmdList->SetComputeRootShaderResourceView(1u, ng.skinnedTangentJobsUpload[slot]->GetGPUVirtualAddress());
                cmdList->SetComputeRootShaderResourceView(2u, gpuSkinBatch.plannedSkinnedCurrVb->GetGPUVirtualAddress());
                cmdList->SetComputeRootShaderResourceView(3u, gpuSkinBatch.plannedRiggedIb->GetGPUVirtualAddress());
                cmdList->SetComputeRootUnorderedAccessView(4u, ng.skinnedTangentAccumDefault->GetGPUVirtualAddress());
                cmdList->SetComputeRootUnorderedAccessView(5u, gpuSkinBatch.plannedSkinnedPrevPos->GetGPUVirtualAddress());

                auto dispatchTanStage = [&](ID3D12PipelineState* pso, U32 count, U32 offset) noexcept {
                    const U32 cb[4] = {count, offset, totalSkinnedVerts, totalRigIndices};
                    cmdList->SetPipelineState(pso);
                    cmdList->SetComputeRoot32BitConstants(0u, 4u, cb, 0u);
                    const U32 groupsX = std::min<U32>(count, kTanSubJobsPerRow) * 4u;
                    const U32 groupsY = (count + kTanSubJobsPerRow - 1u) / kTanSubJobsPerRow;
                    cmdList->Dispatch(groupsX, groupsY, 1u);
                    ++perf.psoSwitchCount;
                };

                D3D12_RESOURCE_BARRIER accumUav = {};
                accumUav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                accumUav.UAV.pResource = ng.skinnedTangentAccumDefault;

                dispatchTanStage(ng.skinnedTangentClearCsPso, vertSubJobCount, 0u);
                cmdList->ResourceBarrier(1u, &accumUav);
                dispatchTanStage(ng.skinnedTangentAccumCsPso, triSubJobCount, vertSubJobCount);
                cmdList->ResourceBarrier(1u, &accumUav);
                dispatchTanStage(ng.skinnedTangentFinalizeCsPso, vertSubJobCount, 0u);
                perf.resourceBarrierCalls += 2u;

                D3D12_RESOURCE_BARRIER tanPost[2] = {};
                tanPost[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                tanPost[0].Transition.pResource = gpuSkinBatch.plannedRiggedIb;
                tanPost[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                tanPost[0].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                tanPost[0].Transition.StateAfter = D3D12_RESOURCE_STATE_INDEX_BUFFER;
                tanPost[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                tanPost[1].Transition.pResource = gpuSkinBatch.plannedSkinnedPrevPos;
                tanPost[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                tanPost[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                tanPost[1].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                cmdList->ResourceBarrier(2u, tanPost);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;
            }
        }
    }
    // Tier 2 (Fas 17 SL-Faithful): Execute 1-View 512x512 Camera-Perspective Avatar Impostor Atlas GPU Bakes
    // with Two-Pass Soft Alpha (Pass A opaque/masked depth-write + Pass B premultiplied soft-alpha hair/lashes)
    // on cmdList AFTER GPU skinning so SkinnedOutputArena has fresh vertices, BEFORE Prepass/Shadow/Lit!
    if (bindlessActiveThisFrame &&
        !zeroGlStartupOrDisconnected &&
        !pktImpostorJobs.empty() &&
        !pktImpostorDraws.empty() &&
        ng.impostorBakePso != nullptr &&
        ng.impostorBakeSoftAlphaPso != nullptr &&
        ng.impostorAtlasSrvsBound &&
        ng.impostorAlbedoAtlasD3D12 != nullptr &&
        ng.impostorNormalAtlasD3D12 != nullptr &&
        ng.impostorBakeScratchAlbedoD3D12 != nullptr &&
        ng.impostorBakeScratchNormalD3D12 != nullptr &&
        ng.impostorBakeDepthD3D12 != nullptr &&
        ng.impostorBakeRtvHeap != nullptr &&
        ng.impostorBakeDsvHeap != nullptr &&
        ng.impostorAtlasAllocatedSlices > 0u)
    {
        const std::size_t numBakeJobs = std::min<std::size_t>(
            pktImpostorJobs.size(), kFiredodoAvatarImpostorMaxBakesPerFrame);
        bool bakeDynReady = true;
        D3D12_VERTEX_BUFFER_VIEW bakeDynVbv = {};
        D3D12_INDEX_BUFFER_VIEW bakeDynIbv = {};
        if (!pktImpostorVerts.empty() && !pktImpostorIndices.empty())
        {
            const UINT64 bVbBytes64 =
                static_cast<UINT64>(pktImpostorVerts.size()) * sizeof(D3D12NativeSceneVertex);
            const UINT64 bIbBytes64 =
                static_cast<UINT64>(pktImpostorIndices.size()) * sizeof(U32);
            if (bVbBytes64 <= 0x3FFFFFFFull && bIbBytes64 <= 0x3FFFFFFFull &&
                ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    static_cast<U32>(bVbBytes64),
                    ng.impostorBakeDynVbUpload[slot],
                    ng.impostorBakeDynVbCapBytes[slot],
                    &ng.impostorBakeDynVbMapped[slot]) &&
                ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    static_cast<U32>(bIbBytes64),
                    ng.impostorBakeDynIbUpload[slot],
                    ng.impostorBakeDynIbCapBytes[slot],
                    &ng.impostorBakeDynIbMapped[slot]) &&
                ng.impostorBakeDynVbMapped[slot] &&
                ng.impostorBakeDynIbMapped[slot])
            {
                std::memcpy(ng.impostorBakeDynVbMapped[slot], pktImpostorVerts.data(), bVbBytes64);
                std::memcpy(ng.impostorBakeDynIbMapped[slot], pktImpostorIndices.data(), bIbBytes64);
                bakeDynVbv.BufferLocation = ng.impostorBakeDynVbUpload[slot]->GetGPUVirtualAddress();
                bakeDynVbv.SizeInBytes = static_cast<UINT>(bVbBytes64);
                bakeDynVbv.StrideInBytes = sizeof(D3D12NativeSceneVertex);
                bakeDynIbv.BufferLocation = ng.impostorBakeDynIbUpload[slot]->GetGPUVirtualAddress();
                bakeDynIbv.SizeInBytes = static_cast<UINT>(bIbBytes64);
                bakeDynIbv.Format = DXGI_FORMAT_R32_UINT;
                perf.dynamicBytesUploaded += bVbBytes64 + bIbBytes64;
            }
            else
            {
                bakeDynReady = false;
            }
        }
        else
        {
            bakeDynReady = false;
        }

        const std::size_t totalBakeDraws = pktImpostorDraws.size();
        const U32 reqBakePktBytes = static_cast<U32>(
            std::min<UINT64>(0x3FFFFFFFull, static_cast<UINT64>(totalBakeDraws) * sizeof(FiredodoGpuDrawPacket)));
        const U32 reqBakeCbBytes = static_cast<U32>(
            numBakeJobs *
            firedodo_d3d12_avatar_impostor::kImpostorHemisphereViewCount *
            sizeof(FiredodoBindlessPassFrameCB));

        if (reqBakePktBytes > 0u &&
            ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                reqBakePktBytes,
                ng.impostorBakePacketUpload[slot],
                ng.impostorBakePacketCapBytes[slot],
                &ng.impostorBakePacketMapped[slot]) &&
            ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                reqBakeCbBytes,
                ng.impostorBakePassCbUpload[slot],
                ng.impostorBakePassCbCapBytes[slot],
                &ng.impostorBakePassCbMapped[slot]) &&
            ng.impostorBakePacketMapped[slot] &&
            ng.impostorBakePassCbMapped[slot])
        {
            static std::vector<FiredodoGpuDrawPacket> sStagedBakePackets;
            static std::vector<U8> sBakeDrawValid;
            // Base color/alpha and emissive affect the outfit itself. Normal/ORM can
            // use vertex normals and authored material factors until their textures arrive.
            constexpr U8 kMissingColor = 1u;
            constexpr U8 kMissingSurfaceDetail = 2u;
            static std::vector<U8> sBakeDrawUnreadyTex;
            static std::vector<U8> sBakeDrawIsJelly;
            sStagedBakePackets.assign(totalBakeDraws, FiredodoGpuDrawPacket{});
            sBakeDrawValid.assign(totalBakeDraws, 0u);
            sBakeDrawUnreadyTex.assign(totalBakeDraws, 0u);
            sBakeDrawIsJelly.assign(totalBakeDraws, 0u);

            for (std::size_t ji = 0u; ji < numBakeJobs; ++ji)
            {
                const auto& jInfo = pktImpostorJobs[ji];
                if (jInfo.isUnlitJellyDoll == 0u || jInfo.bakeDrawCount == 0u) continue;
                const std::size_t jb = static_cast<std::size_t>(jInfo.firstBakeDraw);
                const std::size_t je = std::min<std::size_t>(totalBakeDraws, jb + jInfo.bakeDrawCount);
                for (std::size_t bdi = jb; bdi < je; ++bdi)
                {
                    sBakeDrawIsJelly[bdi] = 1u;
                }
            }

            for (std::size_t bdi = 0u; bdi < totalBakeDraws; ++bdi)
            {
                const auto& bd = pktImpostorDraws[bdi];
                if (bd.indexCount < 3u) continue;
                const bool isJellyBd = (sBakeDrawIsJelly[bdi] != 0u);
                const bool isGpuSkinnedBd = (bd.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                const int bdArena = isGpuSkinnedBd ? 2 : (bd.useStaticArena ? 1 : 0);
                if ((bdArena == 2 && !gpuSkinnedBuffersReady) ||
                    (bdArena == 1 && !staticBuffersReady) ||
                    (bdArena == 0 && !bakeDynReady))
                {
                    continue;
                }

                const U32 baseWi = firedodoWorldTexSrvSlotToPoolIdx(bd.textureSlot);
                bool primaryFullChReady = true;
                if (!isJellyBd &&
                    (bd.pipelineKind == 1u || bd.pipelineKind == 2u) &&
                    baseWi < kDirectNativeWorldTexSlotCount)
                {
                    if (!testWorldSlotBit(slotPacketValidBits, baseWi) ||
                        !checkWorldSlotFullChannelsLocal(baseWi, bindlessPrepStats))
                    {
                        primaryFullChReady = false;
                    }
                }

                const U32 boundSlot = isJellyBd
                    ? 2u
                    : resolveReadyWorldTexSlotLocal(bd.textureSlot, 2u, true, bindlessPrepStats);
                const U32 boundNorm = (!isJellyBd && bd.normalTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(bd.normalTextureSlot, 0u, false, bindlessPrepStats)
                    : 0u;
                const U32 boundOrm = (!isJellyBd && bd.ormTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(bd.ormTextureSlot, 0u, true, bindlessPrepStats)
                    : 0u;
                const U32 boundEm = (!isJellyBd && bd.emissiveTextureSlot != 0u)
                    ? resolveReadyWorldTexSlotLocal(bd.emissiveTextureSlot, 0u, true, bindlessPrepStats)
                    : 0u;

                if (!isJellyBd)
                {
                    const bool baseUnready =
                        (bd.textureSlot >= kDirectNativeWorldTexBaseSlot) &&
                        (!primaryFullChReady || boundSlot != bd.textureSlot);
                    const bool normUnready =
                        (bd.normalTextureSlot >= kDirectNativeWorldTexBaseSlot) && (boundNorm == 0u);
                    const bool ormUnready =
                        (bd.ormTextureSlot >= kDirectNativeWorldTexBaseSlot) && (boundOrm == 0u);
                    const bool emUnready =
                        (bd.emissiveTextureSlot >= kDirectNativeWorldTexBaseSlot) && (boundEm == 0u);
                    if (baseUnready || emUnready) sBakeDrawUnreadyTex[bdi] |= kMissingColor;
                    if (normUnready || ormUnready) sBakeDrawUnreadyTex[bdi] |= kMissingSurfaceDetail;
                    if ((bd.pipelineKind == 1u || bd.pipelineKind == 2u) && baseUnready)
                    {
                        continue;
                    }
                }

                U32 effFlags = bd.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                effFlags &= ~kPbrSingleSidedBlend;
                if (bd.pipelineKind != 1u) effFlags &= ~kPbrAuthoredMask;
                if (boundNorm == 0u) effFlags &= ~1u;
                if (boundOrm == 0u) effFlags &= ~(2u | 8u);
                if (boundEm == 0u) effFlags &= ~4u;
                if (bd.pipelineKind == 2u) effFlags |= 16u;
                if (pbrEmissiveRgb && bd.pbrEmissiveRgb[3] > 0.0f &&
                    (effFlags & (32u | 2048u)) == 32u && bd.pipelineKind <= 2u)
                {
                    effFlags |= kPbrEmissiveRgb;
                }

                FiredodoGpuDrawPacket pkt{};
                std::memcpy(pkt.worldRow0, &bd.worldMatrixCamRel[0], 4u * sizeof(float));
                std::memcpy(pkt.worldRow1, &bd.worldMatrixCamRel[4], 4u * sizeof(float));
                std::memcpy(pkt.worldRow2, &bd.worldMatrixCamRel[8], 4u * sizeof(float));
                std::memcpy(pkt.prevWorldRow0, &bd.worldMatrixCamRel[0], 4u * sizeof(float));
                std::memcpy(pkt.prevWorldRow1, &bd.worldMatrixCamRel[4], 4u * sizeof(float));
                std::memcpy(pkt.prevWorldRow2, &bd.worldMatrixCamRel[8], 4u * sizeof(float));
                std::memcpy(pkt.baseColorFactor, bd.baseColor.data(), 4u * sizeof(float));
                std::memcpy(pkt.materialParams, bd.materialParams.data(), 4u * sizeof(float));
                pkt.texCoordScaleBias[0] = bd.texCoordScaleBias[0];
                pkt.texCoordScaleBias[1] = bd.texCoordScaleBias[1];
                pkt.texCoordScaleBias[2] = (bd.pipelineKind == 0u)
                    ? 0.0f
                    : (bd.pipelineKind == 2u ? -1.0f : bd.texCoordScaleBias[2]);
                pkt.texCoordScaleBias[3] = static_cast<float>(effFlags);
                const bool useBakeLegacySpecRgb = ((effFlags & (32u | 2048u)) == 0u) &&
                    bd.pipelineKind <= 2u && bd.pbrEmissiveRgb[3] < -0.5f;
                if ((effFlags & kPbrEmissiveRgb) != 0u || useBakeLegacySpecRgb)
                {
                    std::memcpy(pkt.pbrEmissiveRgb, bd.pbrEmissiveRgb.data(), 4u * sizeof(float));
                }
                pkt.srvHeapIndices[0] = boundSlot;
                pkt.srvHeapIndices[1] = boundNorm;
                pkt.srvHeapIndices[2] = boundOrm;
                pkt.srvHeapIndices[3] = boundEm;
                pkt.metaPacked[0] = 0u;
                pkt.metaPacked[1] = effFlags;
                sStagedBakePackets[bdi] = pkt;
                sBakeDrawValid[bdi] = 1u;

                if (submittedWorldTextures && !isJellyBd)
                {
                    noteSubmittedWorldSlotLocal(bindlessPrepStats, boundSlot, D3D12WorldTextureUseSample::Other);
                    if ((effFlags & 1u) != 0u)
                    {
                        noteSubmittedWorldSlotLocal(bindlessPrepStats, boundNorm, D3D12WorldTextureUseSample::Normal);
                    }
                    if ((effFlags & 2u) != 0u || (effFlags & (4096u | 8u)) == 8u)
                    {
                        noteSubmittedWorldSlotLocal(bindlessPrepStats, boundOrm, D3D12WorldTextureUseSample::Other);
                    }
                }
            }

            std::memcpy(
                ng.impostorBakePacketMapped[slot],
                sStagedBakePackets.data(),
                totalBakeDraws * sizeof(FiredodoGpuDrawPacket));
            perf.dynamicBytesUploaded += totalBakeDraws * sizeof(FiredodoGpuDrawPacket);

            D3D12ScopedPixEvent pixImpBake(cmdList, L"Pass_AvatarImpostorAtlasBake");
            constexpr D3D12_RESOURCE_STATES kAtlasSrvBoth =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            U32 bakedAvatarsCount = 0u;
            U32 softAlphaDrawsBakedCount = 0u;
            auto runImpostorAtlasBakePass = [&](ID3D12GraphicsCommandList* bakeCl) {
            bakeCl->SetGraphicsRootSignature(ng.bindlessSceneRootSig);
            ID3D12PipelineState* curBakePso = ng.impostorBakePso;
            bakeCl->SetPipelineState(curBakePso);
            ++perf.psoSwitchCount;
            bakeCl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            if (st.directPresentFrameCbvUpload[slot])
            {
                bakeCl->SetGraphicsRootConstantBufferView(
                    1u, st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
            }
            bakeCl->SetGraphicsRootShaderResourceView(
                3u, ng.impostorBakePacketUpload[slot]->GetGPUVirtualAddress());
            bakeCl->SetGraphicsRootShaderResourceView(
                4u, ng.impostorBakePacketUpload[slot]->GetGPUVirtualAddress());

            auto* bakeCbMapped = static_cast<FiredodoBindlessPassFrameCB*>(ng.impostorBakePassCbMapped[slot]);
            const D3D12_GPU_VIRTUAL_ADDRESS bakeCbBaseVa =
                ng.impostorBakePassCbUpload[slot]->GetGPUVirtualAddress();
            const D3D12_CPU_DESCRIPTOR_HANDLE bakeDsv =
                ng.impostorBakeDsvHeap->GetCPUDescriptorHandleForHeapStart();
            const D3D12_CPU_DESCRIPTOR_HANDLE bakeRtvBase =
                ng.impostorBakeRtvHeap->GetCPUDescriptorHandleForHeapStart();

            static constexpr float kAlbBakeClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            static constexpr float kNrmBakeClear[4] = {0.5f, 0.5f, 0.0f, 0.0f};

            int curBakeArena = -1;

            auto bindBakeArenaForDraw = [&](const D3D12NativeMeshDrawItem& bd) noexcept {
                const bool isGpuSkinnedBd = (bd.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                const int wantBakeArena = isGpuSkinnedBd ? 2 : (bd.useStaticArena ? 1 : 0);
                if (curBakeArena != wantBakeArena)
                {
                    const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantBakeArena == 2)
                        ? &gpuSkinnedVbv
                        : (wantBakeArena == 1 ? &staticVbv : &bakeDynVbv);
                    const D3D12_INDEX_BUFFER_VIEW* ibv = (wantBakeArena == 2)
                        ? &gpuRiggedIbv
                        : (wantBakeArena == 1 ? &staticIbv : &bakeDynIbv);
                    bakeCl->IASetVertexBuffers(0u, 1u, vbv);
                    bakeCl->IASetIndexBuffer(ibv);
                    curBakeArena = wantBakeArena;
                }
            };

            for (std::size_t ji = 0u; ji < numBakeJobs; ++ji)
            {
                const auto& job = pktImpostorJobs[ji];
                if (job.atlasSlot >= kFiredodoAvatarImpostorMaxSlots || job.bakeDrawCount == 0u) continue;
                const U32 bakeEpoch = job.bakeEpoch != 0u ? job.bakeEpoch : 1u;
                if (packetNeedsPreviousTile(job.atlasSlot, bakeEpoch, pktImpostorBillboards)) continue;
                const std::size_t dBeg = static_cast<std::size_t>(job.firstBakeDraw);
                const std::size_t dEnd = std::min<std::size_t>(totalBakeDraws, dBeg + job.bakeDrawCount);
                if (dBeg >= dEnd) continue;

                const bool isJellyJob = (job.isUnlitJellyDoll != 0u);
                bool anyPassADraw = false;
                bool anyPassBDraw = false;
                bool jobIncompleteTex = (job.hasUnreadyTextures != 0u);
                bool jobMissingSurfaceDetail = false;
                bool jobIncompleteMesh = job.hasIncompleteBake != 0u || dEnd - dBeg != job.bakeDrawCount;
                for (std::size_t bdi = dBeg; bdi < dEnd; ++bdi)
                {
                    if (sBakeDrawUnreadyTex[bdi] & kMissingColor)
                    {
                        jobIncompleteTex = true;
                    }
                    if (sBakeDrawUnreadyTex[bdi] & kMissingSurfaceDetail) jobMissingSurfaceDetail = true;
                    if (sBakeDrawValid[bdi] == 0u)
                    {
                        if (!(sBakeDrawUnreadyTex[bdi] & kMissingColor)) jobIncompleteMesh = true;
                        continue;
                    }
                    if (pktImpostorDraws[bdi].pipelineKind == 2u && !isJellyJob)
                    {
                        anyPassBDraw = true;
                    }
                    else
                    {
                        anyPassADraw = true;
                    }
                }
                if (!anyPassADraw && !anyPassBDraw) continue;

                U32 sliceIdx = 0u, tilePxX = 0u, tilePxY = 0u;
                firedodoComputeAvatarImpostorStripOrigin(job.atlasSlot, sliceIdx, tilePxX, tilePxY);
                if (sliceIdx >= ng.impostorAtlasAllocatedSlices) continue;

                // Round 112 (Punkt 3C): Bake into the reusable 512x512 scratch RTVs + 512x512 D32 depth,
                // then CopyTextureRegion into (tilePxX, tilePxY, sliceIdx) of the growing atlas arrays.
                const D3D12_CPU_DESCRIPTOR_HANDLE albRtv = bakeRtvBase;
                D3D12_CPU_DESCRIPTOR_HANDLE nrmRtv = bakeRtvBase;
                nrmRtv.ptr += static_cast<SIZE_T>(ng.impostorBakeRtvStride);
                const D3D12_CPU_DESCRIPTOR_HANDLE bakeMrt[2] = {albRtv, nrmRtv};

                cmdList->ClearRenderTargetView(albRtv, kAlbBakeClear, 0u, nullptr);
                cmdList->ClearRenderTargetView(nrmRtv, kNrmBakeClear, 0u, nullptr);
                cmdList->ClearDepthStencilView(bakeDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
                cmdList->OMSetRenderTargets(2u, bakeMrt, FALSE, &bakeDsv);

                // Round 119 + Round 121 (BUG-01 + Alternativ B): Bake 13 hemisphere views into the
                // 2048x1024 scratch tile in a single pass while all attachments are already skinned &
                // resident: 8 eye-level 384x512 (0 deg), 4 elevated 256x340 (45 deg), and 1 pure
                // top-down zenith 344x344 (90 deg). Normals stay encoded in avatar-local space
                // (-baseYawRad) so live world lighting matches 3D avatars from every angle.
                const float safeBaseYaw = std::isfinite(job.baseYawRad) ? job.baseYawRad : 0.0f;
                const float cosBase = std::cos(safeBaseYaw);
                const float sinBase = std::sin(safeBaseYaw);
                const float halfW = std::max(0.15f, job.halfWidth);
                const float halfH = std::max(0.25f, job.halfHeight);
                const float bakeDistF = std::max(
                    firedodo_d3d12_avatar_impostor::kImpostorEightViewBakeDistMeters,
                    std::max(halfW, halfH) * 6.0f);
                const float halfDepth = std::max({halfW, halfH, 1.5f}) * 2.5f + 1.5f;
                const float zNear = std::max(0.25f, bakeDistF - halfDepth);
                const float zFar = std::max(zNear + 1.0f, bakeDistF + halfDepth);
                const float zA = zFar / (zFar - zNear);
                const float zB = -(zNear * zFar) / (zFar - zNear);

                // Bake draws store vertices relative to pktCamOrigin; center of avatar in that space:
                const double cCamX = static_cast<double>(job.boundsCenterWorld[0]) - static_cast<double>(pktCamOrigin[0]);
                const double cCamY = static_cast<double>(job.boundsCenterWorld[1]) - static_cast<double>(pktCamOrigin[1]);
                const double cCamZ = static_cast<double>(job.boundsCenterWorld[2]) - static_cast<double>(pktCamOrigin[2]);

                const U32 baseBakeFlags =
                    makeBindlessPassModeFlags(0u) |
                    (isJellyJob ? kFiredodoImpostorBakePassFlagUnlitJellyDoll : 0u);
                const U32 pushA[4] = {0u, srvFrameDescriptorBase, baseBakeFlags, activeSamplerBankBase};
                const U32 pushB[4] = {
                    0u,
                    srvFrameDescriptorBase,
                    baseBakeFlags | kFiredodoImpostorBakePassFlagSoftAlpha,
                    activeSamplerBankBase};

                constexpr U32 kViewCount = firedodo_d3d12_avatar_impostor::kImpostorHemisphereViewCount;
                for (U32 viewIdx = 0u; viewIdx < kViewCount; ++viewIdx)
                {
                    const auto cell =
                        firedodo_d3d12_avatar_impostor::computeImpostorHemisphereViewCell(viewIdx, safeBaseYaw);
                    float viewHalfW = halfW;
                    float viewHalfH = halfH;
                    firedodo_d3d12_avatar_impostor::computeImpostorViewHalfExtents(
                        viewIdx, halfW, halfH, viewHalfW, viewHalfH);
                    const float scaleX = bakeDistF / viewHalfW;
                    const float scaleY = bakeDistF / viewHalfH;
                    const float fx = cell.fwd[0];
                    const float fy = cell.fwd[1];
                    const float fz = cell.fwd[2];
                    const float rx = cell.right[0];
                    const float ry = cell.right[1];
                    const float rz = cell.right[2];
                    const float ux = cell.up[0];
                    const float uy = cell.up[1];
                    const float uz = cell.up[2];

                    const float eCamX = static_cast<float>(cCamX + static_cast<double>(cell.toEye[0]) * bakeDistF);
                    const float eCamY = static_cast<float>(cCamY + static_cast<double>(cell.toEye[1]) * bakeDistF);
                    const float eCamZ = static_cast<float>(cCamZ + static_cast<double>(cell.toEye[2]) * bakeDistF);
                    const float eDotR = eCamX * rx + eCamY * ry + eCamZ * rz;
                    const float eDotU = eCamX * ux + eCamY * uy + eCamZ * uz;
                    const float eDotF = eCamX * fx + eCamY * fy + eCamZ * fz;

                    FiredodoBindlessPassFrameCB bcb{};
                    bcb.unjitteredViewProj[0]  = rx * scaleX;
                    bcb.unjitteredViewProj[1]  = ry * scaleX;
                    bcb.unjitteredViewProj[2]  = rz * scaleX;
                    bcb.unjitteredViewProj[3]  = -eDotR * scaleX;
                    bcb.unjitteredViewProj[4]  = ux * scaleY;
                    bcb.unjitteredViewProj[5]  = uy * scaleY;
                    bcb.unjitteredViewProj[6]  = uz * scaleY;
                    bcb.unjitteredViewProj[7]  = -eDotU * scaleY;
                    bcb.unjitteredViewProj[8]  = fx * zA;
                    bcb.unjitteredViewProj[9]  = fy * zA;
                    bcb.unjitteredViewProj[10] = fz * zA;
                    bcb.unjitteredViewProj[11] = zB - eDotF * zA;
                    bcb.unjitteredViewProj[12] = fx;
                    bcb.unjitteredViewProj[13] = fy;
                    bcb.unjitteredViewProj[14] = fz;
                    bcb.unjitteredViewProj[15] = -eDotF;
                    bcb.frameCameraOriginAndTime[0] = cosBase;
                    bcb.frameCameraOriginAndTime[1] = sinBase;
                    bcb.frameCameraOriginAndTime[2] = pktCamOrigin[2];
                    bcb.frameCameraOriginAndTime[3] = timeSec;
                    bcb.viewportAndNearZ[0] = static_cast<float>(cell.width);
                    bcb.viewportAndNearZ[1] = static_cast<float>(cell.height);
                    bcb.viewportAndNearZ[2] = zNear;
                    bcb.viewportAndNearZ[3] = zFar;
                    const std::size_t cbSlot = ji * static_cast<std::size_t>(kViewCount) + viewIdx;
                    bakeCbMapped[cbSlot] = bcb;

                    const D3D12_VIEWPORT cellVp = {
                        static_cast<float>(cell.x),
                        static_cast<float>(cell.y),
                        static_cast<float>(cell.width),
                        static_cast<float>(cell.height),
                        0.0f,
                        1.0f};
                    const D3D12_RECT cellRect = {
                        static_cast<LONG>(cell.x),
                        static_cast<LONG>(cell.y),
                        static_cast<LONG>(cell.x + cell.width),
                        static_cast<LONG>(cell.y + cell.height)};
                    bakeCl->RSSetViewports(1u, &cellVp);
                    bakeCl->RSSetScissorRects(1u, &cellRect);
                    bakeCl->SetGraphicsRootConstantBufferView(
                        2u, bakeCbBaseVa + static_cast<UINT64>(cbSlot) * sizeof(FiredodoBindlessPassFrameCB));

                    // Pass A: Opaque + Alpha-Masked draws (Depth Write ON, Blend OFF)
                    if (anyPassADraw)
                    {
                        if (curBakePso != ng.impostorBakePso)
                        {
                            curBakePso = ng.impostorBakePso;
                            bakeCl->SetPipelineState(curBakePso);
                            ++perf.psoSwitchCount;
                        }
                        bakeCl->SetGraphicsRoot32BitConstants(0u, 4u, pushA, 0u);

                        for (std::size_t bdi = dBeg; bdi < dEnd; ++bdi)
                        {
                            if (sBakeDrawValid[bdi] == 0u) continue;
                            const auto& bd = pktImpostorDraws[bdi];
                            if (bd.pipelineKind == 2u && !isJellyJob) continue;
                            bindBakeArenaForDraw(bd);
                            const U32 pktIdx32 = static_cast<U32>(bdi);
                            bakeCl->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx32, 0u);
                            bakeCl->DrawIndexedInstanced(
                                bd.indexCount, 1u, bd.firstIndex, bd.baseVertex, 0u);
                            ++perf.drawIndexedCount;
                            ++st.drawIndexedCallsRecorded;
                        }
                    }

                    // Pass B: Soft-Alpha hair / eyelashes / lace / glass draws in incoming order
                    // (Depth Test LESS_EQUAL, Depth Write OFF, RT0 Premultiplied ONE + INV_SRC_ALPHA)
                    if (anyPassBDraw)
                    {
                        if (curBakePso != ng.impostorBakeSoftAlphaPso)
                        {
                            curBakePso = ng.impostorBakeSoftAlphaPso;
                            bakeCl->SetPipelineState(curBakePso);
                            ++perf.psoSwitchCount;
                        }
                        bakeCl->SetGraphicsRoot32BitConstants(0u, 4u, pushB, 0u);

                        for (std::size_t bdi = dBeg; bdi < dEnd; ++bdi)
                        {
                            if (sBakeDrawValid[bdi] == 0u) continue;
                            const auto& bd = pktImpostorDraws[bdi];
                            if (bd.pipelineKind != 2u) continue;
                            bindBakeArenaForDraw(bd);
                            const U32 pktIdx32 = static_cast<U32>(bdi);
                            bakeCl->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx32, 0u);
                            bakeCl->DrawIndexedInstanced(
                                bd.indexCount, 1u, bd.firstIndex, bd.baseVertex, 0u);
                            ++perf.drawIndexedCount;
                            ++st.drawIndexedCallsRecorded;
                            ++softAlphaDrawsBakedCount;
                        }
                    }
                }

                // Copy baked 512x512 scratch tile into the atlas Texture2DArray (in COPY_DEST state).
                D3D12_RESOURCE_BARRIER scratchToCopy[2] = {};
                scratchToCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                scratchToCopy[0].Transition.pResource = ng.impostorBakeScratchAlbedoD3D12;
                scratchToCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                scratchToCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                scratchToCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                scratchToCopy[1] = scratchToCopy[0];
                scratchToCopy[1].Transition.pResource = ng.impostorBakeScratchNormalD3D12;
                bakeCl->ResourceBarrier(2u, scratchToCopy);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;

                D3D12_TEXTURE_COPY_LOCATION srcAlb = {};
                srcAlb.pResource = ng.impostorBakeScratchAlbedoD3D12;
                srcAlb.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcAlb.SubresourceIndex = 0u;
                D3D12_TEXTURE_COPY_LOCATION dstAlb = {};
                dstAlb.pResource = ng.impostorAlbedoAtlasD3D12;
                dstAlb.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstAlb.SubresourceIndex = sliceIdx;
                bakeCl->CopyTextureRegion(&dstAlb, tilePxX, tilePxY, 0u, &srcAlb, nullptr);

                D3D12_TEXTURE_COPY_LOCATION srcNrm = {};
                srcNrm.pResource = ng.impostorBakeScratchNormalD3D12;
                srcNrm.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcNrm.SubresourceIndex = 0u;
                D3D12_TEXTURE_COPY_LOCATION dstNrm = {};
                dstNrm.pResource = ng.impostorNormalAtlasD3D12;
                dstNrm.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstNrm.SubresourceIndex = sliceIdx;
                bakeCl->CopyTextureRegion(&dstNrm, tilePxX, tilePxY, 0u, &srcNrm, nullptr);

                D3D12_RESOURCE_BARRIER scratchToRt[2] = {};
                scratchToRt[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                scratchToRt[0].Transition.pResource = ng.impostorBakeScratchAlbedoD3D12;
                scratchToRt[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                scratchToRt[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                scratchToRt[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
                scratchToRt[1] = scratchToRt[0];
                scratchToRt[1].Transition.pResource = ng.impostorBakeScratchNormalD3D12;
                bakeCl->ResourceBarrier(2u, scratchToRt);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;

                sRecordedImpostorTiles.push_back({job.atlasSlot, bakeEpoch, static_cast<U8>(isJellyJob),
                    static_cast<U8>(!isJellyJob && jobIncompleteTex),
                    static_cast<U8>(!isJellyJob && jobIncompleteMesh), jobMissingSurfaceDetail});
                if (!isJellyJob && jobIncompleteMesh)
                {
                    sFas18Telemetry.impostorIncompleteMeshBakesTotal.fetch_add(1u, std::memory_order_relaxed);
                }
                ++bakedAvatarsCount;
            }
            };

            const bool recordImpBakeTs = (st.directPresentTimestampQueryHeap != nullptr);
            const U32 impBakeTsBase =
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
            if (recordImpBakeTs)
            {
                cmdList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    impBakeTsBase + 18u);
            }
            if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
            {
                using namespace firedodo_d3d12_render_graph;
                static thread_local FiredodoRenderGraph sImpBakeRg{};
                sImpBakeRg.reset();

                RgResourceDesc albDesc{};
                albDesc.name = "ImpostorAlbedoAtlas";
                albDesc.resource = ng.impostorAlbedoAtlasD3D12;
                albDesc.initialAccess = RgResourceAccess::ShaderReadAll;
                albDesc.finalAccess = RgResourceAccess::ShaderReadAll;
                albDesc.isPersistentHistory = true;
                albDesc.isAliasEligible = false;
                const std::uint32_t rAlb = sImpBakeRg.declareResource(albDesc);

                RgResourceDesc nrmDesc = albDesc;
                nrmDesc.name = "ImpostorNormalAtlas";
                nrmDesc.resource = ng.impostorNormalAtlasD3D12;
                const std::uint32_t rNrm = sImpBakeRg.declareResource(nrmDesc);

                const RgPassAccess dstAcc[2] = {
                    {rAlb, RgResourceAccess::CopyDst},
                    {rNrm, RgResourceAccess::CopyDst}};
                const RgPassAccess srvAcc[2] = {
                    {rAlb, RgResourceAccess::ShaderReadAll},
                    {rNrm, RgResourceAccess::ShaderReadAll}};
                auto tramp = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                    (*static_cast<decltype(&runImpostorAtlasBakePass)>(raw))(cl);
                };
                const std::uint32_t pBake = sImpBakeRg.addPass(
                    "Main_AvatarImpostorAtlasBake", RgQueueKind::Direct, dstAcc, 2u, tramp, &runImpostorAtlasBakePass);
                const std::uint32_t pFin = sImpBakeRg.addPass(
                    "Main_AvatarImpostorAtlasBakeFinalize", RgQueueKind::Direct, srvAcc, 2u, nullptr, nullptr);
                sImpBakeRg.addDependency(pBake, pFin);
                if (sImpBakeRg.compile(false))
                {
                    sImpBakeRg.execute(
                        cmdList, false,
                        &perf.resourceBarrierCalls,
                        &perf.resourceTransitionsCount);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgSkinImpExec.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(2u, std::memory_order_relaxed);
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER toBakeCopyDst[2] = {};
                toBakeCopyDst[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toBakeCopyDst[0].Transition.pResource = ng.impostorAlbedoAtlasD3D12;
                toBakeCopyDst[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toBakeCopyDst[0].Transition.StateBefore = kAtlasSrvBoth;
                toBakeCopyDst[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                toBakeCopyDst[1] = toBakeCopyDst[0];
                toBakeCopyDst[1].Transition.pResource = ng.impostorNormalAtlasD3D12;
                cmdList->ResourceBarrier(2u, toBakeCopyDst);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;

                runImpostorAtlasBakePass(cmdList);

                D3D12_RESOURCE_BARRIER toAtlasSrv[2] = {};
                toAtlasSrv[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toAtlasSrv[0].Transition.pResource = ng.impostorAlbedoAtlasD3D12;
                toAtlasSrv[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toAtlasSrv[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                toAtlasSrv[0].Transition.StateAfter = kAtlasSrvBoth;
                toAtlasSrv[1] = toAtlasSrv[0];
                toAtlasSrv[1].Transition.pResource = ng.impostorNormalAtlasD3D12;
                cmdList->ResourceBarrier(2u, toAtlasSrv);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += 2u;
            }
            if (recordImpBakeTs)
            {
                cmdList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    impBakeTsBase + 19u);
                noteDirectNativeTimestampMask(st, slot, (1u << 18u) | (1u << 19u));
            }
            perf.gpuImpostorBakesSubmitted = bakedAvatarsCount;

            WorkerSceneRecordStats bakeRestoreStats{};
            initSceneGraphicsCmdListState(cmdList, bakeRestoreStats, false, lastPbrEmissiveRgb);
            perf.rootDescTableCalls += bakeRestoreStats.rootDescTableCalls;

            if (bakedAvatarsCount > 0u)
            {
                ng.impostorBakesLastFrame.store(bakedAvatarsCount, std::memory_order_relaxed);
                ng.impostorBakesCompletedTotal.fetch_add(bakedAvatarsCount, std::memory_order_relaxed);
            }
            if (softAlphaDrawsBakedCount > 0u)
            {
                ng.impostorSoftAlphaDrawsBakedLastFrame.store(softAlphaDrawsBakedCount, std::memory_order_relaxed);
                ng.impostorSoftAlphaDrawsBakedTotal.fetch_add(softAlphaDrawsBakedCount, std::memory_order_relaxed);
            }
        }
    }

    // Stage Tier 2 Avatar Impostor GPU Billboard Instances ([0..mainCount) + [mainCount..mainCount+shadowCount))
    if (bindlessActiveThisFrame &&
        !zeroGlStartupOrDisconnected &&
        (!pktImpostorBillboards.empty() || !dynamicBuffersReady || !staticBuffersReady || !gpuSkinnedBuffersReady) &&
        (ng.impostorBillboardLitZeroWritePso != nullptr || ng.impostorBillboardLitDepthWritePso != nullptr))
    {
        static std::vector<FiredodoAvatarImpostorGpuInstance> sStagedMainBillboards;
        static std::vector<FiredodoAvatarImpostorGpuInstance> sStagedShadowBillboards;
        sStagedMainBillboards.clear();
        sMainBillboardEpochs.fill(0u);
        sRecordedAvatarLoadingMarkers.assign(pktImpostorBillboards.size(), 0u);
        sStagedShadowBillboards.clear();
        sStagedMainBillboards.reserve(pktImpostorBillboards.size());
        sStagedShadowBillboards.reserve(pktImpostorBillboards.size());

        U32 loadingCount = 0u;
        const auto stageBillboard = [&](const FiredodoAvatarImpostorBillboardItem& bb, U32 i)
        {
            const bool loading = (bb.flags & (1u << 3u)) && !bb.bakeEpoch;
            if (!loading)
            {
                if (!ng.impostorAtlasSrvsBound) return;
                if (!hasRecordedImpostorTile(bb)) return;
            }
            const float cx = bb.centerWorld[0] - pktCamOrigin[0];
            const float cy = bb.centerWorld[1] - pktCamOrigin[1];
            const float cz = bb.centerWorld[2] - pktCamOrigin[2];
            if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz)) return;

            float pcx = cx;
            float pcy = cy;
            float pcz = cz;
            if (hasValidPrevCamRelHistory &&
                std::isfinite(bb.prevCenterWorld[0]) &&
                std::isfinite(bb.prevCenterWorld[1]) &&
                std::isfinite(bb.prevCenterWorld[2]))
            {
                pcx = bb.prevCenterWorld[0] - pktCamOrigin[0];
                pcy = bb.prevCenterWorld[1] - pktCamOrigin[1];
                pcz = bb.prevCenterWorld[2] - pktCamOrigin[2];
            }

            FiredodoAvatarImpostorGpuInstance gpuInst{};
            gpuInst.centerCamRelAndHalfW[0] = cx;
            gpuInst.centerCamRelAndHalfW[1] = cy;
            gpuInst.centerCamRelAndHalfW[2] = cz;
            gpuInst.centerCamRelAndHalfW[3] = std::max(0.05f, bb.halfWidth);
            gpuInst.prevCenterCamRelAndHalfH[0] = pcx;
            gpuInst.prevCenterCamRelAndHalfH[1] = pcy;
            gpuInst.prevCenterCamRelAndHalfH[2] = pcz;
            gpuInst.prevCenterCamRelAndHalfH[3] = std::max(0.05f, bb.halfHeight);
            std::memcpy(gpuInst.tintRGBA, bb.tintRGBA, 4u * sizeof(float));
            // Round 21 diagnostics: FIREDODO_D3D12_IMPOSTOR_DEBUG_TINT=1 paints every
            // published normal impostor tile magenta, so a live test can tell impostors
            // from 3D avatars and loading markers at a glance. Jelly tints are kept.
            static const bool sImpostorDebugTint = [] {
                const char* env = std::getenv("FIREDODO_D3D12_IMPOSTOR_DEBUG_TINT");
                return env && env[0] != '\0' && !(env[0] == '0' && env[1] == '\0');
            }();
            if (sImpostorDebugTint && !loading && bb.bakeEpoch != 0u &&
                std::fabs(bb.tintRGBA[0] - 1.0f) < 0.004f &&
                std::fabs(bb.tintRGBA[1] - 1.0f) < 0.004f &&
                std::fabs(bb.tintRGBA[2] - 1.0f) < 0.004f)
            {
                gpuInst.tintRGBA[0] = 1.0f;
                gpuInst.tintRGBA[1] = 0.15f;
                gpuInst.tintRGBA[2] = 1.0f;
            }
            gpuInst.atlasSlot = bb.atlasSlot;
            gpuInst.avatarYawRad = std::isfinite(bb.avatarYawRad) ? bb.avatarYawRad : 0.0f;
            const bool invDither = (bb.invertBayerDither != 0u) ||
                ((bb.flags & kFiredodoImpostorFlagInvertBayerDither) != 0u);
            gpuInst.packedFlagsAndDither = firedodoPackMetaPackedMatAndDither(
                static_cast<U32>(bb.flags), bb.ditherCoverage255, invDither);
            gpuInst.pad0 = 0u;

            if (firedodoIsBayerDitherActive(bb.ditherCoverage255))
            {
                anyBayerDitherActiveThisFrame = true;
            }
            sStagedMainBillboards.push_back(gpuInst);
            if (loading)
            {
                sRecordedAvatarLoadingMarkers[i] = 1u;
                ++loadingCount;
                return;
            }
            sMainBillboardEpochs[bb.atlasSlot] = bb.bakeEpoch;

            const float distSq = cx * cx + cy * cy + cz * cz;
            if (shadowsToRecord &&
                (bb.flags & kFiredodoImpostorFlagCastsShadow) != 0u &&
                distSq <= (45.0f * 45.0f))
            {
                sStagedShadowBillboards.push_back(gpuInst);
            }
        };
        const U32 packetCount = static_cast<U32>(pktImpostorBillboards.size());
        for (U32 i = 0; i < packetCount; ++i) stageBillboard(pktImpostorBillboards[i], i);
        static std::vector<FiredodoAvatarImpostorBillboardItem> sLateLoadingMarkers;
        const U8 readyBuffers = (dynamicBuffersReady ? 1u : 0u) | (staticBuffersReady ? 2u : 0u) |
            (gpuSkinnedBuffersReady ? 4u : 0u);
        firedodo_d3d12_scene::selectLateAvatarLoadingMarkers(static_cast<U32>(pktFrameIndex),
            activePktSlot ? static_cast<S32>(tActiveRenderFramePacket->slotIndex & 1u) : -1,
            readyBuffers, sMainBillboardEpochs.data(), packetCount, sLateLoadingMarkers);
        if (!sLateLoadingMarkers.empty())
        {
            sRecordedAvatarLoadingMarkers.resize(packetCount + sLateLoadingMarkers.size(), 0u);
            for (U32 i = 0; i < sLateLoadingMarkers.size(); ++i)
                stageBillboard(sLateLoadingMarkers[i], packetCount + i);
        }

        const std::size_t totalStagedBb = sStagedMainBillboards.size() + sStagedShadowBillboards.size();
        const U32 reqBbBytes =
            static_cast<U32>(totalStagedBb * sizeof(FiredodoAvatarImpostorGpuInstance));
        if (reqBbBytes > 0u &&
            ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                reqBbBytes,
                ng.impostorBillboardInstUpload[slot],
                ng.impostorBillboardInstCapBytes[slot],
                &ng.impostorBillboardInstMapped[slot]) &&
            ng.impostorBillboardInstMapped[slot])
        {
            auto* dstInst = static_cast<FiredodoAvatarImpostorGpuInstance*>(ng.impostorBillboardInstMapped[slot]);
            if (!sStagedMainBillboards.empty())
            {
                std::memcpy(
                    dstInst,
                    sStagedMainBillboards.data(),
                    sStagedMainBillboards.size() * sizeof(FiredodoAvatarImpostorGpuInstance));
            }
            if (!sStagedShadowBillboards.empty())
            {
                std::memcpy(
                    dstInst + sStagedMainBillboards.size(),
                    sStagedShadowBillboards.data(),
                    sStagedShadowBillboards.size() * sizeof(FiredodoAvatarImpostorGpuInstance));
            }
            perf.dynamicBytesUploaded += reqBbBytes;
            mainImpostorBillboardCount = static_cast<U32>(sStagedMainBillboards.size());
            shadowImpostorBillboardCount = static_cast<U32>(sStagedShadowBillboards.size());
            if (prepassTargetsReadyThisFrame &&
                mainImpostorBillboardCount > 0u &&
                ng.impostorBillboardPrepassPso != nullptr)
            {
                prepassRanDraws = true;
            }
            ng.impostorBillboardsDrawnLastFrame.store(mainImpostorBillboardCount - loadingCount, std::memory_order_relaxed);
            ng.impostorShadowBillboardsDrawnLastFrame.store(shadowImpostorBillboardCount, std::memory_order_relaxed);
        }
    }

    if (!bindlessActiveThisFrame && prepassTargetsReadyThisFrame)
    {
        if (ng.bindlessSamplerHeap != nullptr &&
            ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                1024u,
                ng.dxrInstanceMetaUpload[slot],
                ng.dxrInstanceMetaCapBytes[slot],
                &ng.dxrInstanceMetaMapped[slot]) &&
            ng.dxrInstanceMetaMapped[slot])
        {
            initDefaultDxrMetaEntries(sStagedDxrInstanceMeta);
            std::memcpy(
                ng.dxrInstanceMetaMapped[slot],
                sStagedDxrInstanceMeta.data(),
                4u * sizeof(FiredodoGpuInstanceMetaV1));
            preparedDxrInstanceCount = 4u;
        }

        const std::size_t reqPrepassBytes64 = totalPrepassDraws * 288u + 512u;
        if (sceneBuffersReady &&
            totalPrepassDraws > 0u &&
            reqPrepassBytes64 <= 0x3FFFFFFFull &&
            ng.prepassRootSig &&
            ng.prepassOpaquePso &&
            ng.prepassMaskPso &&
            ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                static_cast<U32>(reqPrepassBytes64),
                ng.cullAabbUpload[slot],
                ng.cullAabbUploadCapBytes[slot],
                &ng.cullAabbUploadMapped[slot]) &&
            ng.cullAabbUpload[slot] &&
            ng.cullAabbUploadMapped[slot])
        {
            prepassRanDraws = true;
        }

        const bool canRunHiZCull =
            prepassRanDraws &&
            pureOpaqueDrawCount > 0u &&
            ng.hiZCsRootSig &&
            ng.hiZMip0CsPso &&
            ng.hiZDownCsPso &&
            ng.hiZCullCsPso &&
            ng.directPresentHiZPyramidD3D12 &&
            ng.directPresentHiZPredicationDefault &&
            ng.hiZMipCount > 0u;
        if (canRunHiZCull)
        {
            // Pre-write per-slot CullAabb SRV at slot 7 in unified kUnifiedSkinHiZBase sub-range on main thread BEFORE worker fan-out.
            D3D12_SHADER_RESOURCE_VIEW_DESC aabbSrv = {};
            aabbSrv.Format = DXGI_FORMAT_UNKNOWN;
            aabbSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            aabbSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            aabbSrv.Buffer.FirstElement = static_cast<UINT>(totalPrepassDraws * 8u);
            aabbSrv.Buffer.NumElements = static_cast<UINT>(pureOpaqueDrawCount);
            aabbSrv.Buffer.StructureByteStride = sizeof(GpuCullAabb32);
            st.directPresentDevice->CreateShaderResourceView(
                ng.cullAabbUpload[slot], &aabbSrv, nextGenSvCpuHandle(ng, slot, 7u));
            hiZPredicationReady = true;
        }
    }

    sceneDrawViews.staticOpaqueShadowPtr = sStaticOpaqueShadowDraws.data();
    sceneDrawViews.staticOpaqueShadowCount = sStaticOpaqueShadowDraws.size();
    sceneDrawViews.dynamicOpaqueShadowPtr = sDynamicOpaqueShadowDraws.data();
    sceneDrawViews.dynamicOpaqueShadowCount = sDynamicOpaqueShadowDraws.size();
    sceneDrawViews.staticMaskedShadowPtr = sStaticMaskedShadowDraws.data();
    sceneDrawViews.staticMaskedShadowCount = sStaticMaskedShadowDraws.size();
    sceneDrawViews.dynamicMaskedShadowPtr = sDynamicMaskedShadowDraws.data();
    sceneDrawViews.dynamicMaskedShadowCount = sDynamicMaskedShadowDraws.size();
    for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
    {
        sceneDrawViews.staticOpaqueShadowCascadePtr[ci] = sStaticOpaqueShadowByCascade[ci].data();
        sceneDrawViews.staticOpaqueShadowCascadeCount[ci] = sStaticOpaqueShadowByCascade[ci].size();
        sceneDrawViews.dynamicOpaqueShadowCascadePtr[ci] = sDynamicOpaqueShadowByCascade[ci].data();
        sceneDrawViews.dynamicOpaqueShadowCascadeCount[ci] = sDynamicOpaqueShadowByCascade[ci].size();
        sceneDrawViews.staticMaskedShadowCascadePtr[ci] = sStaticMaskedShadowByCascade[ci].data();
        sceneDrawViews.staticMaskedShadowCascadeCount[ci] = sStaticMaskedShadowByCascade[ci].size();
        sceneDrawViews.dynamicMaskedShadowCascadePtr[ci] = sDynamicMaskedShadowByCascade[ci].data();
        sceneDrawViews.dynamicMaskedShadowCascadeCount[ci] = sDynamicMaskedShadowByCascade[ci].size();
    }
    sceneDrawViews.sortedOpaquePtr = sSortedOpaqueDraws.data();
    sceneDrawViews.sortedOpaqueCount = sSortedOpaqueDraws.size();
    sceneDrawViews.mirrorOnlyOpaquePtr = sMirrorOnlyOpaqueDraws.data();
    sceneDrawViews.mirrorOnlyOpaqueCount = sMirrorOnlyOpaqueDraws.size();
    sceneDrawViews.waterDrawIndicesPtr = sWaterDrawIndices.data();
    sceneDrawViews.waterDrawIndicesCount = sWaterDrawIndices.size();
    sceneDrawViews.waterExclusionDrawIndicesPtr = sWaterExclusionDrawIndices.data();
    sceneDrawViews.waterExclusionDrawIndicesCount = sWaterExclusionDrawIndices.size();
    sceneDrawViews.sortedAlphaPtr = sSortedAlphaDraws.data();
    sceneDrawViews.sortedAlphaCount = sSortedAlphaDraws.size();
    sceneDrawViews.mirrorOnlyAlphaPtr = sMirrorOnlyAlphaDraws.data();
    sceneDrawViews.mirrorOnlyAlphaCount = sMirrorOnlyAlphaDraws.size();
    if (wantTwoPassWaterAlphaSplit)
    {
        sceneDrawViews.preWaterAlphaPtr = sPreWaterAlphaDraws.data();
        sceneDrawViews.preWaterAlphaCount = sPreWaterAlphaDraws.size();
        sceneDrawViews.postWaterAlphaPtr = sPostWaterAlphaDraws.data();
        sceneDrawViews.postWaterAlphaCount = sPostWaterAlphaDraws.size();
    }
    else
    {
        sceneDrawViews.preWaterAlphaPtr = nullptr;
        sceneDrawViews.preWaterAlphaCount = 0u;
        sceneDrawViews.postWaterAlphaPtr = sSortedAlphaDraws.data();
        sceneDrawViews.postWaterAlphaCount = sSortedAlphaDraws.size();
    }
    sceneDrawViews.drawToPacketIdxPtr = sDrawToPacketIdx.data();
    sceneDrawViews.drawToPacketIdxCount = sDrawToPacketIdx.size();
    sceneDrawViews.prepassDrawModePtr = sPrepassDrawMode.data();
    sceneDrawViews.prepassDrawModeCount = sPrepassDrawMode.size();
    sceneDrawViews.drawCsmCascadeMaskPtr = sDrawCsmCascadeMask.data();
    sceneDrawViews.drawCsmCascadeMaskCount = sDrawCsmCascadeMask.size();

    furShellUpsampleStagedThisFrame = prepareFurShellUpsampleBuffersLocked();

    return true;
    }
} // namespace firedodo_d3d12_cutover
