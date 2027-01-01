// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_core_lifecycle.cpp
 * @brief D3D12 cutover teardown, queue draining, command list reset, and resource retirement (M3d).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_shared_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_manager.h"
#include "firedodo_d3d12_buffer_factory_internal.h"
#include "firedodo_d3d12_probe_fade_internal.h"
#include "firedodo_d3d12_weather_clouds.h"
#include "firedodo_d3d12_world_size_switch_internal.h"
#include "firedodo_d3d12_weather_precip.h"
#include "firedodo_d3d12_weather_snow_trails.h"
#include "firedodo_d3d12_water_ocean.h"
#include "firedodo_fsr3_runtime.h"

namespace firedodo_d3d12_cutover
{
    static void releaseDirectNativeNextGenAllLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        // Round 38: the arena buffers made ahead of need, and the worker that makes them.
        firedodo_d3d12_buffer_factory::releaseAll();
        releaseDirectNativeAsyncCopyQueueLocked();
        (void)drainDirectNativeGpuBcnQueueLocked(st, "bcn-teardown", true);
        for (U32 harvestSlot = 0u; harvestSlot < 3u; ++harvestSlot)
        {
            harvestCompletedGpuBcnReadbacksLocked(st, harvestSlot);
        }
        harvestCompletedGpuMipFeedbackLocked(st);
        releaseDirectNativeGpuBcnLocked();
        (void)drainDirectNativeSceneComputeQueueLocked(st, "scene-compute-teardown", true);
        releaseDirectNativeSceneComputeQueueLocked();
        releaseDirectNativeNextGenTargetsLocked(st, true);
        auto& ng = nextGenState();
        ng.directTransientPool.releaseAll(nullptr, nullptr);
        ng.epilogueComputeTransientPool.releaseAll(nullptr, nullptr);
        ng.frameRenderGraph.reset();
        ng.epilogueComputeRenderGraph.reset();
        ng.enhancedBarriersChecked = false;
        ng.enhancedBarriersSupported = false;
        ng.enhancedBarriersCheckedDevice = nullptr;
        ng.deferredAsyncTexToSrvBarriers.clear();
        auto releaseRes = [](ID3D12Resource*& r) noexcept {
            if (r) { r->Release(); r = nullptr; }
        };
        releaseRes(ng.mipFeedbackBuf);
        releaseRes(ng.mipFeedbackClearUpload);
        for (int i = 0; i < 3; ++i)
        {
            releaseRes(ng.mipFeedbackReadback[i]);
            ng.mipFeedbackFenceValue[i] = 0u;
        }
        ng.mipFeedbackBoundSrvHeap = nullptr;
        ng.mipFeedbackInitFailed = false;
        gpuMipFeedbackTable().resetAll();
        firedodo_d3d12_reserved_arena::shutdownSpareHeapPool();
        if (ng.reservedRiggedBindVb.active())
        {
            ng.riggedBindVertexDefault = nullptr;
            ng.reservedRiggedBindVb.releaseAllImmediate();
        }
        if (ng.reservedRiggedIb.active())
        {
            ng.riggedIndexDefault = nullptr;
            ng.reservedRiggedIb.releaseAllImmediate();
        }
        if (ng.reservedSkinnedCurrVb.active())
        {
            ng.skinnedCurrVertexDefault = nullptr;
            ng.reservedSkinnedCurrVb.releaseAllImmediate();
        }
        if (ng.reservedSkinnedPrevPos.active())
        {
            ng.skinnedPrevPosDefault = nullptr;
            ng.reservedSkinnedPrevPos.releaseAllImmediate();
        }
        ng.reservedBindVbInCommon = true;
        ng.reservedRiggedIbInCommon = true;
        releaseRes(ng.riggedBindVertexDefault);
        ng.riggedBindVertexCapBytes = 0u;
        releaseRes(ng.riggedIndexDefault);
        ng.riggedIndexCapBytes = 0u;
        releaseRes(ng.skinnedCurrVertexDefault);
        ng.skinnedCurrVertexCapBytes = 0u;
        releaseRes(ng.skinnedPrevPosDefault);
        ng.skinnedPrevPosCapBytes = 0u;
        releaseRes(ng.skinnedTangentAccumDefault);
        ng.skinnedTangentAccumCapBytes = 0u;
        ng.skinnedTangentAccumInUav = false;
        ng.skinnedCurrInCommon = true;
        ng.skinnedPrevInCommon = true;
        releaseRes(ng.skinInputDefault);
        ng.skinInputDefaultCapBytes = 0u;
        ng.skinInputDefaultInSrvState = false;
        ng.gpuUploadedRiggedGen = 0u;
        ng.gpuUploadedBindVerts = 0u;
        ng.gpuUploadedRiggedIndices = 0u;
        ng.gpuResidentSkinnedGen = 0u;
        ng.gpuResidentSkinnedVerts = 0u;
        ng.lastDispatchedSkinnedVerts = 0u;
        ng.diagLastRawJobCount.store(0u, std::memory_order_relaxed);
        ng.diagLastSubJobCount.store(0u, std::memory_order_relaxed);
        ng.diagLastDispatchGroupsX.store(0u, std::memory_order_relaxed);
        ng.diagLastDispatchGroupsY.store(0u, std::memory_order_relaxed);
        ng.diagLastDispatchedSkinVerts.store(0u, std::memory_order_relaxed);
        ng.diagLastResidentSkinnedVerts.store(0u, std::memory_order_relaxed);
        ng.diagSkinnedCurrCapBytes.store(0u, std::memory_order_relaxed);
        ng.diagRiggedBindCapBytes.store(0u, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> plock(ng.packetMutex);
            ng.stagedBindVertSpans.clear();
            ng.stagedRiggedIdxSpans.clear();
            ng.stagedLastBatchVertBase = 0u;
            ng.stagedLastBatchIdxBase = 0u;
            ng.stagedBatchHasDataForTrailingSpans = false;
            ng.stagedPendingSpansForNextPacket = false;
        }

        for (int i = 0; i < 3; ++i)
        {
            ng.riggedDeltaUploadLowDemandFrames[i] = 0u;
            ng.skinFrameUploadLowDemandFrames[i] = 0u;
            if (ng.riggedDeltaUpload[i])
            {
                if (ng.riggedDeltaUploadMapped[i])
                {
                    ng.riggedDeltaUpload[i]->Unmap(0u, nullptr);
                    ng.riggedDeltaUploadMapped[i] = nullptr;
                }
                ng.riggedDeltaUpload[i]->Release();
                ng.riggedDeltaUpload[i] = nullptr;
                ng.riggedDeltaUploadCapBytes[i] = 0u;
            }
            if (ng.skinFrameUpload[i])
            {
                if (ng.skinFrameUploadMapped[i])
                {
                    ng.skinFrameUpload[i]->Unmap(0u, nullptr);
                    ng.skinFrameUploadMapped[i] = nullptr;
                }
                ng.skinFrameUpload[i]->Release();
                ng.skinFrameUpload[i] = nullptr;
                ng.skinFrameUploadCapBytes[i] = 0u;
            }
            if (ng.cullAabbUpload[i])
            {
                if (ng.cullAabbUploadMapped[i])
                {
                    ng.cullAabbUpload[i]->Unmap(0u, nullptr);
                    ng.cullAabbUploadMapped[i] = nullptr;
                }
                ng.cullAabbUpload[i]->Release();
                ng.cullAabbUpload[i] = nullptr;
                ng.cullAabbUploadCapBytes[i] = 0u;
            }
            if (ng.skinnedTangentJobsUpload[i])
            {
                if (ng.skinnedTangentJobsMapped[i])
                {
                    ng.skinnedTangentJobsUpload[i]->Unmap(0u, nullptr);
                    ng.skinnedTangentJobsMapped[i] = nullptr;
                }
                ng.skinnedTangentJobsUpload[i]->Release();
                ng.skinnedTangentJobsUpload[i] = nullptr;
                ng.skinnedTangentJobsCapBytes[i] = 0u;
            }
        }

        auto releasePso = [](ID3D12PipelineState*& p) noexcept {
            if (p) { p->Release(); p = nullptr; }
        };
        auto releaseRs = [](ID3D12RootSignature*& rs) noexcept {
            if (rs) { rs->Release(); rs = nullptr; }
        };
        for (auto*& sp : ng.litOpaqueZeroWritePso) releasePso(sp);
        releasePso(ng.alphaMaskZeroWritePso);
        ng.builtZeroWriteRtvFormat = DXGI_FORMAT_UNKNOWN;
        releasePso(ng.skinCsPso);
        releaseRs(ng.skinCsRootSig);
        releasePso(ng.skinnedTangentClearCsPso);
        releasePso(ng.skinnedTangentAccumCsPso);
        releasePso(ng.skinnedTangentFinalizeCsPso);
        releaseRs(ng.skinnedTangentCsRootSig);
        releasePso(ng.prepassOpaquePso);
        releasePso(ng.prepassMaskPso);
        releaseRs(ng.prepassRootSig);
        releasePso(ng.hiZMip0CsPso);
        releasePso(ng.hiZDownCsPso);
        releasePso(ng.hiZCullCsPso);
        releaseRs(ng.hiZCsRootSig);
        releasePso(ng.dlssReactiveCsPso);
        releaseRs(ng.dlssReactiveCsRootSig);
        ng.dlssReactiveInitFailed = false;
        releasePso(ng.vrsBuildSriPso);
        releasePso(ng.vrsDownsampleLumaPso);
        releaseRs(ng.vrsCsRootSig);
        ng.vrsInitFailed = false;
        releasePso(ng.nativeTaaResolvePso);
        releaseRs(ng.nativeTaaRootSig);
        ng.nativeTaaInitFailed = false;
        releasePso(ng.volRaysTracePso);
        releasePso(ng.volRaysCompositePso);
        releaseRs(ng.volRaysRootSig);
        ng.volRaysInitFailed = false;
        releasePso(ng.ssgiTracePso);
        releasePso(ng.ssgiDenoisePso);
        releasePso(ng.ssgiDownsamplePrevPso);
        releasePso(ng.ssgiCompositePso);
        releaseRs(ng.ssgiRootSig);
        ng.ssgiInitFailed = false;
        releasePso(ng.ssrBuildHiZPso);
        releasePso(ng.ssrTracePso);
        releasePso(ng.ssrTemporalPso);
        releasePso(ng.ssrCompositePso);
        releaseRs(ng.ssrHiZRootSig);
        releaseRs(ng.ssrRootSig);
        for (U32 i = 0u; i < 2u; ++i)
        {
            if (ng.ssrHistoryD3D12[i]) { ng.ssrHistoryD3D12[i]->Release(); ng.ssrHistoryD3D12[i] = nullptr; }
        }
        if (ng.ssrMinHiZD3D12) { ng.ssrMinHiZD3D12->Release(); ng.ssrMinHiZD3D12 = nullptr; }
        ng.ssrWidth = 0u;
        ng.ssrHeight = 0u;
        ng.ssrMinHiZWidth = 0u;
        ng.ssrMinHiZHeight = 0u;
        ng.ssrHistoryPingPongIdx = 0u;
        ng.ssrHistoryValid = false;
        ng.ssrInitFailed = false;
        releasePso(ng.contactShadowsPso);
        releaseRs(ng.contactShadowsRootSig);
        ng.contactShadowsInitFailed = false;
        releasePso(ng.skinSsssHPso);
        releasePso(ng.skinSsssVPso);
        releaseRs(ng.skinSsssRootSig);
        if (ng.skinSsssScratchD3D12) { ng.skinSsssScratchD3D12->Release(); ng.skinSsssScratchD3D12 = nullptr; }
        ng.skinSsssWidth = 0u;
        ng.skinSsssHeight = 0u;
        ng.skinSsssInitFailed = false;
        if (ng.skinDirectSpecOverlayD3D12) { ng.skinDirectSpecOverlayD3D12->Release(); ng.skinDirectSpecOverlayD3D12 = nullptr; }
        if (ng.skinDirectSpecClearCpuHeap) { ng.skinDirectSpecClearCpuHeap->Release(); ng.skinDirectSpecClearCpuHeap = nullptr; }
        ng.skinDirectSpecWidth = 0u;
        ng.skinDirectSpecHeight = 0u;
        ng.skinDirectSpecValidThisFrame = false;
        if (ng.rrSssGuideD3D12) { ng.rrSssGuideD3D12->Release(); ng.rrSssGuideD3D12 = nullptr; }
        ng.rrSssGuideWidth = 0u;
        ng.rrSssGuideHeight = 0u;
        ng.rrSssGuideValidThisFrame = false;
        releasePso(ng.volFogTracePso);
        releasePso(ng.volFogAccumulatePso);
        releasePso(ng.volFogCompositePso);
        releaseRs(ng.volFogRootSig);
        for (U32 i = 0u; i < 2u; ++i)
        {
            if (ng.volFogHistoryD3D12[i]) { ng.volFogHistoryD3D12[i]->Release(); ng.volFogHistoryD3D12[i] = nullptr; }
        }
        if (ng.volFogFroxelIntegratedD3D12)
        {
            ng.volFogFroxelIntegratedD3D12->Release();
            ng.volFogFroxelIntegratedD3D12 = nullptr;
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.volFogCsmUpload[i])
            {
                if (ng.volFogCsmMapped[i]) { ng.volFogCsmUpload[i]->Unmap(0u, nullptr); ng.volFogCsmMapped[i] = nullptr; }
                ng.volFogCsmUpload[i]->Release();
                ng.volFogCsmUpload[i] = nullptr;
            }
        }
        ng.volFogWidth = 0u;
        ng.volFogHeight = 0u;
        ng.volFogDepth = 0u;
        ng.volFogHistoryPingPongIdx = 0u;
        ng.volFogHistoryValid = false;
        ng.volFogFroxelIntegratedValid = false;
        ng.lastBoundVolFogFroxel = nullptr;
        ng.lastBoundVolFogFroxelHeap = nullptr;
        ng.volFogProjCookieSlots = {0u, 0u, 0u, 0u};
        ng.volFogInitFailed = false;
        ng.lastWeatherFogHistoryResetSerial = 0u;
        releasePso(ng.weatherPrecipPsoStdZ);
        releasePso(ng.weatherPrecipPsoRevZ);
        releaseRs(ng.weatherPrecipRootSig);
        if (ng.weatherSnowAtlasD3D12) { ng.weatherSnowAtlasD3D12->Release(); ng.weatherSnowAtlasD3D12 = nullptr; }
        if (ng.weatherSnowAtlasUpload) { ng.weatherSnowAtlasUpload->Release(); ng.weatherSnowAtlasUpload = nullptr; }
        ng.weatherSnowAtlasUploaded = false;
        ng.weatherPrecipInitFailed = false;
        releasePso(ng.weatherLightningPsoRgba16);
        releasePso(ng.weatherLightningPsoR11);
        releaseRs(ng.weatherLightningRootSig);
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.weatherLightningSegUpload[i])
            {
                if (ng.weatherLightningSegMapped[i])
                {
                    ng.weatherLightningSegUpload[i]->Unmap(0u, nullptr);
                    ng.weatherLightningSegMapped[i] = nullptr;
                }
                ng.weatherLightningSegUpload[i]->Release();
                ng.weatherLightningSegUpload[i] = nullptr;
            }
        }
        ng.weatherLightningInitFailed = false;
        ng.weatherLightningCachedBoltId = 0u;
        ng.weatherLightningCachedSegCount = 0u;
        releasePso(ng.weatherShelterPso);
        releaseRs(ng.weatherShelterRootSig);
        releasePso(ng.weatherShelterMergePso);
        releasePso(ng.weatherSkyOpennessPso);
        releaseRs(ng.weatherShelterMergeRootSig);
        if (ng.weatherShelterDepthD3D12) { ng.weatherShelterDepthD3D12->Release(); ng.weatherShelterDepthD3D12 = nullptr; }
        for (U32 i = 0u; i < 2u; ++i)
        {
            if (ng.weatherShelterMergedD3D12[i]) { ng.weatherShelterMergedD3D12[i]->Release(); ng.weatherShelterMergedD3D12[i] = nullptr; }
        }
        ng.weatherShelterActiveSrvD3D12 = nullptr;
        if (ng.weatherShelterDsvHeap) { ng.weatherShelterDsvHeap->Release(); ng.weatherShelterDsvHeap = nullptr; }
        if (ng.weatherShelterSrvHeap) { ng.weatherShelterSrvHeap->Release(); ng.weatherShelterSrvHeap = nullptr; }
        ng.weatherShelterInitFailed = false;
        ng.weatherShelterMergeInitFailed = false;
        ng.weatherShelterValid = false;
        ng.weatherShelterMergeValid = false;
        ng.weatherSkyOpennessValid = false;
        ng.weatherShelterMergeWriteIdx = 0u;
        ng.weatherShelterPrevAnchorWorld = {0.0f, 0.0f, 0.0f};
        releasePso(ng.weatherRoofsAroundPso);
        if (ng.weatherRoofSquareDepthD3D12) { ng.weatherRoofSquareDepthD3D12->Release(); ng.weatherRoofSquareDepthD3D12 = nullptr; }
        if (ng.weatherRoofSquareDsvHeap) { ng.weatherRoofSquareDsvHeap->Release(); ng.weatherRoofSquareDsvHeap = nullptr; }
        if (ng.weatherRoofsAroundD3D12) { ng.weatherRoofsAroundD3D12->Release(); ng.weatherRoofsAroundD3D12 = nullptr; }
        ng.weatherRoofsAroundInitFailed = false;
        ng.weatherRoofsAround.clear();
        ng.lastBoundWeatherShelterDepth = nullptr;
        ng.lastBoundWeatherShelterHeap = nullptr;
        releasePso(ng.weatherShelterAudioProbePso);
        releaseRs(ng.weatherShelterAudioProbeRootSig);
        if (ng.weatherShelterAudioStatsD3D12) { ng.weatherShelterAudioStatsD3D12->Release(); ng.weatherShelterAudioStatsD3D12 = nullptr; }
        ng.weatherShelterAudioProbeInitFailed = false;
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.weatherShelterReadback[i])
            {
                if (ng.weatherShelterReadbackMapped[i])
                {
                    ng.weatherShelterReadback[i]->Unmap(0u, nullptr);
                    ng.weatherShelterReadbackMapped[i] = nullptr;
                }
                ng.weatherShelterReadback[i]->Release();
                ng.weatherShelterReadback[i] = nullptr;
            }
            ng.weatherShelterReadbackValid[i] = false;
        }
        ng.weatherAudioUnderRoof.store(0.0f, std::memory_order_relaxed);
        ng.weatherAudioEnclosure.store(0.0f, std::memory_order_relaxed);
        ng.weatherAudioRoofDistM.store(32.0f, std::memory_order_relaxed);
        releasePso(ng.weatherCloudMapPso);
        releaseRs(ng.weatherCloudMapRootSig);
        if (ng.weatherCloudMapD3D12) { ng.weatherCloudMapD3D12->Release(); ng.weatherCloudMapD3D12 = nullptr; }
        ng.weatherCloudMapInitFailed = false;
        ng.weatherCloudMapValid = false;
        ng.lastBoundWeatherCloudMap = nullptr;
        ng.lastBoundWeatherCloudMapHeap = nullptr;
        releasePso(ng.weatherCloudBakePso);
        releaseRs(ng.weatherCloudBakeRootSig);
        if (ng.weatherCloudShapeNoise3D) { ng.weatherCloudShapeNoise3D->Release(); ng.weatherCloudShapeNoise3D = nullptr; }
        if (ng.weatherCloudDetailNoise3D) { ng.weatherCloudDetailNoise3D->Release(); ng.weatherCloudDetailNoise3D = nullptr; }
        ng.weatherCloudNoiseBaked = false;
        releasePso(ng.weatherVolCloudsRaymarchPso);
        releasePso(ng.weatherVolCloudsCompositePso);
        releaseRs(ng.weatherVolCloudsRootSig);
        releaseRs(ng.weatherVolCloudsCompRootSig);
        for (U32 i = 0u; i < 2u; ++i)
        {
            if (ng.weatherVolCloudsHistoryD3D12[i])
            {
                ng.weatherVolCloudsHistoryD3D12[i]->Release();
                ng.weatherVolCloudsHistoryD3D12[i] = nullptr;
            }
        }
        ng.weatherVolCloudsWidth = 0u;
        ng.weatherVolCloudsHeight = 0u;
        ng.weatherVolCloudsPingPongIdx = 0u;
        ng.weatherVolCloudsHistoryValid = false;
        ng.lastWeatherCloudsHistoryResetSerial = 0u;
        ng.weatherVolCloudsInitFailed = false;
        ng.lastBoundWeatherVolClouds = nullptr;
        ng.lastBoundWeatherVolCloudsHeap = nullptr;
        if (ng.waterTerrainHeightD3D12) { ng.waterTerrainHeightD3D12->Release(); ng.waterTerrainHeightD3D12 = nullptr; }
        if (ng.waterTerrainHeightUpload) { ng.waterTerrainHeightUpload->Release(); ng.waterTerrainHeightUpload = nullptr; }
        ng.waterTerrainHeightUploadedGen = {0u, 0u};
        releasePso(ng.waterSeaBedThingPso);
        releaseRs(ng.waterSeaBedThingRootSig);
        releasePso(ng.waterSeaBedSquarePso);
        releasePso(ng.waterSeaLandPso);
        if (ng.waterSeaBedPictureD3D12) { ng.waterSeaBedPictureD3D12->Release(); ng.waterSeaBedPictureD3D12 = nullptr; }
        if (ng.waterSeaBedPictureDsvHeap) { ng.waterSeaBedPictureDsvHeap->Release(); ng.waterSeaBedPictureDsvHeap = nullptr; }
        if (ng.waterSeaBedD3D12) { ng.waterSeaBedD3D12->Release(); ng.waterSeaBedD3D12 = nullptr; }
        if (ng.waterSeaLandD3D12) { ng.waterSeaLandD3D12->Release(); ng.waterSeaLandD3D12 = nullptr; }
        ng.waterSeaBedInitFailed = false;
        ng.waterSeaBedAround.clear();
        ng.waterSeaLandMadeOf = {};
        ng.boundWaterLandD3D12 = nullptr;
        ng.boundWaterLandHeap = nullptr;
        if (ng.weatherWaterFoamD3D12) { ng.weatherWaterFoamD3D12->Release(); ng.weatherWaterFoamD3D12 = nullptr; }
        if (ng.weatherWaterFoamUpload) { ng.weatherWaterFoamUpload->Release(); ng.weatherWaterFoamUpload = nullptr; }
        ng.weatherWaterFoamUploaded = false;
        ng.lastBoundWaterFoam = nullptr;
        ng.lastBoundWaterFoamHeap = nullptr;
        releaseDirectNativeWaterOceanSimResourcesLocked(ng);
        releaseDirectNativeWeatherSnowTrailResourcesLocked(ng);
        releaseDirectNativeWeatherCloudsAuxResourcesLocked();
        releaseDirectNativeWeatherPrecipAuxResourcesLocked();
        ng.weatherShelterLastUpdateFrame = 0u;
        ng.lastBoundWeatherShelterDepth = nullptr;
        ng.lastBoundWeatherShelterHeap = nullptr;
        releasePso(ng.screenShadowPso);
        releaseRs(ng.screenShadowRootSig);
        if (ng.screenShadowMaskTex) { ng.screenShadowMaskTex->Release(); ng.screenShadowMaskTex = nullptr; }
        for (U32 li = 0u; li < 2u; ++li)
        {
            if (ng.screenShadowLinDepthTex[li]) { ng.screenShadowLinDepthTex[li]->Release(); ng.screenShadowLinDepthTex[li] = nullptr; }
        }
        ng.screenShadowLinDepthPingPongIdx = 0u;
        ng.screenShadowLinDepthValid = false;
        ng.screenShadowMaskW = 0u;
        ng.screenShadowMaskH = 0u;
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.screenShadowCbUpload[i])
            {
                if (ng.screenShadowCbMapped[i]) { ng.screenShadowCbUpload[i]->Unmap(0u, nullptr); ng.screenShadowCbMapped[i] = nullptr; }
                ng.screenShadowCbUpload[i]->Release();
                ng.screenShadowCbUpload[i] = nullptr;
            }
        }
        ng.lastBoundScreenShadowMask = nullptr;
        ng.lastBoundScreenShadowMaskHeap = nullptr;
        ng.screenShadowInitFailed = false;
        if (ng.multiProbeRadCubeArrayD3D12) { ng.multiProbeRadCubeArrayD3D12->Release(); ng.multiProbeRadCubeArrayD3D12 = nullptr; }
        ng.multiProbeRadArrayDim = 0u;
        ng.multiProbeRadArrayMips = 0u;
        ng.multiProbeRadArrayFmt = DXGI_FORMAT_UNKNOWN;
        if (ng.multiProbeIrrCubeArrayD3D12) { ng.multiProbeIrrCubeArrayD3D12->Release(); ng.multiProbeIrrCubeArrayD3D12 = nullptr; }
        ng.multiProbeIrrArrayDim = 0u;
        ng.multiProbeIrrArrayMips = 0u;
        ng.multiProbeIrrArrayFmt = DXGI_FORMAT_UNKNOWN;
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.multiProbeMetaUpload[i])
            {
                if (ng.multiProbeMetaMapped[i]) { ng.multiProbeMetaUpload[i]->Unmap(0u, nullptr); ng.multiProbeMetaMapped[i] = nullptr; }
                ng.multiProbeMetaUpload[i]->Release();
                ng.multiProbeMetaUpload[i] = nullptr;
            }
        }
        ng.lastBoundMultiProbeArrayHeap = nullptr;
        ng.lastBoundMultiProbeMetaRes = nullptr;
        ng.lastBoundMultiProbeMetaHeap = nullptr;
        releasePso(ng.dxrCompositePso);
        releaseRs(ng.dxrCompositeRootSig);
        ng.dxrCompositeInitFailed = false;
        releasePso(ng.wboitResolvePso);
        releaseRs(ng.wboitResolveRootSig);
        if (ng.wboitRtvHeap) { ng.wboitRtvHeap->Release(); ng.wboitRtvHeap = nullptr; }
        ng.wboitRtvStride = 0u;
        ng.wboitInitFailed = false;
        releasePso(ng.ppllClearPso);
        releaseRs(ng.ppllClearRootSig);
        releasePso(ng.ppllResolvePso);
        releaseRs(ng.ppllResolveRootSig);
        ng.ppllInitFailed = false;
    ng.ppllFailedWidth = 0u;
    ng.ppllFailedHeight = 0u;
    ng.ppllFailedMaxNodes = 0u;
    ng.dxrRestirFailedWidth = 0u;
    ng.dxrRestirFailedHeight = 0u;
        ng.ppllHeadNeedsFullClear = true;
        releasePso(ng.dxrDenoiseResetIndirectPso);
        releasePso(ng.dxrDenoiseTemporalPso);
        releasePso(ng.dxrDenoiseAtrousPso);
        releasePso(ng.dxrDenoiseAtrousStep1LdsPso);
        releasePso(ng.dxrDenoiseAtrousStep2LdsPso);
        releasePso(ng.dxrDenoiseFastCopyPso);
        if (ng.dxrDenoiseDispatchCmdSig)
        {
            ng.dxrDenoiseDispatchCmdSig->Release();
            ng.dxrDenoiseDispatchCmdSig = nullptr;
        }
        releaseRs(ng.dxrDenoiseRootSig);
        ng.dxrDenoiseInitFailed = false;
        if (ng.dxrPreLitPhase1BCmdList)
        {
            ng.dxrPreLitPhase1BCmdList->Release();
            ng.dxrPreLitPhase1BCmdList = nullptr;
        }
        if (ng.dxrPrePostCmdList)
        {
            ng.dxrPrePostCmdList->Release();
            ng.dxrPrePostCmdList = nullptr;
        }
        if (ng.asyncEpilogueDirectBList)
        {
            ng.asyncEpilogueDirectBList->Release();
            ng.asyncEpilogueDirectBList = nullptr;
        }
        if (ng.uiOverlapDirectList)
        {
            ng.uiOverlapDirectList->Release();
            ng.uiOverlapDirectList = nullptr;
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.dxrPreLitPhase1BCmdAlloc[i])
            {
                ng.dxrPreLitPhase1BCmdAlloc[i]->Release();
                ng.dxrPreLitPhase1BCmdAlloc[i] = nullptr;
            }
            if (ng.dxrPrePostCmdAlloc[i])
            {
                ng.dxrPrePostCmdAlloc[i]->Release();
                ng.dxrPrePostCmdAlloc[i] = nullptr;
            }
            if (ng.asyncEpilogueDirectBAlloc[i])
            {
                ng.asyncEpilogueDirectBAlloc[i]->Release();
                ng.asyncEpilogueDirectBAlloc[i] = nullptr;
            }
            if (ng.uiOverlapDirectAlloc[i])
            {
                ng.uiOverlapDirectAlloc[i]->Release();
                ng.uiOverlapDirectAlloc[i] = nullptr;
            }
        }
        ng.deferredAsyncTexToSrvBarriers.clear();
        ng.submittedDxrStaticParts.clear();
        ng.submittedDxrStaticSnapshotEpoch = 0u;
        ng.submittedDxrSkinnedParts.clear();
        ng.submittedDxrSkinnedSliceKeys.clear();
        ng.submittedDxrSkinnedPoseHashes.clear();
        ng.submittedDxrProxySubMeta.clear();
        ng.submittedDxrProxySubExtras.clear();
        ng.submittedDxrSkinnedVbResource = nullptr;
        ng.submittedDxrRiggedIbResource = nullptr;
        ng.submittedDxrDynamicVbResource = nullptr;
        ng.submittedDxrDynamicIbResource = nullptr;

        if (ng.prepassRtvHeap) { ng.prepassRtvHeap->Release(); ng.prepassRtvHeap = nullptr; }
        ng.prepassRtvStride = 0u;
        ng.hasPrevCameraHistory = false;
        ng.prevWorldRegion = 0u;

        // Release Phase 11 Domain 1 Bindless + Two-Stage ExecuteIndirect + DXR InstanceMeta state
        releaseDirectNativeBindlessScenePsosLocked(ng, false);
        releasePso(ng.indirectClassifyStage1Pso);
        releasePso(ng.indirectClassifyStage2Pso);
        releasePso(ng.indirectBucketPrefixScanPso);
        releasePso(ng.indirectEmitOrderedPso);
        releaseRs(ng.indirectCullRootSig);
        releasePso(ng.scatterScenePso);
        releaseRs(ng.scatterSceneRootSig);
        ng.scatterPipelineInitFailed = false;
        if (ng.bindlessIndirectCmdSig)
        {
            ng.bindlessIndirectCmdSig->Release();
            ng.bindlessIndirectCmdSig = nullptr;
        }
        releaseRs(ng.bindlessSceneRootSig);
        if (ng.bindlessSamplerHeap)
        {
            ng.bindlessSamplerHeap->Release();
            ng.bindlessSamplerHeap = nullptr;
        }

        auto releaseMappedUpload = [](ID3D12Resource*& res, void*& mapped, U32& cap) noexcept {
            if (res)
            {
                if (mapped)
                {
                    res->Unmap(0u, nullptr);
                    mapped = nullptr;
                }
                res->Release();
                res = nullptr;
            }
            cap = 0u;
        };
        for (int i = 0; i < 3; ++i)
        {
            releaseMappedUpload(ng.bindlessPassCbUpload[i], ng.bindlessPassCbMapped[i], ng.bindlessPassCbCapBytes[i]);
            releaseMappedUpload(ng.furCombUpload[i], ng.furCombMapped[i], ng.furCombCapBytes[i]);
            ng.furCombBoundSrvBuf[i] = nullptr;
            ng.furCombBoundSrvElems[i] = 0u;
            ng.furCombBoundSrvHeap[i] = nullptr;
            releaseMappedUpload(ng.furCollapsedIbUpload[i], ng.furCollapsedIbMapped[i], ng.furCollapsedIbCapBytes[i]);
            releaseMappedUpload(ng.gpuDrawPacketUpload[i], ng.gpuDrawPacketUploadMapped[i], ng.gpuDrawPacketUploadCapBytes[i]);
            releaseMappedUpload(ng.staticCsmIndirectUpload[i], ng.staticCsmIndirectUploadMapped[i], ng.staticCsmIndirectUploadCapBytes[i]);
            releaseMappedUpload(ng.alphaIndirectArgsUpload[i], ng.alphaIndirectArgsUploadMapped[i], ng.alphaIndirectArgsUploadCapBytes[i]);
            releaseMappedUpload(ng.gpuCullBoundsUpload[i], ng.gpuCullBoundsUploadMapped[i], ng.gpuCullBoundsUploadCapBytes[i]);
            releaseMappedUpload(ng.gpuSceneDirtyPktUpload[i], ng.gpuSceneDirtyPktMapped[i], ng.gpuSceneDirtyPktCapBytes[i]);
            releaseMappedUpload(ng.gpuSceneDirtyBoundsUpload[i], ng.gpuSceneDirtyBoundsMapped[i], ng.gpuSceneDirtyBoundsCapBytes[i]);
            releaseMappedUpload(ng.gpuSceneDirtyLodUpload[i], ng.gpuSceneDirtyLodMapped[i], ng.gpuSceneDirtyLodCapBytes[i]);
            releaseMappedUpload(ng.gpuSceneOrderedSlotsUpload[i], ng.gpuSceneOrderedSlotsMapped[i], ng.gpuSceneOrderedSlotsCapBytes[i]);
            releaseMappedUpload(ng.dxrInstanceMetaUpload[i], ng.dxrInstanceMetaMapped[i], ng.dxrInstanceMetaCapBytes[i]);
            releaseMappedUpload(ng.impostorBakePacketUpload[i], ng.impostorBakePacketMapped[i], ng.impostorBakePacketCapBytes[i]);
            releaseMappedUpload(ng.impostorBakePassCbUpload[i], ng.impostorBakePassCbMapped[i], ng.impostorBakePassCbCapBytes[i]);
            releaseMappedUpload(ng.impostorBakeDynVbUpload[i], ng.impostorBakeDynVbMapped[i], ng.impostorBakeDynVbCapBytes[i]);
            releaseMappedUpload(ng.impostorBakeDynIbUpload[i], ng.impostorBakeDynIbMapped[i], ng.impostorBakeDynIbCapBytes[i]);
            releaseMappedUpload(ng.impostorBillboardInstUpload[i], ng.impostorBillboardInstMapped[i], ng.impostorBillboardInstCapBytes[i]);
            releaseMappedUpload(ng.punctualLightsUpload[i], ng.punctualLightsMapped[i], ng.punctualLightsCapBytes[i]);
            releaseMappedUpload(ng.terrainRegionsUpload[i], ng.terrainRegionsMapped[i], ng.terrainRegionsCapBytes[i]);
            releaseMappedUpload(ng.waterExclusionVbUpload[i], ng.waterExclusionVbMapped[i], ng.waterExclusionVbCapBytes[i]);
            releaseMappedUpload(ng.waterExclusionIbUpload[i], ng.waterExclusionIbMapped[i], ng.waterExclusionIbCapBytes[i]);
            releaseMappedUpload(ng.selectionMeshVbUpload[i], ng.selectionMeshVbMapped[i], ng.selectionMeshVbCapBytes[i]);
            releaseMappedUpload(ng.selectionMeshIbUpload[i], ng.selectionMeshIbMapped[i], ng.selectionMeshIbCapBytes[i]);
            releaseMappedUpload(ng.selectionHudVbUpload[i], ng.selectionHudVbMapped[i], ng.selectionHudVbCapBytes[i]);
            releaseRes(ng.clusterGridDefault[i]);
            releaseRes(ng.clusterIndexDefault[i]);
            releaseRes(ng.clusterStatsDefault[i]);
            releaseRes(ng.clusterStatsReadback[i]);
            ng.clusterDataState[i] = D3D12_RESOURCE_STATE_COMMON;
            ng.clusterStatsState[i] = D3D12_RESOURCE_STATE_COMMON;
            ng.clusterStatsSlotFenceValues[i] = 0u;
            ng.boundResolveWorldDepthTex[i] = nullptr;
            ng.dxrInstanceCountSlot[i] = 0u;
            ng.dxrSlotInvViewProj[i] = {};
            ng.dxrSlotViewProj[i] = {};
            ng.bindlessSamplerBankMipBias[i] = 0.0f;
        }
        releaseRes(ng.clusterStatsZeroUpload);
        releasePso(ng.clusterBuildPso);
        releaseRs(ng.clusterBuildRootSig);
        ng.clusterPsoInitFailed = false;
        ng.wave3cClusteredActiveLastFrame.store(0u, std::memory_order_relaxed);
        ng.wave3cSpecularAaActiveLastFrame.store(0u, std::memory_order_relaxed);
        ng.wave3cClusterNonEmptyLastFrame.store(0u, std::memory_order_relaxed);
        ng.wave3cClusterTotalRefsLastFrame.store(0u, std::memory_order_relaxed);
        ng.wave3cClusterMaxPerClusterLastFrame.store(0u, std::memory_order_relaxed);
        releasePso(ng.fallbackAlphaAdditiveSrcAlphaPso);
        releasePso(ng.fallbackAlphaAdditiveOneOnePso);
        releasePso(ng.fallbackAlphaModulatePso);
        releasePso(ng.waterExclusionPso);
        releasePso(ng.gtaoHorizonPso);
        releasePso(ng.gtaoBlurPso);
        if (ng.gtaoRootSig) { ng.gtaoRootSig->Release(); ng.gtaoRootSig = nullptr; }
        if (ng.gtaoRtvHeap) { ng.gtaoRtvHeap->Release(); ng.gtaoRtvHeap = nullptr; }
        ng.gtaoPsoInitFailed = false;
        releasePso(ng.resolveWorldDepthStdPso);
        releasePso(ng.resolveWorldDepthRevPso);
        if (ng.resolveWorldDepthRootSig) { ng.resolveWorldDepthRootSig->Release(); ng.resolveWorldDepthRootSig = nullptr; }
        ng.resolveWorldDepthPsoInitFailed = false;
        releasePso(ng.skyVelocityPso);
        if (ng.skyVelocityRootSig) { ng.skyVelocityRootSig->Release(); ng.skyVelocityRootSig = nullptr; }
        ng.skyVelocityPsoInitFailed = false;
        releasePso(ng.meshOutlineWorldStdPso);
        releasePso(ng.meshOutlineWorldRevPso);
        releasePso(ng.meshOutlineHudPso);
        if (ng.meshOutlineRootSig) { ng.meshOutlineRootSig->Release(); ng.meshOutlineRootSig = nullptr; }
        ng.meshOutlinePsoInitFailed = false;
        if (ng.waterExclusionRtvHeap) { ng.waterExclusionRtvHeap->Release(); ng.waterExclusionRtvHeap = nullptr; }
        if (ng.planarMirrorRtvHeap) { ng.planarMirrorRtvHeap->Release(); ng.planarMirrorRtvHeap = nullptr; }
        if (ng.planarMirrorDsvHeap) { ng.planarMirrorDsvHeap->Release(); ng.planarMirrorDsvHeap = nullptr; }
        if (ng.projectorShadowDepthD3D12) { ng.projectorShadowDepthD3D12->Release(); ng.projectorShadowDepthD3D12 = nullptr; }
        if (ng.projectorShadowDsvHeap) { ng.projectorShadowDsvHeap->Release(); ng.projectorShadowDsvHeap = nullptr; }
        ng.lastBoundProjectorShadowSrvHeap = nullptr;
        sStaticProjectorShadowCache.release();
        releaseMultiProbesLocked();
        probeFade().release();
        ng.activeDlssMipBias.store(0.0f, std::memory_order_relaxed);
        ng.activeSamplerBankIndex.store(0u, std::memory_order_relaxed);
        ng.activeSamplerBankGpuHandlePtr.store(0u, std::memory_order_relaxed);

        if (ng.impostorBakeDsvHeap)
        {
            ng.impostorBakeDsvHeap->Release();
            ng.impostorBakeDsvHeap = nullptr;
        }
        if (ng.impostorBakeRtvHeap)
        {
            ng.impostorBakeRtvHeap->Release();
            ng.impostorBakeRtvHeap = nullptr;
        }
        releaseRes(ng.impostorBakeDepthD3D12);
        releaseRes(ng.impostorBakeScratchNormalD3D12);
        releaseRes(ng.impostorBakeScratchAlbedoD3D12);
        releaseRes(ng.impostorNormalAtlasD3D12);
        releaseRes(ng.impostorAlbedoAtlasD3D12);
        for (auto*& h : ng.impostorNormalSliceHeaps)
        {
            if (h) { h->Release(); h = nullptr; }
        }
        for (auto*& h : ng.impostorAlbedoSliceHeaps)
        {
            if (h) { h->Release(); h = nullptr; }
        }
        if (ng.reservedTileMapSyncFence)
        {
            ng.reservedTileMapSyncFence->Release();
            ng.reservedTileMapSyncFence = nullptr;
        }
        ng.reservedTileMapSyncFenceValue = 0u;
        ng.impostorAtlasAlbedoLayout = {};
        ng.impostorAtlasNormalLayout = {};
        ng.impostorAtlasAllocatedSlices = 0u;
        ng.impostorAtlasGrowFailBackoffUntilFrame = 0u;
        ng.impostorAtlasGrowFailLastLogFrame = 0u;
        ng.impostorAtlasIsTiled = false;
        firedodo_d3d12_tiled_impostor_atlas::sTiledImpostorAtlasTelemetry.tiledActive.store(
            0u, std::memory_order_relaxed);
        ng.impostorAtlasInSrvState = false;
        ng.impostorAtlasSrvsBound = false;
        ng.impostorPsoInitFailed = false;
        ng.impostorBakesLastFrame.store(0u, std::memory_order_relaxed);
        ng.impostorSoftAlphaDrawsBakedLastFrame.store(0u, std::memory_order_relaxed);
        ng.impostorBillboardsDrawnLastFrame.store(0u, std::memory_order_relaxed);
        ng.impostorShadowBillboardsDrawnLastFrame.store(0u, std::memory_order_relaxed);
        ng.uiReversePainterDemotionsLastFrame.store(0u, std::memory_order_relaxed);
        sLastImpostorActiveFrameSerial = 0u;
        resetAllImpostorSlotEpochs();

        releaseRes(ng.gpuDrawPacketDefault);
        ng.gpuDrawPacketDefaultCapBytes = 0u;
        ng.gpuDrawPacketDefaultInSrvState = false;
        releaseRes(ng.gpuCullBoundsDefault);
        ng.gpuCullBoundsDefaultCapBytes = 0u;
        ng.gpuCullBoundsDefaultInSrvState = false;
        releaseRes(ng.gpuSceneDrawPacketsDefault);
        ng.gpuSceneDrawPacketsCapSlots = 0u;
        ng.gpuSceneDrawPacketsInSrvState = false;
        releaseRes(ng.gpuSceneCullBoundsDefault);
        ng.gpuSceneCullBoundsCapSlots = 0u;
        ng.gpuSceneCullBoundsInSrvState = false;
        releaseRes(ng.gpuSceneLodTableDefault);
        ng.gpuSceneLodTableCapSlots = 0u;
        ng.gpuSceneLodTableInSrvState = false;
        ng.persistentSceneAllocator.resetAll();
        ng.lastPersistentDirtyPackets = 0u;
        ng.lastPersistentDirtyBounds = 0u;
        ng.lastPersistentDirtyLods = 0u;
        ng.lastPersistentDirtyBytes = 0u;
        releaseRes(ng.indirectVisFlagsDefault[0]);
        releaseRes(ng.indirectVisFlagsDefault[1]);
        ng.indirectVisFlagsCapDraws = 0u;
        ng.indirectVisFlagsInSrvState[0] = false;
        ng.indirectVisFlagsInSrvState[1] = false;
        releaseRes(ng.indirectGroupCountsDefault);
        releaseRes(ng.indirectGroupOffsetsDefault);
        ng.indirectGroupCapGroups = 0u;
        ng.indirectGroupCountsInSrvState = false;
        ng.indirectGroupOffsetsInSrvState = false;
        releaseRes(ng.indirectBucketCountsDefault);
        ng.indirectBucketCountsInArgState = false;
        releaseRes(ng.indirectArgsDefault);
        ng.indirectArgsMaxDrawsPerBucket = 0u;
        ng.indirectArgsInArgState = false;
        releaseRes(ng.alphaIndirectArgsDefault);
        ng.alphaIndirectArgsDefaultCapBytes = 0u;
        ng.vrsSupportChecked = false;
        ng.vrsSupported = false;
        ng.vrsCheckedDevice = nullptr;
        ng.prevHiZPyramidValid = false;
        ng.indirectBoundHiZPyramid = nullptr;
        ng.bindlessHardwareChecked = false;
        ng.bindlessHardwareSupported = false;
        ng.bindlessPipelineInitFailed = false;
        ng.indirectPipelineInitFailed = false;
        ng.bindlessCheckedDevice = nullptr;
        ng.phase11BindlessActive.store(0u, std::memory_order_relaxed);
        ng.phase11IndirectActive.store(0u, std::memory_order_relaxed);
        ng.phase11IndirectBucketsDrawn.store(0u, std::memory_order_relaxed);

        {
            std::lock_guard<std::mutex> plock(ng.packetMutex);
            std::vector<GpuRiggedBindVertex64>().swap(ng.stagedDeltaBindVerts);
            std::vector<std::uint32_t>().swap(ng.stagedDeltaRiggedIndices);
            std::vector<GpuSkinJob32>().swap(ng.stagedSkinJobs);
            std::vector<float>().swap(ng.stagedCurrBonePaletteFloat4);
            std::vector<float>().swap(ng.stagedPrevBonePaletteFloat4);
            std::vector<float>().swap(ng.stagedPrevDrawWorldMatrices16f);
            ng.stagedTotalBindVerts = 0u;
            ng.stagedTotalRiggedIndices = 0u;
            ng.stagedTotalSkinnedOutputVerts = 0u;
            ng.stagedPrevDrawWorldMatrixCount = 0u;
            ng.stagedSkinPacketSerial = 0u;
            ng.hasPublishedSkinPacket = false;
        }
        resetGpuSkinStagingScratch();
    }

    bool drainDirectNativeQueueLocked(FiredodoD3D12NativeCutoverState& st,
        const char* phase, bool allowRemovedDevice) noexcept
    {
        if (st.directPresentSubmissionUnfenced && (!st.directPresentQueue || !st.directPresentFence) &&
            !isNativeD3D12DeviceRemoved(st.directPresentDevice, st.directPresentFence)) return false;
        const bool copyRetired = drainDirectNativeAsyncCopyQueueLocked(st, phase, allowRemovedDevice);
        const bool bcnRetired = drainDirectNativeGpuBcnQueueLocked(st, phase, allowRemovedDevice);
        const bool sceneComputeRetired = drainDirectNativeSceneComputeQueueLocked(st, phase, allowRemovedDevice);
        const bool retired = drainNativeD3D12Queue(st.directPresentDevice, st.directPresentQueue,
            st.directPresentFence, st.directPresentFenceEvent, st.directPresentFenceValue,
            phase, allowRemovedDevice);
        if (retired && copyRetired && bcnRetired && sceneComputeRetired) st.directPresentSubmissionUnfenced = false;
        return retired && copyRetired && bcnRetired && sceneComputeRetired;
    }

    bool resetDirectNativeCommandListLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept
    {
        if (slot >= 3u || !st.directPresentDevice || !st.directPresentQueue ||
            !st.directPresentFence || !st.directPresentCmdAlloc[slot] ||
            isNativeD3D12DeviceRemoved(st.directPresentDevice, st.directPresentFence) ||
            st.directPresentFenceValue >= UINT64_MAX - 1u) return false;
        // The caller retired this allocator's slot before the first Reset.
        ID3D12CommandAllocator* alloc = st.directPresentCmdAlloc[slot];
        const HRESULT allocHr = alloc->Reset();
        HRESULT listHr = E_FAIL;
        if (SUCCEEDED(allocHr) && st.directPresentCmdList)
        {
            listHr = st.directPresentCmdList->Reset(alloc, nullptr);
            if (SUCCEEDED(listHr))
            {
                sDirectNativeCmdListOpen = true;
                return true;
            }
        }
        sDirectNativeCmdListOpen = false;

        auto logRecovery = [&](const char* result, HRESULT hr) noexcept {
            static LLFrameTimer recoveryReportTimer;
            static bool recoveryReported = false;
            if (!recoveryReported || recoveryReportTimer.getElapsedTimeF32() >= 10.f)
            {
                recoveryReported = true;
                recoveryReportTimer.reset();
                LL_WARNS("Firedodo") << "[D3D12CommandListRecovery] slot=" << slot
                    << " result=" << result << " hr=" << hr
                    << " allocResetHr=" << allocHr << " listResetHr=" << listHr
                    << " fenceValue=" << st.directPresentFenceValue << LL_ENDL;
            }
        };
        // A list whose Close failed cannot be Reset again. Retire every prior
        // queue use before replacing the shared list, retaining owners on failure.
        if (!drainDirectNativeQueueLocked(st, "command-list-reset-recovery", false))
        {
            // The reserved recovery value may lack an accepted Signal. Retry
            // a fresh tail before any later snapshot waits on that value.
            st.directPresentSubmissionUnfenced = true;
            logRecovery("drain-blocked", E_FAIL);
            return false;
        }
        if (st.directPresentFenceValue >= UINT64_MAX - 1u)
        {
            logRecovery("fence-value-exhausted", E_FAIL);
            return false;
        }
        if (st.directPresentCmdList)
        {
            st.directPresentCmdList->Release();
            st.directPresentCmdList = nullptr;
        }
        const HRESULT retryAllocHr = alloc->Reset();
        if (FAILED(retryAllocHr))
        {
            logRecovery("allocator-reset-failed", retryAllocHr);
            return false;
        }
        ID3D12GraphicsCommandList* freshList = nullptr;
        const HRESULT createHr = st.directPresentDevice->CreateCommandList(
            0u, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr,
            __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(&freshList));
        if (FAILED(createHr) || !freshList)
        {
            if (freshList) freshList->Release();
            logRecovery("create-failed", createHr);
            return false;
        }
        // CreateCommandList returns a list already open for recording.
        st.directPresentCmdList = freshList;
        sDirectNativeCmdListOpen = true;
        logRecovery("recovered", S_OK);
        return true;
    }

    namespace
    {
        thread_local DeferredReleaseTiming tDeferredReleaseTiming{};

        // Round 39: an arena buffer goes to the buffer factory's spares, any other buffer of at
        // least kDeferredReleaseWorkerMinBytes to its worker. false = release obj here.
        bool handOffRetiredBuffer(
            FiredodoD3D12NativeCutoverState& st,
            const D3D12DeferredReleaseEntry& entry,
            IUnknown* obj,
            DeferredReleaseTiming& timing) noexcept
        {
            namespace bf = firedodo_d3d12_buffer_factory;
            if (!entry.arenaBuffer &&
                (entry.worldTextureAllocationBytes != 0u || entry.estimatedBytes < kDeferredReleaseWorkerMinBytes))
            {
                return false;
            }
            ID3D12Resource* res = nullptr;
            if (FAILED(obj->QueryInterface(__uuidof(ID3D12Resource), reinterpret_cast<void**>(&res))) || !res)
            {
                return false;
            }
            const D3D12_RESOURCE_DESC desc = res->GetDesc();
            if (entry.arenaBuffer && bf::offerSpare(st.directPresentDevice, res))
            {
                obj->Release(); // the spare keeps the reference QueryInterface added
                ++timing.toSpares;
                return true;
            }
            res->Release();
            if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && desc.Width >= kDeferredReleaseWorkerMinBytes &&
                bf::releaseOnWorker(obj, desc.Width))
            {
                ++timing.toWorker;
                return true;
            }
            return false;
        }

        // Round 45: offload committed buffers >= 64 KB (e.g. 0.3-0.5 MB staging/upload buffers
        // that blocked the render thread for 120-147 ms in WDDM locks in R44) to the buffer
        // factory worker, while leaving world-slab textures and tiny objects untouched.
        constexpr U64 kSmallBufferWorkerMinBytes = 64ull * 1024ull;

        bool handOffSmallBufferToWorker(
            const D3D12DeferredReleaseEntry& entry,
            IUnknown* obj,
            DeferredReleaseTiming& timing) noexcept
        {
            namespace bf = firedodo_d3d12_buffer_factory;
            if (entry.worldTextureAllocationBytes != 0u || entry.estimatedBytes < kSmallBufferWorkerMinBytes)
            {
                return false;
            }
            ID3D12Resource* res = nullptr;
            if (FAILED(obj->QueryInterface(__uuidof(ID3D12Resource), reinterpret_cast<void**>(&res))) || !res)
            {
                return false;
            }
            const D3D12_RESOURCE_DESC desc = res->GetDesc();
            res->Release();
            if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER &&
                desc.Width >= kSmallBufferWorkerMinBytes &&
                bf::releaseOnWorker(obj, desc.Width))
            {
                ++timing.toWorker;
                return true;
            }
            return false;
        }

        // Paket C: ReservedArena trimmed tile heaps (16-32 MB) and empty TextureSlab heaps (64 MB)
        // are ID3D12Heap objects (not ID3D12Resource), so they previously bypassed both buffer
        // hand-offs and blocked the render thread for up to 73 ms in WDDM teardown.
        bool handOffRetiredHeapToWorker(
            const D3D12DeferredReleaseEntry& entry,
            IUnknown* obj,
            DeferredReleaseTiming& timing) noexcept
        {
            namespace bf = firedodo_d3d12_buffer_factory;
            if (entry.worldTextureAllocationBytes != 0u || entry.estimatedBytes < kSmallBufferWorkerMinBytes)
            {
                return false;
            }
            ID3D12Heap* heap = nullptr;
            if (FAILED(obj->QueryInterface(__uuidof(ID3D12Heap), reinterpret_cast<void**>(&heap))) || !heap)
            {
                return false;
            }
            const D3D12_HEAP_DESC hdesc = heap->GetDesc();
            heap->Release();
            const U64 heapBytes = std::max<U64>(hdesc.SizeInBytes, entry.estimatedBytes);
            if (heapBytes >= kSmallBufferWorkerMinBytes && bf::releaseOnWorker(obj, heapBytes))
            {
                ++timing.toWorker;
                return true;
            }
            return false;
        }
    } // namespace

    DeferredReleaseTiming takeDeferredReleaseTiming() noexcept
    {
        const DeferredReleaseTiming taken = tDeferredReleaseTiming;
        tDeferredReleaseTiming = DeferredReleaseTiming{};
        return taken;
    }

    void retireDirectNativeDeferredResourcesLocked(
        FiredodoD3D12NativeCutoverState& st, U64 completedFenceVal) noexcept
    {
        drainExternalDeferredReleasesLocked(st);
        if (completedFenceVal == UINT64_MAX) return;
        bool releasedAny = false;
        if (!st.deferredReleaseQueue.empty())
        {
            DeferredReleaseTiming& timing = tDeferredReleaseTiming;
            const auto tLoop = std::chrono::steady_clock::now();
            std::size_t writeIdx = 0u;
            for (std::size_t i = 0u; i < st.deferredReleaseQueue.size(); ++i)
            {
                auto& entry = st.deferredReleaseQueue[i];
                if (entry.resource && entry.retireFenceValue <= completedFenceVal)
                {
                    st.lastMemoryStats.totalBytesReleased += entry.estimatedBytes;
                    ++st.lastMemoryStats.totalResourcesReleased;
                    IUnknown* const obj = entry.resource;
                    entry.resource = nullptr;
                    releasedAny = true;
                    if (handOffRetiredBuffer(st, entry, obj, timing)) continue; // Round 39
                    if (handOffSmallBufferToWorker(entry, obj, timing)) continue; // Round 45
                    if (handOffRetiredHeapToWorker(entry, obj, timing)) continue; // Paket C
                    const auto tRelease = std::chrono::steady_clock::now();
                    obj->Release();
                    const double releaseMs =
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tRelease).count();
                    ++timing.released;
                    if (releaseMs > timing.maxMs)
                    {
                        timing.maxMs = releaseMs;
                        timing.maxBytes = entry.estimatedBytes;
                    }
                }
                else if (entry.resource)
                {
                    st.deferredReleaseQueue[writeIdx++] = entry;
                }
            }
            st.deferredReleaseQueue.resize(writeIdx);
            timing.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tLoop).count();
        }
        if (releasedAny)
        {
            textureSlabAllocator().reapEmptySlabs(1u);
        }
    }

    bool releaseDirectNativePresentTargetLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        stopAndJoinLoginWarmupWorker();
        if (!drainDirectNativeQueueLocked(st, "core-release", true)) return false;
        firedodoShutdownDriverPsoLibrary();
        {
            std::lock_guard<std::mutex> extLock(sExternalDeferredReleaseMutex);
            sNativeDeviceLiveForDeferredRelease.store(false, std::memory_order_release);
        }
        drainExternalDeferredReleasesLocked(st);
        sAsyncWorldTexGlobalEpoch.fetch_add(1u, std::memory_order_acq_rel);
        clearPendingGpuBcnQueue();
        sDirectNativeCmdListOpen = false;
        sWorldTexUploadIdleFrames = {};
        sWorldDynVbIdleFrames = {};
        sWorldDynIbIdleFrames = {};
        sLastObservedWorldRegion = 0u;
        sHasObservedWorldCameraOrigin = false;
        sLastObservedWorldStarted = false;
        markAllMasterSrvSlotsFullSyncLocked();
        sStaticShadowCache.release();
        sStaticProjectorShadowCache.release();
        sStaticCasterMotionTracker.clear();
        st.directPresentCsmStaticShadowCacheD3D12 = nullptr;
        st.csmStaticCacheCascades = {};
        st.lastCsmStaticCacheHitMask = 0u;
        sPbrBrdfLut = {};
        nativeWorldPostEngine().release();
        releaseDirectNativeNextGenAllLocked(st);
        clearNativeCpuPeakWindowLocked();
        resetFramePacing300TrackerLocked();
        sWorldTextureMipCohortUploadFrame.fill(0u);
        sWorldTextureMipCohortCooldowns = {};
        sWorldTextureMipCohortCooldownCursor = 0u;
        sWorldTextureMipCohortLastNominationBytes = 0u;
        sWorldTextureMipCohortFence = 0u;
        sPendingDebugTextAtlas.reset();
        sDebugTextAtlasFrames = {};
        sDebugTextAtlasSamplePipeline = {};
        sWorldBudgetEvictionHistory.clearPending();
        sWorldBudgetSweepNextSlot = kDirectNativeWorldTexSlotCount;
        sWorldBudgetSweepLastSerial = UINT64_MAX;
        // The probe producer submits to this same queue. Its captures and all
        // sampled frame leases are retired by the queue tail above.
        st.directPresentLocalProbeFrames = {};
        st.directPresentLocalProbe.reset();
        st.localProbePendingScene.reset();
        st.localProbeCaptureRequested.store(false, std::memory_order_relaxed);
        if (st.directPresentCmdList)
        {
            st.directPresentCmdList->Release();
            st.directPresentCmdList = nullptr;
        }
        for (int i = 0; i < 3; ++i)
        {
            st.directPresentSlotFenceValues[i] = 0u;
            st.vertexUploadLowDemandFrames[i] = 0u;
            st.indexUploadLowDemandFrames[i] = 0u;
            for (U32 wk = 0u; wk < FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists; ++wk)
            {
                if (st.directPresentWorkerCmdList[i][wk])
                {
                    st.directPresentWorkerCmdList[i][wk]->Release();
                    st.directPresentWorkerCmdList[i][wk] = nullptr;
                }
                if (st.directPresentWorkerCmdAlloc[i][wk])
                {
                    st.directPresentWorkerCmdAlloc[i][wk]->Release();
                    st.directPresentWorkerCmdAlloc[i][wk] = nullptr;
                }
            }
            if (st.directPresentCmdAlloc[i])
            {
                st.directPresentCmdAlloc[i]->Release();
                st.directPresentCmdAlloc[i] = nullptr;
            }
            if (st.directPresentFrameCbvUpload[i])
            {
                if (st.directPresentFrameCbvMapped[i])
                {
                    st.directPresentFrameCbvUpload[i]->Unmap(0u, nullptr);
                    st.directPresentFrameCbvMapped[i] = nullptr;
                }
                st.directPresentFrameCbvUpload[i]->Release();
                st.directPresentFrameCbvUpload[i] = nullptr;
                st.directPresentFrameCbvUploadCapBytes[i] = 0u;
            }
            if (st.directPresentPbrRoleUvUpload[i])
            {
                if (st.directPresentPbrRoleUvMapped[i])
                {
                    st.directPresentPbrRoleUvUpload[i]->Unmap(0u, nullptr);
                    st.directPresentPbrRoleUvMapped[i] = nullptr;
                }
                st.directPresentPbrRoleUvUpload[i]->Release();
                st.directPresentPbrRoleUvUpload[i] = nullptr;
                st.directPresentPbrRoleUvUploadCapBytes[i] = 0u;
            }
            if (st.directPresentVertexUpload[i])
            {
                if (st.directPresentVertexMapped[i])
                {
                    st.directPresentVertexUpload[i]->Unmap(0u, nullptr);
                    st.directPresentVertexMapped[i] = nullptr;
                }
                st.directPresentVertexUpload[i]->Release();
                st.directPresentVertexUpload[i] = nullptr;
                st.directPresentVertexUploadCapBytes[i] = 0u;
            }
            if (st.directPresentIndexUpload[i])
            {
                if (st.directPresentIndexMapped[i])
                {
                    st.directPresentIndexUpload[i]->Unmap(0u, nullptr);
                    st.directPresentIndexMapped[i] = nullptr;
                }
                st.directPresentIndexUpload[i]->Release();
                st.directPresentIndexUpload[i] = nullptr;
                st.directPresentIndexUploadCapBytes[i] = 0u;
            }
            if (st.directPresentSelectionUpload[i])
            {
                if (st.directPresentSelectionMapped[i])
                {
                    st.directPresentSelectionUpload[i]->Unmap(0u, nullptr);
                    st.directPresentSelectionMapped[i] = nullptr;
                }
                st.directPresentSelectionUpload[i]->Release();
                st.directPresentSelectionUpload[i] = nullptr;
                st.directPresentSelectionUploadCapBytes[i] = 0u;
            }
            if (st.directPresentUiVertexUpload[i])
            {
                if (st.directPresentUiVertexMapped[i])
                {
                    st.directPresentUiVertexUpload[i]->Unmap(0u, nullptr);
                    st.directPresentUiVertexMapped[i] = nullptr;
                }
                st.directPresentUiVertexUpload[i]->Release();
                st.directPresentUiVertexUpload[i] = nullptr;
                st.directPresentUiVertexUploadCapBytes[i] = 0u;
            }
            if (st.directPresentTexUploadArena[i])
            {
                if (st.directPresentTexUploadArenaMapped[i])
                {
                    st.directPresentTexUploadArena[i]->Unmap(0u, nullptr);
                    st.directPresentTexUploadArenaMapped[i] = nullptr;
                }
                st.directPresentTexUploadArena[i]->Release();
                st.directPresentTexUploadArena[i] = nullptr;
                st.directPresentTexUploadArenaCapBytes[i] = 0u;
            }
            if (st.directPresentStaticDeltaUpload[i])
            {
                if (st.directPresentStaticDeltaUploadMapped[i])
                {
                    st.directPresentStaticDeltaUpload[i]->Unmap(0u, nullptr);
                    st.directPresentStaticDeltaUploadMapped[i] = nullptr;
                }
                st.directPresentStaticDeltaUpload[i]->Release();
                st.directPresentStaticDeltaUpload[i] = nullptr;
                st.directPresentStaticDeltaUploadCapBytes[i] = 0u;
            }
            if (st.directPresentRegionWaterUpload[i])
            {
                if (st.directPresentRegionWaterMapped[i])
                {
                    st.directPresentRegionWaterUpload[i]->Unmap(0u, nullptr);
                    st.directPresentRegionWaterMapped[i] = nullptr;
                }
                st.directPresentRegionWaterUpload[i]->Release();
                st.directPresentRegionWaterUpload[i] = nullptr;
                st.directPresentRegionWaterUploadCapBytes[i] = 0u;
            }
            if (st.directPresentDrawTexMatrixUpload[i])
            {
                if (st.directPresentDrawTexMatrixMapped[i])
                {
                    st.directPresentDrawTexMatrixUpload[i]->Unmap(0u, nullptr);
                    st.directPresentDrawTexMatrixMapped[i] = nullptr;
                }
                st.directPresentDrawTexMatrixUpload[i]->Release();
                st.directPresentDrawTexMatrixUpload[i] = nullptr;
                st.directPresentDrawTexMatrixUploadCapBytes[i] = 0u;
            }
        }
        for (int ti = 0; ti < 4; ++ti)
        {
            if (st.directPresentDefaultTexD3D12[ti])
            {
                st.directPresentDefaultTexD3D12[ti]->Release();
                st.directPresentDefaultTexD3D12[ti] = nullptr;
            }
            if (st.directPresentDefaultTexUpload[ti])
            {
                st.directPresentDefaultTexUpload[ti]->Release();
                st.directPresentDefaultTexUpload[ti] = nullptr;
            }
        }
        for (auto& entry : st.deferredReleaseQueue)
        {
            if (entry.resource)
            {
                st.lastMemoryStats.totalBytesReleased += entry.estimatedBytes;
                ++st.lastMemoryStats.totalResourcesReleased;
                entry.resource->Release();
                entry.resource = nullptr;
            }
        }
        st.deferredReleaseQueue.clear();
        {
            firedodo_d3d12_reserved_arena::shutdownSpareHeapPool();
            auto& ngStat = nextGenState();
            if (ngStat.reservedStaticVb.active())
            {
                st.directPresentStaticVertexDefault = nullptr;
                ngStat.reservedStaticVb.releaseAllImmediate();
            }
            if (ngStat.reservedStaticIb.active())
            {
                st.directPresentStaticIndexDefault = nullptr;
                ngStat.reservedStaticIb.releaseAllImmediate();
            }
            if (ngStat.reservedStaticPosVb.active())
            {
                ngStat.directPresentStaticPosVertexDefault = nullptr;
                ngStat.reservedStaticPosVb.releaseAllImmediate();
            }
            else if (ngStat.directPresentStaticPosVertexDefault)
            {
                ngStat.directPresentStaticPosVertexDefault->Release();
                ngStat.directPresentStaticPosVertexDefault = nullptr;
            }
            ngStat.directPresentStaticPosVertexCapBytes = 0u;
            ngStat.reservedStaticVbInCommon = true;
            ngStat.reservedStaticIbInCommon = true;
            ngStat.reservedStaticPosVbInCommon = true;
        }
        if (st.directPresentStaticVertexDefault)
        {
            st.directPresentStaticVertexDefault->Release();
            st.directPresentStaticVertexDefault = nullptr;
        }
        st.directPresentStaticVertexCapBytes = 0u;
        if (st.directPresentStaticIndexDefault)
        {
            st.directPresentStaticIndexDefault->Release();
            st.directPresentStaticIndexDefault = nullptr;
        }
        st.directPresentStaticIndexCapBytes = 0u;
        std::vector<D3D12NativeSceneVertex>().swap(st.staticArenaDeltaVertices);
        std::vector<U32>().swap(st.staticArenaDeltaIndices);
        st.staticArenaTotalVerts = 0u;
        st.staticArenaTotalIndices = 0u;
        ++st.staticArenaGeneration;
        st.staticArenaUploadedGen = 0u;
        st.staticArenaGpuUploadedVerts = 0u;
        st.staticArenaGpuUploadedIndices = 0u;
        releaseRiggedCompactGpuTimestampsLocked(st);
        if (st.directPresentTimestampQueryHeap)
        {
            st.directPresentTimestampQueryHeap->Release();
            st.directPresentTimestampQueryHeap = nullptr;
        }
        if (st.directPresentTimestampReadback)
        {
            st.directPresentTimestampReadback->Release();
            st.directPresentTimestampReadback = nullptr;
        }
        if (st.directPresentPipeStatsQueryHeap)
        {
            st.directPresentPipeStatsQueryHeap->Release();
            st.directPresentPipeStatsQueryHeap = nullptr;
        }
        if (st.directPresentPipeStatsReadback)
        {
            st.directPresentPipeStatsReadback->Release();
            st.directPresentPipeStatsReadback = nullptr;
        }
        for (U32 psSlot = 0u; psSlot < 3u; ++psSlot)
        {
            st.directPresentPipeStatsWrittenMasks[psSlot].store(0u, std::memory_order_relaxed);
            st.directPresentPipeStatsResolvedMasks[psSlot] = 0u;
        }
        st.directPresentPipeStatsCaptureThisFrame = false;
        st.lastPipeStatsMask = 0u;
        st.directPresentTimestampValidMask = 0u;
        for (U32 tsSlot = 0u; tsSlot < 3u; ++tsSlot)
        {
            resetDirectNativeTimestampSlotMasks(st, tsSlot);
        }
        st.directPresentGpuTimestampFreq = 0u;
        {
            WorldTexRegistryLockGuard regLock(st);
            clearWorldTextureMipRestoreLocked();
            clearWorldTextureMipCohortCandidateLocked();
            clearWorldMediaLocked(st);
            st.hasWorldMediaSlots = false;
            st.worldMediaSlots.reset();
        }
        drainPendingWorldTexStagingLocked(st, UINT32_MAX, UINT64_MAX, 0.0, false);
        releaseNativeD3D12UiEngineGpuResources();
        std::vector<ID3D12Resource*> worldTexResourcesToRelease;
        worldTexResourcesToRelease.reserve(256u);
        {
            WorldTexRegistryLockGuard regLock(st);
            st.impostorBakeVertices.clear();
            st.impostorBakeIndices.clear();
            st.impostorBakeDraws.clear();
            st.impostorBakeJobs.clear();
            st.impostorBillboards.clear();
            st.proxyMaterialDraws.clear();
            st.proxyMaterialDrawsAnyTexMatrix = false;
            firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance().shutdown();
            st.punctualLights.clear();
            st.terrainRegions.clear();
            st.regionWaterEntries.clear();
            st.waterExclusionVertices.clear();
            st.waterExclusionIndices.clear();
            st.waterExclusionDraws.clear();
            st.multiProbeRequests.clear();
            st.directPresentWorldTexKeyToSlotIdx.clear();
            st.dirtyWorldTexSlotBits.fill(0u);
            st.occupiedWorldTexSlotBits.fill(0u);
            invalidateAllWorldTexResidencySnap();
            st.worldTexDemandCooldownUntilEpochByKey.clear();
            st.worldTexDemandEpochSerial = 0u;
            bumpWorldTexResidencyMutationEpoch();
            st.freeWorldTexSlots.clear();
            st.worldTexEvictCursor = 0u;
            st.nextFreeWorldTexSlotHint = 0u;
            sWorldTexHasAllocatableSlotAtomic.store(true, std::memory_order_relaxed);
            st.residentWorldTexGpuCount = 0u;
            st.residentWorldTexGpuBytes = 0u;
            st.worldTexResidencyPressure.store(false, std::memory_order_relaxed);
            sWorldTexPressureMaxDimAtomic.store(kDirectNativeWorldTexDim, std::memory_order_relaxed);
            sUnifiedVramGovernorAtomics.reset();
            sWorldTexEvictionRescueTracker.clear();
        sWorldTexEvictionProbationTracker.clear();
            FiredodoD3D12DiskBcnCache::instance().setPressureMaxDim(kDirectNativeWorldTexDim);
            st.worldTexLastSubmittedFrame.fill(0u);
            st.worldTexLastHudSubmittedFrame.fill(0u);
            st.worldTexUploadedFrame.fill(0u);
            st.worldTexFirstTrackedFrame = 0u;
            st.worldTexTrackedSubmissions = 0u;
            clearWorldTexRoles();
            FiredodoD3D12DiskBcnCache::instance().clearRuntimeHolds();
            st.staticVboSliceCacheEpoch.fetch_add(1u, std::memory_order_release);
            for (U32 wi = 0u; wi < kDirectNativeWorldTexSlotCount; ++wi)
            {
                if (st.directPresentWorldTexD3D12[wi])
                {
                    worldTexResourcesToRelease.push_back(st.directPresentWorldTexD3D12[wi]);
                    st.directPresentWorldTexD3D12[wi] = nullptr;
                }
                syncWorldTexGpuBc5BitLocked(wi, false);
                st.directPresentWorldTexAllocationBytes[wi] = 0u;
                st.directPresentWorldTexSubmittedExtent[wi] = 0u;
                st.directPresentWorldTexFirstResidentMip[wi] = 0u;
                bumpWorldTexSlotGenerationLocked(st, wi, st.directPresentWorldTexKey[wi]);
                st.directPresentWorldTexResourceInSrvState[wi] = false;
                if (st.directPresentWorldTexKey[wi] != 0u)
                {
                    if (!st.directPresentWorldTexCpuStaging[wi].empty())
                    {
                        st.directPresentWorldTexDirty[wi] = false;
                        markWorldTexSlotOccupiedLocked(st, wi);
                        markWorldTexSlotDirtyLocked(st, wi);
                        st.directPresentWorldTexKeyToSlotIdx[static_cast<std::uintptr_t>(st.directPresentWorldTexKey[wi])] = wi;
                        updateWorldTexStagedMirrorOnCommit(
                            0u,
                            st.directPresentWorldTexKey[wi],
                            st.directPresentWorldTexWidth[wi],
                            st.directPresentWorldTexHeight[wi],
                            st.directPresentWorldTexSrcExtent[wi],
                            static_cast<DXGI_FORMAT>(st.directPresentWorldTexFormat[wi]),
                            true,
                            st.directPresentWorldTexHasAlpha[wi],
                            (gpuMipFeedbackTable().hasSemiAlpha[wi].load(std::memory_order_acquire) != 0u) ||
                            st.directPresentWorldTexHasAlpha[wi]);
                    }
                    else
                    {
                        eraseWorldTexStagedMirrorKey(st.directPresentWorldTexKey[wi]);
                        st.directPresentWorldTexKey[wi] = 0u;
                        st.directPresentWorldTexKeyAtomic[wi].store(0u, std::memory_order_release);
                        st.directPresentWorldTexDirty[wi] = false;
                        st.directPresentWorldTexSrcExtent[wi] = 0u;
                        st.directPresentWorldTexSrcExtentAtomic[wi].store(0u, std::memory_order_release);
                        st.directPresentWorldTexWidth[wi] = 0u;
                        st.directPresentWorldTexHeight[wi] = 0u;
                        st.directPresentWorldTexFormat[wi] = 0u;
                        st.directPresentWorldTexMipCount[wi] = 0u;
                        st.directPresentWorldTexGpuBytes[wi] = 0u;
                        st.directPresentWorldTexHasAlpha[wi] = false;
                        st.directPresentWorldTexHasAlphaAtomic[wi].store(false, std::memory_order_release);
                        gpuMipFeedbackTable().hasSemiAlpha[wi].store(0u, std::memory_order_release);
                        st.directPresentWorldTexIsFullyTransparentAtomic[wi].store(false, std::memory_order_release);
                        clearWorldTexDemandTrackingSlot(st, wi);
                        st.directPresentWorldTexLru[wi] = 0u;
                    }
                }
                else
                {
                    st.directPresentWorldTexDirty[wi] = false;
                }
            }
            invalidateAllWorldTexResidencySnap();
            st.worldTexDemandCooldownUntilEpochByKey.clear();
            st.worldTexDemandEpochSerial = 0u;
            bumpWorldTexResidencyMutationEpoch();
            refreshDirtyWorldTexBacklogAtomicsLocked(st);
        }
        for (ID3D12Resource* res : worldTexResourcesToRelease)
        {
            if (res) res->Release();
        }
        textureSlabAllocator().releaseAllSlabs();
        st.directPresentDefaultTexUploadFence = 0u;
        st.directPresentDefaultTexUploaded = false;
        if (st.directPresentShadowPso)
        {
            st.directPresentShadowPso->Release();
            st.directPresentShadowPso = nullptr;
        }
        if (st.directPresentShadowAlphaMaskPso)
        {
            st.directPresentShadowAlphaMaskPso->Release();
            st.directPresentShadowAlphaMaskPso = nullptr;
        }
        if (st.directPresentSkyPso)
        {
            st.directPresentSkyPso->Release();
            st.directPresentSkyPso = nullptr;
        }
        if (st.directPresentLitMeshPso)
        {
            st.directPresentLitMeshPso->Release();
            st.directPresentLitMeshPso = nullptr;
        }
        if (st.directPresentSelectionOutlinePso)
        {
            st.directPresentSelectionOutlinePso->Release();
            st.directPresentSelectionOutlinePso = nullptr;
        }
        if (st.directPresentFaceSelectionPso)
        {
            st.directPresentFaceSelectionPso->Release();
            st.directPresentFaceSelectionPso = nullptr;
        }
        if (st.directPresentAlphaMaskPso)
        {
            st.directPresentAlphaMaskPso->Release();
            st.directPresentAlphaMaskPso = nullptr;
        }
        if (st.directPresentAlphaDepthPrepassPso)
        {
            st.directPresentAlphaDepthPrepassPso->Release();
            st.directPresentAlphaDepthPrepassPso = nullptr;
        }
        if (st.directPresentRiggedPbrGeometricAlphaPso)
        {
            st.directPresentRiggedPbrGeometricAlphaPso->Release();
            st.directPresentRiggedPbrGeometricAlphaPso = nullptr;
        }
        if (st.directPresentRiggedAlphaCorePso)
        {
            st.directPresentRiggedAlphaCorePso->Release();
            st.directPresentRiggedAlphaCorePso = nullptr;
        }
        if (st.directPresentRiggedAlphaFringePso)
        {
            st.directPresentRiggedAlphaFringePso->Release();
            st.directPresentRiggedAlphaFringePso = nullptr;
        }
        if (st.directPresentAlphaPso)
        {
            st.directPresentAlphaPso->Release();
            st.directPresentAlphaPso = nullptr;
        }
        if (st.directPresentPreWaterAlphaDepthPso)
        {
            st.directPresentPreWaterAlphaDepthPso->Release();
            st.directPresentPreWaterAlphaDepthPso = nullptr;
        }
        if (st.bindlessPreWaterAlphaDepthPso)
        {
            st.bindlessPreWaterAlphaDepthPso->Release();
            st.bindlessPreWaterAlphaDepthPso = nullptr;
        }
        if (st.waterOpaqueShoreDepthD3D12)
        {
            st.waterOpaqueShoreDepthD3D12->Release();
            st.waterOpaqueShoreDepthD3D12 = nullptr;
        }
        st.waterOpaqueShoreDepthWidth = 0u;
        st.waterOpaqueShoreDepthHeight = 0u;
        st.waterOpaqueShoreDepthValidThisFrame = false;
        {
            auto& ngRel = nextGenState();
            if (ngRel.waterOpaqueShoreDepthDsvHeap)
            {
                ngRel.waterOpaqueShoreDepthDsvHeap->Release();
                ngRel.waterOpaqueShoreDepthDsvHeap = nullptr;
            }
            if (ngRel.alphaOpticalDepthD3D12)
            {
                ngRel.alphaOpticalDepthD3D12->Release();
                ngRel.alphaOpticalDepthD3D12 = nullptr;
            }
            if (ngRel.rasterDiffAmbD3D12)
            {
                ngRel.rasterDiffAmbD3D12->Release();
                ngRel.rasterDiffAmbD3D12 = nullptr;
            }
            if (ngRel.rasterSpecIblD3D12)
            {
                ngRel.rasterSpecIblD3D12->Release();
                ngRel.rasterSpecIblD3D12 = nullptr;
            }
            if (ngRel.waterRtSurfD3D12)
            {
                ngRel.waterRtSurfD3D12->Release();
                ngRel.waterRtSurfD3D12 = nullptr;
            }
            if (ngRel.waterRtPrevReflD3D12)
            {
                ngRel.waterRtPrevReflD3D12->Release();
                ngRel.waterRtPrevReflD3D12 = nullptr;
            }
            if (ngRel.waterRtHalfReflD3D12)
            {
                ngRel.waterRtHalfReflD3D12->Release();
                ngRel.waterRtHalfReflD3D12 = nullptr;
            }
            if (ngRel.phase2ClearCpuHeap)
            {
                ngRel.phase2ClearCpuHeap->Release();
                ngRel.phase2ClearCpuHeap = nullptr;
            }
            ngRel.phase2TargetsWidth = 0u;
            ngRel.phase2TargetsHeight = 0u;
            ngRel.waterRtHalfWidth = 0u;
            ngRel.waterRtHalfHeight = 0u;
            ngRel.alphaOpticalDepthValidThisFrame = false;
            ngRel.indirectSplitValidThisFrame = false;
            ngRel.ptReplaceIndirectActiveThisFrame = false;
            ngRel.waterRtTargetsValidThisFrame = false;
            ngRel.waterRtDrawnThisFrame = false;
            if (ngRel.fallbackAlphaAdditiveSrcAlphaPso)
            {
                ngRel.fallbackAlphaAdditiveSrcAlphaPso->Release();
                ngRel.fallbackAlphaAdditiveSrcAlphaPso = nullptr;
            }
            if (ngRel.fallbackAlphaAdditiveOneOnePso)
            {
                ngRel.fallbackAlphaAdditiveOneOnePso->Release();
                ngRel.fallbackAlphaAdditiveOneOnePso = nullptr;
            }
            if (ngRel.fallbackAlphaModulatePso)
            {
                ngRel.fallbackAlphaModulatePso->Release();
                ngRel.fallbackAlphaModulatePso = nullptr;
            }
            if (ngRel.waterExclusionPso)
            {
                ngRel.waterExclusionPso->Release();
                ngRel.waterExclusionPso = nullptr;
            }
        }
        if (st.directPresentPbrGeometricAlphaPso)
        {
            st.directPresentPbrGeometricAlphaPso->Release();
            st.directPresentPbrGeometricAlphaPso = nullptr;
        }
        if (st.directPresentPbrAlphaBackCullPso)
        {
            st.directPresentPbrAlphaBackCullPso->Release();
            st.directPresentPbrAlphaBackCullPso = nullptr;
        }
        if (st.directPresentWaterPso)
        {
            st.directPresentWaterPso->Release();
            st.directPresentWaterPso = nullptr;
        }
        if (st.directPresentUiBatchPso)
        {
            st.directPresentUiBatchPso->Release();
            st.directPresentUiBatchPso = nullptr;
        }
        if (st.directPresentRootSig)
        {
            st.directPresentRootSig->Release();
            st.directPresentRootSig = nullptr;
        }
        if (st.directPresentSrvHeap)
        {
            st.directPresentSrvHeap->Release();
            st.directPresentSrvHeap = nullptr;
        }
        if (st.directPresentSrvMasterHeap)
        {
            st.directPresentSrvMasterHeap->Release();
            st.directPresentSrvMasterHeap = nullptr;
        }
        masterSrvCacheState().lastWave2BFallbackInitMasterHeap = nullptr;
        masterSrvCacheState().lastBoundWaterSceneDepth = nullptr;
        masterSrvCacheState().lastBoundWaterSceneDepthHeap = nullptr;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepth = nullptr;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepthHeap = nullptr;
        masterSrvCacheState().lastBoundWaterTargetsHeap = nullptr;
        masterSrvCacheState().lastBoundPlanarMirrorHeap = nullptr;
        if (st.directPresentDsvHeap)
        {
            st.directPresentDsvHeap->Release();
            st.directPresentDsvHeap = nullptr;
        }
        if (st.directPresentShadowDepthD3D12)
        {
            st.directPresentShadowDepthD3D12->Release();
            st.directPresentShadowDepthD3D12 = nullptr;
        }
        sStaticShadowCache.directShadowSliceStaticSeedMask = 0u;
        sStaticShadowCache.directShadowSliceDirtyByDynamicMask = 0u;
        if (st.directPresentUiDepthD3D12)
        {
            st.directPresentUiDepthD3D12->Release();
            st.directPresentUiDepthD3D12 = nullptr;
        }
        if (st.directPresentDepthD3D12)
        {
            st.directPresentDepthD3D12->Release();
            st.directPresentDepthD3D12 = nullptr;
        }
        if (st.directPresentRtvHeap)
        {
            st.directPresentRtvHeap->Release();
            st.directPresentRtvHeap = nullptr;
        }
        if (st.directPresentWorldHdrUpscaledD3D12)
        {
            st.directPresentWorldHdrUpscaledD3D12->Release();
            st.directPresentWorldHdrUpscaledD3D12 = nullptr;
        }
        if (st.directPresentWorldHdrD3D12)
        {
            st.directPresentWorldHdrD3D12->Release();
            st.directPresentWorldHdrD3D12 = nullptr;
        }
        if (st.directPresentTargetD3D12)
        {
            st.directPresentTargetD3D12->Release();
            st.directPresentTargetD3D12 = nullptr;
        }
        if (st.directPresentUiLayerD3D12)
        {
            if (firedodo_fsr3::isFrameGenSwapChainWrapped())
            {
                firedodo_fsr3::waitForFrameGenPresents();
                firedodo_fsr3::disableFrameGenForFrame(nullptr, nullptr);
            }
            firedodo_fsr3::setLastFrameDirectUiResource(nullptr);
            st.directPresentUiLayerD3D12->Release();
            st.directPresentUiLayerD3D12 = nullptr;
        }
        if (st.directPresentCompositeD3D12)
        {
            st.directPresentCompositeD3D12->Release();
            st.directPresentCompositeD3D12 = nullptr;
        }
        if (st.directPresentFence)
        {
            st.directPresentFence->Release();
            st.directPresentFence = nullptr;
        }
        if (st.directPresentFenceEvent)
        {
            CloseHandle(st.directPresentFenceEvent);
            st.directPresentFenceEvent = nullptr;
        }
        st.directPresentTargetWidth = 0u;
        st.directPresentTargetHeight = 0u;
        extern void firedodoPublishDirectPresentTargetDimsAtomic(U32 width, U32 height) noexcept;
        firedodoPublishDirectPresentTargetDimsAtomic(0u, 0u);
        st.directPresentWorldRenderWidth = 0u;
        st.directPresentWorldRenderHeight = 0u;
        st.directPresentWorldHdrUpscaledWidth = 0u;
        st.directPresentWorldHdrUpscaledHeight = 0u;
        st.directPresentUiDepthWidth = 0u;
        st.directPresentUiDepthHeight = 0u;
        st.directPresentFenceValue = 0u;
        sLastFrameDlssEvaluated.store(false, std::memory_order_relaxed);
        sLastFrameDirectSwapChainComposite.store(false, std::memory_order_relaxed);
        releaseWorldSizeSwitchLocked();
        return true;
    }
} // namespace firedodo_d3d12_cutover
