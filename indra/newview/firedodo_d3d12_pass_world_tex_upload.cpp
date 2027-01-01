// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_world_tex_upload.cpp
 * @brief DirectNativePresentRecorder world texture upload/async BCn dispatch, frame constants, targets, and VB/IB upload (M3g).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_present_recorder_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_probe_fade_internal.h"
#include "firedodo_d3d12_root_sig_helper_internal.h"
#include "firedodo_weather_director.h"

namespace firedodo_d3d12_cutover
{
    void firedodoCopyWaterAvatarNoFoam(
        std::uint64_t regionHandle,
        std::array<std::array<float, 4>, 16>& outAvatars) noexcept;

    // What this frame shows of the probe that follows the camera: its picture, or a mix on the way there.
    static ProbeFade::Picture showProbeSoftlyLocked(
        FiredodoD3D12NativeCutoverState& st,
        ID3D12GraphicsCommandList* cmdList,
        U32 slot,
        const std::shared_ptr<const CutoverLocalProbePublication>& probe,
        D3D12FramePerfStats& perf)
    {
        ProbeFade::Picture next;
        if (probe)
        {
            const auto cubeOf = [](const auto& cube) {
                return cube.valid() ? ProbeFade::Cube{cube.resource(), cube.srv(), cube.info().generation} : ProbeFade::Cube{}; };
            next.radiance = cubeOf(probe->radiance);
            next.irradiance = cubeOf(probe->irradiance);
            next.origin = probe->origin;
            next.radius = probe->radius;
            next.key = probe->probeKey;
            next.region = probe->region;
            next.owner = probe;
        }
        ProbeFade& fade = probeFade();
        ID3D12Device* device = st.directPresentDevice;
        if (next.radiance.resource)
        {
            fade.prepare(
                [device](const D3D12_ROOT_SIGNATURE_DESC& desc, ID3D12RootSignature*& root) {
                    return firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        device, desc, L"Firedodo_ProbeFadeRootSig", root); },
                [device](ID3D12RootSignature* root, const char* hlsl, const char* entry, ID3D12PipelineState*& program) {
                    return compileAndCreateNativeComputePsoLocked(
                        device, root, "native_probe_fade_cs_v1", hlsl, entry, program); });
        }
        // The proof of a publication is about the picture itself.
        const bool proofWanted = firedodoCoreGetLocalProbePublicationProof() != nullptr;
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        bool heapReplaced = false;
        const ProbeFade::Picture shown = fade.show(device, proofWanted ? nullptr : cmdList, slot, next, now, heapReplaced);
        if (heapReplaced)
        {
            bindUnifiedDescriptorHeaps(cmdList, st.directPresentSrvHeap, nextGenState().bindlessSamplerHeap, &perf);
        }
        return shown;
    }

    bool DirectNativePresentRecorder::runWorldTextureUploadAndAsyncDispatch()
    {
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneVerts = *pktSceneVertsPtr;
        const auto& pktSceneIndices = *pktSceneIndicesPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktPickableObjs = *pktPickableObjsPtr;
        const auto& pktSceneTexPacket = *pktSceneTexPacketPtr;
        const auto& pktScenePbrRolePairs = *pktScenePbrRolePairsPtr;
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
        const auto& pktPunctualLights = *pktPunctualLightsPtr;
        const auto& pktTerrainRegions = *pktTerrainRegionsPtr;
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
        const auto& pktEepSkyParams = *pktEepSkyParamsPtr;
        const auto& pktEepSunColor = *pktEepSunColorPtr;
        const auto& pktEepAmbientColor = *pktEepAmbientColorPtr;
        const auto& pktEepZenithMoon = *pktEepZenithMoonPtr;
        const auto& pktEepHorizonHaze = *pktEepHorizonHazePtr;
        const auto& pktEepCloudColor = *pktEepCloudColorPtr;
        const auto& pktEepWaterFogColor = *pktEepWaterFogColorPtr;
        const auto& pktPbrSkyLighting = *pktPbrSkyLightingPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& pktCloudScrollXY = *pktCloudScrollXYPtr;
        const auto& pktCloudScaleCoverageDensity = *pktCloudScaleCoverageDensityPtr;
        const auto& pktMoonDirection = *pktMoonDirectionPtr;
        const auto& pktMoonPhaseAndBrightness = *pktMoonPhaseAndBrightnessPtr;
        const auto& pktStarBrightnessAndTime = *pktStarBrightnessAndTimePtr;
        const auto& pktSunBillboardUpAndScale = *pktSunBillboardUpAndScalePtr;
        const auto& pktMoonBillboardUpAndScale = *pktMoonBillboardUpAndScalePtr;
        const auto& pktLocalProbePosAndRadius = *pktLocalProbePosAndRadiusPtr;
        const auto& pktLocalProbeExtentsAndAmbiance = *pktLocalProbeExtentsAndAmbiancePtr;
        const auto& pktLocalProbeKeys = *pktLocalProbeKeysPtr;
        const auto& pktLocalProbeInvQuat = *pktLocalProbeInvQuatPtr;
        const auto& pktDisplayPolicy = *pktDisplayPolicyPtr;
        (void)pktSettings; (void)pktSceneVerts; (void)pktSceneIndices; (void)pktSceneDraws; (void)pktPickableObjs;
        (void)pktSceneTexPacket; (void)pktScenePbrRolePairs;
        (void)pktImpostorVerts; (void)pktImpostorIndices; (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices;
        (void)pktPunctualLights; (void)pktTerrainRegions; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktEepSkyParams; (void)pktEepSunColor; (void)pktEepAmbientColor; (void)pktEepZenithMoon;
        (void)pktEepHorizonHaze; (void)pktEepCloudColor; (void)pktEepWaterFogColor; (void)pktPbrSkyLighting;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)pktCloudScrollXY; (void)pktCloudScaleCoverageDensity; (void)pktMoonDirection;
        (void)pktMoonPhaseAndBrightness; (void)pktStarBrightnessAndTime; (void)pktSunBillboardUpAndScale; (void)pktMoonBillboardUpAndScale;
        (void)pktLocalProbePosAndRadius; (void)pktLocalProbeExtentsAndAmbiance; (void)pktLocalProbeKeys; (void)pktLocalProbeInvQuat; (void)pktDisplayPolicy;
    NativeSceneCpuPhaseScope textureUploadCpu(cpuProbe, CpuPhase::TextureUpload);
    const auto tTexUpload0 = std::chrono::steady_clock::now();
    // What it has been waiting for, in ms. Written to the log when it was far too long.
    struct
    {
        double queue = 0.0, makeRoom = 0.0, newTextures = 0.0, buffer = 0.0, copy = 0.0, commands = 0.0, compress = 0.0;
    } lasted;
    auto tLastPart = tTexUpload0;
    const auto partEnds = [&tLastPart](double& ms) noexcept {
        const auto now = std::chrono::steady_clock::now();
        ms += std::chrono::duration<double, std::milli>(now - tLastPart).count();
        tLastPart = now;
    };
    {
        D3D12ScopedPixEvent pixTexScope(cmdList, L"Pass_TextureUploads");
        {
            auto& ngDef = nextGenState();
            if (!ngDef.deferredAsyncTexToSrvBarriers.empty())
            {
                static thread_local std::vector<D3D12_RESOURCE_BARRIER> sDeferredToSrvBars;
                sDeferredToSrvBars.clear();
                bool waitedCopy = false;
                bool waitedBcn = false;
                WorldTexRegistryLockGuard regLock(st);
                for (const auto& def : ngDef.deferredAsyncTexToSrvBarriers)
                {
                    if (def.wi >= kDirectNativeWorldTexSlotCount ||
                        !def.resource ||
                        st.directPresentWorldTexD3D12[def.wi] != def.resource ||
                        st.directPresentWorldTexResourceInSrvState[def.wi])
                    {
                        continue;
                    }
                    if (def.isBcn)
                    {
                        if (!waitedBcn && ngDef.bcnComputeFence &&
                            ngDef.bcnComputeFence->GetCompletedValue() < def.fenceVal)
                        {
                            if (FAILED(st.directPresentQueue->Wait(ngDef.bcnComputeFence, def.fenceVal)))
                            {
                                (void)drainDirectNativeGpuBcnQueueLocked(st, "deferred-bcn-wait-fail", true);
                            }
                            waitedBcn = true;
                        }
                    }
                    else
                    {
                        if (!waitedCopy && ngDef.copyFence &&
                            ngDef.copyFence->GetCompletedValue() < def.fenceVal)
                        {
                            if (FAILED(st.directPresentQueue->Wait(ngDef.copyFence, def.fenceVal)))
                            {
                                (void)drainDirectNativeAsyncCopyQueueLocked(st, "deferred-copy-wait-fail", true);
                            }
                            waitedCopy = true;
                        }
                    }
                    D3D12_RESOURCE_BARRIER b = {};
                    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    b.Transition.pResource = def.resource;
                    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    sDeferredToSrvBars.push_back(b);
                    st.directPresentWorldTexResourceInSrvState[def.wi] = true;
                    recordWorldTexDirtyResidencySlot(def.wi);
                    bumpWorldTexResidencyMutationEpoch();
                }
                ngDef.deferredAsyncTexToSrvBarriers.clear();
                if (!sDeferredToSrvBars.empty())
                {
                    cmdList->ResourceBarrier(
                        static_cast<UINT>(sDeferredToSrvBars.size()),
                        sDeferredToSrvBars.data());
                    ++perf.resourceBarrierCalls;
                    perf.resourceTransitionsCount += static_cast<U32>(sDeferredToSrvBars.size());
                }
            }
        }
        if (st.directPresentWorldStarted)
        {
            const bool vramUnderPressure = st.worldTexResidencyPressure.load(std::memory_order_relaxed);
            const U32 govLevel = sUnifiedVramGovernorAtomics.level.load(std::memory_order_relaxed);
            const U32 pendingStagingNow = sPendingWorldTexStagingCount.load(std::memory_order_relaxed);
            const bool stagingBacklog = (pendingStagingNow > 48u);
            const bool effStagingBacklog = stagingBacklog && !vramUnderPressure && (govLevel == 0u);
            const bool heavyWarmBacklog = effStagingBacklog && (pendingStagingNow > 128u);
            U32 drainMaxItems = vramUnderPressure
                ? 16u
                : (heavyWarmBacklog ? 96u : (effStagingBacklog ? 48u : 24u));
            U64 drainMaxBytes = vramUnderPressure
                ? (6ull * 1024ull * 1024ull)
                : (heavyWarmBacklog
                    ? (24ull * 1024ull * 1024ull)
                    : (effStagingBacklog ? (16ull * 1024ull * 1024ull) : (8ull * 1024ull * 1024ull)));
            double drainMaxWallMs = vramUnderPressure
                ? 0.75
                : (heavyWarmBacklog ? 2.5 : (effStagingBacklog ? 1.5 : 0.75));
            // Paket B (ARCH C1): apply unified VRAM governor admission brake when elevated/severe/critical
            // so incoming club textures cannot overshoot texTgt into WDDM PCIe demotion.
            if (govLevel >= 1u && !isWorldTextureBudgetCapForTestActive())
            {
                drainMaxItems = std::min(drainMaxItems, sUnifiedVramGovernorAtomics.stagingMaxItems.load(std::memory_order_relaxed));
                drainMaxBytes = std::min(drainMaxBytes, sUnifiedVramGovernorAtomics.stagingMaxBytes.load(std::memory_order_relaxed));
                const double govWallMs =
                    static_cast<double>(sUnifiedVramGovernorAtomics.stagingMaxWallUs.load(std::memory_order_relaxed)) / 1000.0;
                if (govWallMs > 0.0) drainMaxWallMs = std::min(drainMaxWallMs, govWallMs);
            }
            drainPendingWorldTexStagingLocked(
                st,
                drainMaxItems,
                drainMaxBytes,
                drainMaxWallMs,
                false);
        }
        else
        {
            drainPendingWorldTexStagingLocked(st, UINT32_MAX, UINT64_MAX, 0.0, false);
        }
        partEnds(lasted.queue);
        if (firedodoIsResidentWorldMediaPending())
            drainResidentWorldMediaPaints();
        if (pbrBrdfLutTrialEnabled())
        {
            if (sPbrBrdfLut.needsPreparation() &&
                !sPbrBrdfLut.prepare(st.directPresentDevice, firedodo_d3d12_brdf_lut::embeddedAsset()))
            {
                LL_WARNS("Firedodo") << "D3D12PbrBrdfLut stage=unavailable" << LL_ENDL;
            }
            recordedPbrBrdfLutUpload = sPbrBrdfLut.record(cmdList);
            if (recordedPbrBrdfLutUpload)
            {
                ++perf.resourceBarrierCalls;
                ++perf.resourceTransitionsCount;
            }
        }
        if (!st.directPresentDefaultTexUploaded)
        {
            D3D12_RESOURCE_BARRIER defBars[4] = {};
            U32 defBarCount = 0u;
            for (U32 ti = 0u; ti < 4u; ++ti)
            {
                if (!st.directPresentDefaultTexD3D12[ti] || !st.directPresentDefaultTexUpload[ti]) continue;
                D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                dstLoc.pResource = st.directPresentDefaultTexD3D12[ti];
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = 0u;

                D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                srcLoc.pResource = st.directPresentDefaultTexUpload[ti];
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                srcLoc.PlacedFootprint.Offset = 0u;
                srcLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srcLoc.PlacedFootprint.Footprint.Width = 32u;
                srcLoc.PlacedFootprint.Footprint.Height = 32u;
                srcLoc.PlacedFootprint.Footprint.Depth = 1u;
                srcLoc.PlacedFootprint.Footprint.RowPitch = 256u;

                cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);

                auto& texBar = defBars[defBarCount++];
                texBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                texBar.Transition.pResource = st.directPresentDefaultTexD3D12[ti];
                texBar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                texBar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                texBar.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            }
            if (defBarCount > 0u)
            {
                cmdList->ResourceBarrier(defBarCount, defBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += defBarCount;
            }
            recordedDefaultTexUpload = true;
        }

        static thread_local std::vector<D3D12_RESOURCE_BARRIER> sTexToCopyBarriers;
        static thread_local std::vector<D3D12_RESOURCE_BARRIER> sTexToSrvBarriers;
        sTexToCopyBarriers.clear();
        sTexToSrvBarriers.clear();

        static thread_local std::vector<U64> sEvictedWorldTexKeysToInvalidate;
        sEvictedWorldTexKeysToInvalidate.clear();
        auto flushEvictedWorldTexWarmHoldsUnlocked = [&]() noexcept {
            if (!sEvictedWorldTexKeysToInvalidate.empty())
            {
                for (const U64 evKey : sEvictedWorldTexKeysToInvalidate)
                {
                    FiredodoD3D12DiskBcnCache::instance().invalidateWarmHold(evKey);
                }
                sEvictedWorldTexKeysToInvalidate.clear();
                st.worldTexCommitSerialAtomic.fetch_add(1u, std::memory_order_release);
            }
        };

        auto retireCleanWorldTexSlotLocked = [&](U32 wi, const D3D12_SHADER_RESOURCE_VIEW_DESC& srvDescFallback, U64 physBytes, U64 slotBytes, U64 allocBytes) noexcept {
            st.deferredReleaseQueue.push_back({
                st.directPresentWorldTexD3D12[wi],
                st.directPresentFenceValue + 1u,
                slotBytes,
                allocBytes});
            st.directPresentWorldTexD3D12[wi] = nullptr;
            syncWorldTexGpuBc5BitLocked(wi, false);
            st.directPresentWorldTexAllocationBytes[wi] = 0u;
            clearWorldTexSlotDirtyAndStagingLocked(st, wi);
            const U64 oldKey = st.directPresentWorldTexKey[wi];
            if (oldKey != 0u)
            {
                sWorldBudgetEvictionHistory.evicted(oldKey, st.directPresentFrameSerial);
                st.directPresentWorldTexKeyToSlotIdx.erase(static_cast<std::uintptr_t>(oldKey));
                eraseWorldTexStagedMirrorKey(oldKey);
                sEvictedWorldTexKeysToInvalidate.push_back(oldKey);
            }
            st.directPresentWorldTexKey[wi] = 0u;
            if (st.directPresentWorldTexFirstResidentMip[wi] != 0u)
                removeWorldTextureMipRestoreLocked(wi);
            bumpWorldTexSlotGenerationLocked(st, wi, oldKey);
            st.worldTexLastSubmittedFrame[wi] = 0u;
            st.worldTexLastHudSubmittedFrame[wi] = 0u;
            st.worldTexUploadedFrame[wi] = 0u;
            st.directPresentWorldTexKeyAtomic[wi].store(0u, std::memory_order_release);
            st.directPresentWorldTexSrcExtent[wi] = 0u;
            st.directPresentWorldTexSrcExtentAtomic[wi].store(0u, std::memory_order_release);
            st.directPresentWorldTexFormat[wi] = 0u;
            st.directPresentWorldTexMipCount[wi] = 0u;
            st.directPresentWorldTexGpuBytes[wi] = 0u;
            st.directPresentWorldTexHasAlpha[wi] = false;
            st.directPresentWorldTexHasAlphaAtomic[wi].store(false, std::memory_order_release);
            gpuMipFeedbackTable().hasSemiAlpha[wi].store(0u, std::memory_order_release);
            st.directPresentWorldTexIsFullyTransparentAtomic[wi].store(false, std::memory_order_release);
            clearWorldTexDemandTrackingSlot(st, wi);
            st.directPresentWorldTexSubmittedExtent[wi] = 0u;
            st.directPresentWorldTexFirstResidentMip[wi] = 0u;
            st.directPresentWorldTexResourceInSrvState[wi] = false;
            pushFreeWorldTexSlotLocked(st, wi);
            recordWorldTexDirtyResidencySlot(wi);
            bumpWorldTexResidencyMutationEpoch();
            if (st.directPresentDefaultTexD3D12[0] && st.directPresentSrvMasterHeap)
            {
                const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) * st.directPresentSrvDescriptorSize;
                st.directPresentDevice->CreateShaderResourceView(st.directPresentDefaultTexD3D12[0], &srvDescFallback, cpuSrv);
                markMasterSrvDescriptorDirtyLocked(srvSlot);
            }
            st.residentWorldTexGpuBytes = (st.residentWorldTexGpuBytes > physBytes) ? (st.residentWorldTexGpuBytes - physBytes) : 0u;
            if (st.residentWorldTexGpuCount > 0u) --st.residentWorldTexGpuCount;
            ++st.worldGpuBudgetEvictionsTotal;
        };

        // Shared GPU 1-mip-tail in-place trim helper used by Tier-1 Shrink-Before-Evict,
        // R40 Pressure Mip-Trim, and R115 (Punkt 5) Demand-Driven Bidirectional Mip Shrink.
        // Caller holds WorldTexRegistryLockGuard.
        auto trimWorldTexSlotOneMipLocked = [&](
            U32 wi,
            U64 fallbackPhysBytes,
            U64 curTexCheckFrame,
            bool resetUploadedFrame,
            U64& outNewPhysBytes,
            U64& outSavedBytes,
            U32& outNewExtent) -> bool
        {
            outNewPhysBytes = 0u;
            outSavedBytes = 0u;
            outNewExtent = 0u;
            ID3D12Resource* const oldTex = st.directPresentWorldTexD3D12[wi];
            const U64 key = st.directPresentWorldTexKey[wi];
            const U32 oldSubmittedExtent = st.directPresentWorldTexSubmittedExtent[wi];
            if (!oldTex || key == 0u || st.directPresentWorldTexDirty[wi]) return false;

            const D3D12_RESOURCE_DESC oldDesc = oldTex->GetDesc();
            D3D12_RESOURCE_DESC tailDesc{};
            if (!makeWorldTextureMipTailDesc(oldDesc, oldSubmittedExtent, tailDesc)) return false;
            const D3D12WorldTexUploadLayout tailLayout = computeD3D12WorldTexUploadLayout(
                static_cast<U32>(tailDesc.Width), tailDesc.Height, tailDesc.Format, tailDesc.MipLevels);
            const U32 oldLogicalBytes = st.directPresentWorldTexGpuBytes[wi];
            if (tailLayout.totalGpuBytes == 0u ||
                (oldLogicalBytes != 0u && tailLayout.totalGpuBytes >= oldLogicalBytes))
            {
                return false;
            }
            try
            {
                pendingWorldTexAllocs.reserve(pendingWorldTexAllocs.size() + 1u);
                st.deferredReleaseQueue.reserve(
                    st.deferredReleaseQueue.size() + pendingWorldTexAllocs.size() + 1u);
            }
            catch (...)
            {
                return false;
            }
            ID3D12Resource* newTex = nullptr;
            U64 newAllocBytes = 0u;
            if (!textureSlabAllocator().allocateTexture2D(
                    st.directPresentDevice,
                    tailDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    newTex,
                    newAllocBytes) ||
                !newTex)
            {
                if (newTex) newTex->Release();
                return false;
            }
            const U64 oldAllocBytes = st.directPresentWorldTexAllocationBytes[wi];
            const U64 oldRetireBytes = oldLogicalBytes
                ? static_cast<U64>(oldLogicalBytes)
                : fallbackPhysBytes;
            const U64 oldPhysBytes = (oldAllocBytes != 0u && oldAllocBytes != UINT64_MAX)
                ? oldAllocBytes
                : oldRetireBytes;
            const U64 newPhysBytes = (newAllocBytes != 0u && newAllocBytes != UINT64_MAX)
                ? newAllocBytes
                : static_cast<U64>(tailLayout.totalGpuBytes);
            if (newPhysBytes >= oldPhysBytes)
            {
                newTex->Release();
                return false;
            }

            recordWorldTextureMipTail(cmdList, oldTex, newTex, tailDesc.MipLevels);
            perf.resourceBarrierCalls += 2u;
            perf.resourceTransitionsCount += 3u;

            const U16 newW16 = static_cast<U16>(std::min<U64>(tailDesc.Width, 65535u));
            const U16 newH16 = static_cast<U16>(std::min<U32>(tailDesc.Height, 65535u));
            const U32 newExtent = static_cast<U32>(std::max<U64>(tailDesc.Width, tailDesc.Height));
            const U8 newMipCount8 = static_cast<U8>(std::min<UINT16>(tailDesc.MipLevels, 255u));

            pendingWorldTexAllocs.push_back(PendingWorldTexAllocCommit{
                wi,
                oldTex,
                oldAllocBytes,
                oldRetireBytes,
                oldLogicalBytes,
                oldSubmittedExtent,
                true,
                newTex,
                newPhysBytes,
                st.directPresentWorldTexWidth[wi],
                st.directPresentWorldTexHeight[wi],
                st.directPresentWorldTexMipCount[wi],
                st.directPresentWorldTexSrcExtent[wi]});

            const bool slotHasAlpha = st.directPresentWorldTexHasAlpha[wi];
            const bool slotHasSemiAlpha =
                (gpuMipFeedbackTable().hasSemiAlpha[wi].load(std::memory_order_relaxed) != 0u);
            st.directPresentWorldTexD3D12[wi] = newTex;
            syncWorldTexGpuBc5BitLocked(wi, tailDesc.Format == DXGI_FORMAT_BC5_UNORM);
            st.directPresentWorldTexWidth[wi] = newW16;
            st.directPresentWorldTexHeight[wi] = newH16;
            st.directPresentWorldTexMipCount[wi] = newMipCount8;
            st.directPresentWorldTexGpuBytes[wi] = tailLayout.totalGpuBytes;
            st.directPresentWorldTexAllocationBytes[wi] = newAllocBytes;
            st.directPresentWorldTexSubmittedExtent[wi] = newExtent;
            st.directPresentWorldTexSrcExtent[wi] = newExtent;
            st.directPresentWorldTexSrcExtentAtomic[wi].store(newExtent, std::memory_order_release);
            st.directPresentWorldTexResourceInSrvState[wi] = true;
            if (resetUploadedFrame)
            {
                st.worldTexUploadedFrame[wi] = curTexCheckFrame;
            }
            bumpWorldTexSlotGenerationLocked(st, wi);
            if (slotHasSemiAlpha)
            {
                gpuMipFeedbackTable().hasSemiAlpha[wi].store(1u, std::memory_order_release);
            }
            recordWorldTexDirtyResidencySlot(wi);
            bumpWorldTexResidencyMutationEpoch();
            st.residentWorldTexGpuBytes =
                ((st.residentWorldTexGpuBytes >= oldPhysBytes)
                    ? (st.residentWorldTexGpuBytes - oldPhysBytes)
                    : 0u) + newPhysBytes;

            const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
            D3D12_SHADER_RESOURCE_VIEW_DESC trimmedSrv = {};
            trimmedSrv.Format = tailDesc.Format;
            trimmedSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            trimmedSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            trimmedSrv.Texture2D.MostDetailedMip = 0u;
            trimmedSrv.Texture2D.MipLevels = std::max<UINT>(1u, tailDesc.MipLevels);
            D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) * st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(newTex, &trimmedSrv, cpuSrv);
            markMasterSrvDescriptorDirtyLocked(srvSlot);

            updateWorldTexStagedMirrorOnCommit(
                0u, key, static_cast<U32>(tailDesc.Width), tailDesc.Height,
                newExtent, tailDesc.Format, true, slotHasAlpha, slotHasSemiAlpha);
            // Drop any 30s disk-cache satisfied warm hold so a later legitimate upgrade
            // back to a higher mip is never blocked after this slot was trimmed.
            sEvictedWorldTexKeysToInvalidate.push_back(key);

            outNewPhysBytes = newPhysBytes;
            outSavedBytes = oldPhysBytes - newPhysBytes;
            outNewExtent = newExtent;
            return true;
        };

        const bool pacedBudgetSweep = worldBudgetSweepPaced();
        const U64 budgetSweepSerial = st.directPresentFrameSerial;
        const bool resumeBudgetSweep = pacedBudgetSweep && sWorldBudgetSweepNextSlot < kDirectNativeWorldTexSlotCount;
        if ((resumeBudgetSweep || (budgetSweepSerial & 31u) == 0u) &&
            (!pacedBudgetSweep || sWorldBudgetSweepLastSerial != budgetSweepSerial))
        {
            WorldTexRegistryLockGuard regLock(st);
            if (isSystemRamUnderSeverePressure60FrameCached())
            {
                for (U32 si = 0u; si < kDirectNativeWorldTexSlotCount; ++si)
                {
                    if (!st.directPresentWorldTexDirty[si] &&
                        st.directPresentWorldTexCpuStaging[si].empty() &&
                        st.directPresentWorldTexCpuStaging[si].capacity() > 65536u)
                    {
                        st.directPresentWorldTexCpuStaging[si].shrink_to_fit();
                    }
                }
            }
            // A failed Close or Signal may retry the same serial after changing the slot table.
            if (pacedBudgetSweep) sWorldBudgetSweepLastSerial = budgetSweepSerial;
            const U64 dxgiBudget = st.lastMemoryStats.dxgiLocalBudgetBytes;
            const U64 maxResidentWorldTexBytes = directNativeEffectiveWorldTexBudgetBytes(
                dxgiBudget, st.lastMemoryStats.dxgiLocalUsageBytes, st.residentWorldTexGpuBytes);
            const U64 targetResidentBytes = (maxResidentWorldTexBytes * 92u) / 100u;
            const U64 effectiveWorldBytes = worldTexBytesAgainstBudget(
                st.residentWorldTexGpuBytes,
                D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast(),
                dxgiBudget,
                st.lastMemoryStats.dxgiLocalUsageBytes);
            const bool recoverBudget = resumeBudgetSweep || st.worldTexResidencyPressure.load(std::memory_order_relaxed);
            // Round 39: the pressure tier (see worldTexVramPressureTierActive).
            const bool vramPressureTier = worldTexVramPressureTierActive(
                dxgiBudget, st.lastMemoryStats.dxgiLocalUsageBytes);
            if (effectiveWorldBytes > (recoverBudget ? targetResidentBytes : maxResidentWorldTexBytes))
            {
                const U64 curTexCheckFrame = activeViewerFrameCount64();
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDescFallback = {};
                srvDescFallback.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDescFallback.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDescFallback.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDescFallback.Texture2D.MostDetailedMip = 0u;
                srvDescFallback.Texture2D.MipLevels = 1u;

                struct RankedSweepCandidate
                {
                    WorldTexEvictionRank rank{};
                    U32 sparseSlabRank = UINT32_MAX;
                    U32 wi = 0u;
                };
                static thread_local std::vector<RankedSweepCandidate> sSweepCandidates;
                sSweepCandidates.clear();
                for (std::size_t wordIdx = 0u; wordIdx < st.occupiedWorldTexSlotBits.size(); ++wordIdx)
                {
                    U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                    while (occWord != 0u)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, occWord);
                        occWord &= (occWord - 1ull);
                        const U32 cwi = static_cast<U32>(wordIdx * 64u + bit);
                        if (cwi >= kDirectNativeWorldTexSlotCount ||
                            !st.directPresentWorldTexD3D12[cwi] ||
                            st.directPresentWorldTexDirty[cwi])
                        {
                            continue;
                        }
                        const WorldTexEvictionRank rank = classifyWorldTexSlotEvictionRank(
                            st, cwi, curTexCheckFrame, &pktSceneTexPacket, vramPressureTier);
                        if (rank.eligible(false) ||
                            (vramPressureTier && worldTexVramPressureTierAccepts(rank, curTexCheckFrame)))
                        {
                            sSweepCandidates.push_back({rank, UINT32_MAX, cwi});
                        }
                    }
                }
                // When world texture slabs have >= 512 MiB of slack (or urgent slab reclaim is active),
                // prefer evicting candidates that live in the sparsest 64 MiB slabs within each tier
                // so evictions empty whole slabs back to DXGI instead of scattering holes everywhere.
                const U64 sweepBackedFast = D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast();
                const U64 sweepSlackApprox = (sweepBackedFast > st.residentWorldTexGpuBytes)
                    ? (sweepBackedFast - st.residentWorldTexGpuBytes)
                    : 0u;
                if (!sSweepCandidates.empty() &&
                    (sweepSlackApprox >= (512ull * 1024ull * 1024ull) ||
                     firedodoIsUrgentSlabReclaimRequested()))
                {
                    constexpr U32 kSweepSparseSlabCount = 24u;
                    U32 sweepSparseSlabs[kSweepSparseSlabCount] = {};
                    const U32 foundSparse =
                        D3D12TextureSlabAllocator::instance().selectSparsestWorldSlabsForDefrag(
                            48ull * 1024ull * 1024ull,
                            96u,
                            2u,
                            sweepSparseSlabs,
                            kSweepSparseSlabCount);
                    if (foundSparse > 0u)
                    {
                        static thread_local std::vector<const void*> sSweepCandKeys;
                        static thread_local std::vector<U32> sSweepCandRanks;
                        sSweepCandKeys.resize(sSweepCandidates.size());
                        sSweepCandRanks.resize(sSweepCandidates.size());
                        for (std::size_t ci = 0u; ci < sSweepCandidates.size(); ++ci)
                        {
                            sSweepCandKeys[ci] = static_cast<const void*>(
                                static_cast<IUnknown*>(st.directPresentWorldTexD3D12[sSweepCandidates[ci].wi]));
                        }
                        D3D12TextureSlabAllocator::instance().mapResourcesToTargetSlabRanks(
                            sSweepCandKeys.data(),
                            static_cast<U32>(sSweepCandKeys.size()),
                            sweepSparseSlabs,
                            foundSparse,
                            sSweepCandRanks.data());
                        for (std::size_t ci = 0u; ci < sSweepCandidates.size(); ++ci)
                        {
                            sSweepCandidates[ci].sparseSlabRank = sSweepCandRanks[ci];
                        }
                    }
                }
                std::sort(
                    sSweepCandidates.begin(),
                    sSweepCandidates.end(),
                    [](const RankedSweepCandidate& a, const RankedSweepCandidate& b) noexcept {
                        if (a.rank.tier != b.rank.tier) return a.rank.tier < b.rank.tier;
                        // Only let sparse-slab defragmenting override LRU age in cold Tier 0 (>30 s unseen);
                        // in warm Tier 1 (recently off-screen during a camera zoom), strictly prefer oldest first
                        // so nearby static meshes (e.g. sheep/scenery) aren't kicked out ahead of older scenery.
                        if (a.rank.tier == 0u && a.sparseSlabRank != b.sparseSlabRank) return a.sparseSlabRank < b.sparseSlabRank;
                        if (a.rank < b.rank) return true;
                        if (b.rank < a.rank) return false;
                        if (a.sparseSlabRank != b.sparseSlabRank) return a.sparseSlabRank < b.sparseSlabRank;
                        return a.wi < b.wi;
                    });

                const U64 evictionsBefore = st.worldGpuBudgetEvictionsTotal;
                U64 retiredBytes = 0u;
                U32 budgetShrinksThisSweep = 0u;
                constexpr U32 kMaxBudgetTier1ShrinksPerSweep = 24u;
                const auto budgetShrinkStartTp = std::chrono::steady_clock::now();
                std::size_t candIdx = 0u;
                constexpr U32 kMaxProbationMarksPerSweep = 256u;
                U32 probationMarksThisSweep = 0u;
                const U32 govLevelNow =
                    sUnifiedVramGovernorAtomics.level.load(std::memory_order_relaxed);
                const bool govSevereOrHigher =
                    (govLevelNow >= static_cast<U32>(firedodo_d3d12_vram_governor::VramGovernorLevel::Severe));
                const U64 slabExcessFloorBytes = (targetResidentBytes * 85u) / 100u;
                auto sweepStillOverTarget = [&]() noexcept -> bool {
                    if (st.residentWorldTexGpuBytes > targetResidentBytes) return true;
                    const U64 estEffectiveNow = (effectiveWorldBytes > retiredBytes)
                        ? (effectiveWorldBytes - retiredBytes)
                        : 0u;
                    return estEffectiveNow > maxResidentWorldTexBytes &&
                           st.residentWorldTexGpuBytes > slabExcessFloorBytes;
                };
                const bool allowTier1ShrinkBeforeEvict =
                    !vramPressureTier &&
                    !isWorldTextureBudgetCapForTestActive() &&
                    st.directPresentWorldStarted &&
                    st.directPresentDevice != nullptr &&
                    cmdList != nullptr &&
                    st.directPresentSrvMasterHeap != nullptr &&
                    !st.localProbePendingScene;
                for (; candIdx < sSweepCandidates.size() && sweepStillOverTarget(); ++candIdx)
                {
                    if (pacedBudgetSweep && (st.worldGpuBudgetEvictionsTotal - evictionsBefore >= kPacedWorldBudgetMaxEvictions ||
                        retiredBytes >= kPacedWorldBudgetMaxBytes)) break;
                    const U32 wi = sSweepCandidates[candIdx].wi;
                    if (st.directPresentWorldTexD3D12[wi] && !st.directPresentWorldTexDirty[wi])
                    {
                        const U32 tw = st.directPresentWorldTexWidth[wi] ? static_cast<U32>(st.directPresentWorldTexWidth[wi]) : 256u;
                        const U32 th = st.directPresentWorldTexHeight[wi] ? static_cast<U32>(st.directPresentWorldTexHeight[wi]) : 256u;
                        const U64 slotBytes = st.directPresentWorldTexGpuBytes[wi]
                            ? static_cast<U64>(st.directPresentWorldTexGpuBytes[wi])
                            : (static_cast<U64>(tw) * th * 4u);
                        const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                        const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX) ? allocBytes : slotBytes;
                        // Allow one oversized resource so it cannot block the cursor indefinitely.
                        if (pacedBudgetSweep && retiredBytes != 0u && physBytes > kPacedWorldBudgetMaxBytes - retiredBytes) break;
                        // R93 (Gap G9): Pre-eviction probation grace window rescues re-drawn textures before eviction
                        // (bypassed immediately under DXGI vramPressureTier or Governor Severe/Critical so reclamation
                        // never stalls, and capped per sweep so large candidate sets cannot thrash the probation table).
                        const U64 candSubFrame = (st.worldTexLastSubmittedFrame[wi] > 0u)
                            ? (st.worldTexLastSubmittedFrame[wi] - 1u)
                            : 0u;
                        const U64 candLastActive = std::max(
                            st.directPresentWorldTexLastUsedFrame[wi],
                            std::max(candSubFrame, st.worldTexUploadedFrame[wi]));
                        const auto probDecision = sWorldTexEvictionProbationTracker.evaluateCandidate(
                            st.directPresentWorldTexKey[wi],
                            curTexCheckFrame,
                            candLastActive,
                            physBytes,
                            govSevereOrHigher || vramPressureTier);
                        if (probDecision != firedodo_d3d12_vram_governor::EvictionProbationTracker::Decision::AllowEvict)
                        {
                            if (probDecision == firedodo_d3d12_vram_governor::EvictionProbationTracker::Decision::MarkProbation &&
                                ++probationMarksThisSweep >= kMaxProbationMarksPerSweep)
                            {
                                break;
                            }
                            continue;
                        }
                        // Shrink-before-evict on warm Tier 1 static world textures (>= 256 px):
                        // drop 1 top mip in-place (-75% VRAM per step: 2048 -> 1024 -> 512 -> 256 -> 128 px)
                        // so recently off-screen static meshes never drop to grey when the camera zooms back.
                        if (allowTier1ShrinkBeforeEvict &&
                            sSweepCandidates[candIdx].rank.tier == 1u &&
                            st.directPresentWorldTexSubmittedExtent[wi] >= 256u &&
                            st.directPresentWorldTexResourceInSrvState[wi] &&
                            st.directPresentWorldTexFirstResidentMip[wi] == 0u &&
                            !wasWorldTexUploadRecorded(wi) &&
                            !worldTextureMipSourceCapturedByProbe(st, st.directPresentWorldTexD3D12[wi]))
                        {
                            if (budgetShrinksThisSweep >= kMaxBudgetTier1ShrinksPerSweep)
                            {
                                break;
                            }
                            if (budgetShrinksThisSweep > 0u)
                            {
                                const double shrinkElapsedMs = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - budgetShrinkStartTp).count();
                                if (shrinkElapsedMs >= 1.5)
                                {
                                    break;
                                }
                            }
                            U64 newPhysBytes = 0u;
                            U64 savedBytes = 0u;
                            U32 newExtent = 0u;
                            if (trimWorldTexSlotOneMipLocked(
                                    wi, physBytes, curTexCheckFrame, false,
                                    newPhysBytes, savedBytes, newExtent))
                            {
                                st.directPresentWorldTexOverGoalEpochs[wi] = 0u;
                                st.directPresentWorldTexDemandShrunkExtent[wi] =
                                    static_cast<std::uint16_t>(std::min<U32>(newExtent, 65535u));
                                st.directPresentWorldTexDemandShrunkKind[wi] =
                                    static_cast<std::uint8_t>(WorldTexDemandShrinkKind::Unseen);
                                const U64 accumSaved =
                                    static_cast<U64>(st.directPresentWorldTexDemandShrunkSavedBytes[wi]) + savedBytes;
                                st.directPresentWorldTexDemandShrunkSavedBytes[wi] =
                                    static_cast<U32>(std::min<U64>(accumSaved, 0xFFFFFFFFull));
                                sWorldTexDemandMipShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
                                sWorldTexDemandMipShrinksUnseen.fetch_add(1u, std::memory_order_relaxed);
                                sWorldTexDemandMipSavedBytesTotal.fetch_add(savedBytes, std::memory_order_relaxed);
                                sWorldTexDemandMipNetSavedBytes.fetch_add(
                                    static_cast<std::int64_t>(savedBytes), std::memory_order_relaxed);
                                retiredBytes += savedBytes;
                                ++budgetShrinksThisSweep;
                                continue;
                            }
                        }
                        retireCleanWorldTexSlotLocked(wi, srvDescFallback, physBytes, slotBytes, allocBytes);
                        retiredBytes += physBytes;
                        if (sSweepCandidates[candIdx].rank.tier == 3u)
                        {
                            sWorldTexVramPressureEvictionsTotal.fetch_add(1u, std::memory_order_relaxed);
                        }
                    }
                }
                if (budgetShrinksThisSweep > 0u)
                {
                    st.worldTexCommitSerialAtomic.fetch_add(1u, std::memory_order_release);
                }
                sWorldBudgetEvictionHistory.sweepPeak = std::max(sWorldBudgetEvictionHistory.sweepPeak,
                    st.worldGpuBudgetEvictionsTotal - evictionsBefore);
                sWorldBudgetSweepPeakRetiredBytes = std::max(sWorldBudgetSweepPeakRetiredBytes, retiredBytes);
                if (pacedBudgetSweep)
                {
                    const bool madeEvictionProgress =
                        (st.worldGpuBudgetEvictionsTotal > evictionsBefore) || (budgetShrinksThisSweep > 0u);
                    sWorldBudgetSweepNextSlot = (madeEvictionProgress && sweepStillOverTarget() && candIdx < sSweepCandidates.size())
                        ? 0u : kDirectNativeWorldTexSlotCount;
                }
            }
            else if (pacedBudgetSweep)
            {
                sWorldBudgetSweepNextSlot = kDirectNativeWorldTexSlotCount;
            }
        }
        flushEvictedWorldTexWarmHoldsUnlocked();

        auto texUploadElapsedMsNow = [&tTexUpload0]() noexcept -> double {
            return std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - tTexUpload0).count();
        };
        if (!frameHeadlessFlag &&
            (budgetSweepSerial & 31u) == 16u &&
            st.worldTexTrackedSubmissions >= 600u &&
            st.directPresentDevice != nullptr &&
            (!st.directPresentWorldStarted || texUploadElapsedMsNow() < 0.75))
        {
            WorldTexRegistryLockGuard regLock(st);
            static U64 sLastProactiveObservedReuploads = 0u;
            static U64 sProactiveReuploadCooldownUntilSerial = 0u;
            if (sWorldBudgetEvictionHistory.reuploads > sLastProactiveObservedReuploads)
            {
                const U64 deltaReups = sWorldBudgetEvictionHistory.reuploads - sLastProactiveObservedReuploads;
                sLastProactiveObservedReuploads = sWorldBudgetEvictionHistory.reuploads;
                if (deltaReups >= 16u)
                {
                    sProactiveReuploadCooldownUntilSerial = budgetSweepSerial + 600u;
                }
            }
            const U64 dxgiBudget = st.lastMemoryStats.dxgiLocalBudgetBytes;
            const U64 dxgiUsage = st.lastMemoryStats.dxgiLocalUsageBytes;
            const U64 dxgiHeadroom = (dxgiBudget > dxgiUsage) ? (dxgiBudget - dxgiUsage) : 0u;
            constexpr U64 kProactiveColdFloorBytes = 4096ull * 1024ull * 1024ull;
            constexpr U64 kProactiveColdHighBytes = 5120ull * 1024ull * 1024ull;
            const bool dxgiHeadroomLow = (dxgiBudget > 0u) && (dxgiHeadroom < kWorldTexPressureTrimHeadroomBytes);
            const U32 proactiveMaxEvictionsPerSweep = dxgiHeadroomLow ? 64u : 32u;
            const U64 proactiveMaxBytesPerSweep = dxgiHeadroomLow
                ? (96ull * 1024ull * 1024ull)
                : (48ull * 1024ull * 1024ull);
            const U64 maxResidentWorldTexBytes = directNativeEffectiveWorldTexBudgetBytes(
                dxgiBudget, dxgiUsage, st.residentWorldTexGpuBytes);
            const U64 proactiveTriggerBytes = std::max<U64>(
                kProactiveColdHighBytes, (maxResidentWorldTexBytes * 88u) / 100u);
            if (budgetSweepSerial >= sProactiveReuploadCooldownUntilSerial &&
                st.residentWorldTexGpuBytes > kProactiveColdFloorBytes &&
                (dxgiHeadroomLow || st.residentWorldTexGpuBytes > proactiveTriggerBytes))
            {
                const U64 curTexCheckFrame = activeViewerFrameCount64();
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDescFallback = {};
                srvDescFallback.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDescFallback.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDescFallback.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDescFallback.Texture2D.MostDetailedMip = 0u;
                srvDescFallback.Texture2D.MipLevels = 1u;

                struct ProactiveColdCandidate
                {
                    WorldTexEvictionRank rank{};
                    U32 wi = 0u;
                };
                static thread_local std::vector<ProactiveColdCandidate> sProactiveColdCandidates;
                sProactiveColdCandidates.clear();
                for (std::size_t wordIdx = 0u; wordIdx < st.occupiedWorldTexSlotBits.size(); ++wordIdx)
                {
                    U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                    while (occWord != 0u)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, occWord);
                        occWord &= (occWord - 1ull);
                        const U32 cwi = static_cast<U32>(wordIdx * 64u + bit);
                        if (cwi >= kDirectNativeWorldTexSlotCount ||
                            !st.directPresentWorldTexD3D12[cwi] ||
                            st.directPresentWorldTexDirty[cwi])
                        {
                            continue;
                        }
                        const bool packetExpected = pktSceneTexPacket.matchesWorldSlotKey(
                            firedodoWorldTexPoolIdxToSrvSlot(cwi), st.directPresentWorldTexKey[cwi]);
                        if (packetExpected)
                        {
                            continue;
                        }
                        const WorldTexEvictionRank rank = classifyWorldTexSlotEvictionRank(
                            st, cwi, curTexCheckFrame, &pktSceneTexPacket, false);
                        if (!rank.eligible(false))
                        {
                            continue;
                        }
                        const U64 submittedFrame = (st.worldTexLastSubmittedFrame[cwi] > 0u)
                            ? (st.worldTexLastSubmittedFrame[cwi] - 1u)
                            : 0u;
                        const U64 lastActiveFrame = std::max(
                            st.directPresentWorldTexLastUsedFrame[cwi],
                            std::max(submittedFrame, st.worldTexUploadedFrame[cwi]));
                        const bool coldTooYoung = dxgiHeadroomLow
                            ? (curTexCheckFrame <= lastActiveFrame + 600u)
                            : (curTexCheckFrame <= lastActiveFrame + 1800u);
                        if (coldTooYoung)
                        {
                            continue;
                        }
                        if (rank.tier <= 2u)
                        {
                            sProactiveColdCandidates.push_back({rank, cwi});
                        }
                    }
                }
                std::sort(
                    sProactiveColdCandidates.begin(),
                    sProactiveColdCandidates.end(),
                    [](const ProactiveColdCandidate& a, const ProactiveColdCandidate& b) noexcept {
                        if (a.rank < b.rank) return true;
                        if (b.rank < a.rank) return false;
                        return a.wi < b.wi;
                    });
                U32 proactiveEvicted = 0u;
                U64 proactiveBytes = 0u;
                constexpr U32 kMaxProactiveProbationMarksPerSweep = 128u;
                U32 proactiveProbationMarksThisSweep = 0u;
                const bool proactiveGovSevere =
                    (sUnifiedVramGovernorAtomics.level.load(std::memory_order_relaxed) >=
                     static_cast<U32>(firedodo_d3d12_vram_governor::VramGovernorLevel::Severe));
                for (std::size_t ci = 0u;
                     ci < sProactiveColdCandidates.size() &&
                     proactiveEvicted < proactiveMaxEvictionsPerSweep &&
                     proactiveBytes < proactiveMaxBytesPerSweep &&
                     st.residentWorldTexGpuBytes > kProactiveColdFloorBytes;
                     ++ci)
                {
                    const U32 wi = sProactiveColdCandidates[ci].wi;
                    if (!st.directPresentWorldTexD3D12[wi] || st.directPresentWorldTexDirty[wi])
                    {
                        continue;
                    }
                    const U32 tw = st.directPresentWorldTexWidth[wi] ? static_cast<U32>(st.directPresentWorldTexWidth[wi]) : 256u;
                    const U32 th = st.directPresentWorldTexHeight[wi] ? static_cast<U32>(st.directPresentWorldTexHeight[wi]) : 256u;
                    const U64 slotBytes = st.directPresentWorldTexGpuBytes[wi]
                        ? static_cast<U64>(st.directPresentWorldTexGpuBytes[wi])
                        : (static_cast<U64>(tw) * th * 4u);
                    const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                    const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX) ? allocBytes : slotBytes;
                    if (proactiveBytes != 0u && physBytes > proactiveMaxBytesPerSweep - proactiveBytes)
                    {
                        break;
                    }
                    // R93 (Gap G9): Pre-eviction probation grace window rescues proactive cold candidates
                    // that get drawn again before retirement (bypassed when Governor Severe/Critical or dxgiHeadroomLow).
                    const U64 pSubFrame = (st.worldTexLastSubmittedFrame[wi] > 0u)
                        ? (st.worldTexLastSubmittedFrame[wi] - 1u)
                        : 0u;
                    const U64 pLastActive = std::max(
                        st.directPresentWorldTexLastUsedFrame[wi],
                        std::max(pSubFrame, st.worldTexUploadedFrame[wi]));
                    const auto pProbDecision = sWorldTexEvictionProbationTracker.evaluateCandidate(
                        st.directPresentWorldTexKey[wi],
                        curTexCheckFrame,
                        pLastActive,
                        physBytes,
                        proactiveGovSevere || dxgiHeadroomLow);
                    if (pProbDecision != firedodo_d3d12_vram_governor::EvictionProbationTracker::Decision::AllowEvict)
                    {
                        if (pProbDecision == firedodo_d3d12_vram_governor::EvictionProbationTracker::Decision::MarkProbation &&
                            ++proactiveProbationMarksThisSweep >= kMaxProactiveProbationMarksPerSweep)
                        {
                            break;
                        }
                        continue;
                    }
                    retireCleanWorldTexSlotLocked(wi, srvDescFallback, physBytes, slotBytes, allocBytes);
                    ++proactiveEvicted;
                    proactiveBytes += physBytes;
                }
            }
        }
        flushEvictedWorldTexWarmHoldsUnlocked();

        // Round 40 + Paket B: Live GPU BC1/BC3/BC5/BC7/RGBA8 top-mip trimming under DXGI VRAM pressure.
        // Unlike eviction (which drops slots and causes immediate 1K/2K re-upload thrashing),
        // dropping mip 0 via CopyTextureRegion keeps the texture valid and resident at 25% VRAM.
        const U32 govTrimMask = sUnifiedVramGovernorAtomics.pressureTrimCadenceMask.load(std::memory_order_relaxed);
        const U32 effTrimCadenceMask = (govTrimMask > 0u && govTrimMask <= 15u) ? govTrimMask : 15u;
        const bool pressureTrimFrameDue =
            ((budgetSweepSerial & effTrimCadenceMask) == (4u & effTrimCadenceMask));
        if (pressureTrimFrameDue &&
            st.directPresentWorldStarted &&
            st.directPresentDevice &&
            cmdList &&
            st.directPresentSrvMasterHeap &&
            !st.localProbePendingScene &&
            texUploadElapsedMsNow() < 0.75)
        {
            const U64 dxgiBudget = st.lastMemoryStats.dxgiLocalBudgetBytes;
            const U64 dxgiUsage = st.lastMemoryStats.dxgiLocalUsageBytes;
            const U64 maxWorldBytes = directNativeEffectiveWorldTexBudgetBytes(
                dxgiBudget, dxgiUsage, st.residentWorldTexGpuBytes);
            const U64 effectiveWorldBytes = worldTexBytesAgainstBudget(
                st.residentWorldTexGpuBytes,
                D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast(),
                dxgiBudget,
                dxgiUsage);
            if (worldTexPressureMipTrimActive(dxgiBudget, dxgiUsage, effectiveWorldBytes, maxWorldBytes))
            {
                const U64 headroom = (dxgiBudget > dxgiUsage) ? (dxgiBudget - dxgiUsage) : 0u;
                const bool govAllowDrawnSevere =
                    (sUnifiedVramGovernorAtomics.pressureTrimAllowDrawnSevere.load(std::memory_order_relaxed) != 0u);
                const bool severePressure =
                    (headroom < kWorldTexPressureSevereHeadroomBytes) || govAllowDrawnSevere;
                const U64 curTexCheckFrame = activeViewerFrameCount64();

                struct PressureTrimCand
                {
                    U64 allocBytes = 0u;
                    U32 wi = 0u;
                };
                static thread_local std::vector<PressureTrimCand> sPressureTrimCands;
                sPressureTrimCands.clear();

                WorldTexRegistryLockGuard regLock(st);
                const U64 curDemandEpoch = ++st.worldTexDemandEpochSerial;
                if (st.worldTexDemandCooldownUntilEpochByKey.size() > 8192u)
                {
                    for (auto itCd = st.worldTexDemandCooldownUntilEpochByKey.begin();
                         itCd != st.worldTexDemandCooldownUntilEpochByKey.end();)
                    {
                        if (itCd->second <= curDemandEpoch)
                        {
                            itCd = st.worldTexDemandCooldownUntilEpochByKey.erase(itCd);
                        }
                        else
                        {
                            ++itCd;
                        }
                    }
                }
                for (std::size_t wordIdx = 0u; wordIdx < st.occupiedWorldTexSlotBits.size(); ++wordIdx)
                {
                    U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                    while (occWord != 0u)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, occWord);
                        occWord &= (occWord - 1ull);
                        const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                        if (wi >= kDirectNativeWorldTexSlotCount) continue;
                        ID3D12Resource* const oldTex = st.directPresentWorldTexD3D12[wi];
                        const U64 key = st.directPresentWorldTexKey[wi];
                        if (!oldTex || key == 0u ||
                            st.directPresentWorldTexDirty[wi] ||
                            !st.directPresentWorldTexResourceInSrvState[wi] ||
                            st.directPresentWorldTexFirstResidentMip[wi] != 0u ||
                            wasWorldTexUploadRecorded(wi) ||
                            isPinnedWorldTexKey(key) ||
                            isWorldTexSlotHudProtected(st, wi, curTexCheckFrame) ||
                            worldTextureMipSourceCapturedByProbe(st, oldTex))
                        {
                            continue;
                        }
                        const bool forceTrimTest = worldTexPressureMipTrimForceTestEnabled();
                        if (!forceTrimTest &&
                            !worldTexPressureMipTrimEligible(
                                st.directPresentWorldTexSubmittedExtent[wi],
                                curTexCheckFrame,
                                st.worldTexLastSubmittedFrame[wi],
                                st.worldTexUploadedFrame[wi],
                                severePressure))
                        {
                            continue;
                        }
                        const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                        const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX)
                            ? allocBytes
                            : static_cast<U64>(st.directPresentWorldTexGpuBytes[wi]);
                        if (forceTrimTest || physBytes >= (256ull * 1024ull))
                        {
                            sPressureTrimCands.push_back({physBytes, wi});
                        }
                    }
                }
                const U32 govTrimMaxTex = std::max<U32>(
                    4u, sUnifiedVramGovernorAtomics.pressureTrimMaxTextures.load(std::memory_order_relaxed));
                const U64 govTrimMaxBytes = std::max<U64>(
                    8ull * 1024ull * 1024ull,
                    sUnifiedVramGovernorAtomics.pressureTrimMaxNewBytes.load(std::memory_order_relaxed));
                const std::size_t candKeepCount = std::max<std::size_t>(16u, static_cast<std::size_t>(govTrimMaxTex) * 2u);
                if (sPressureTrimCands.size() > candKeepCount)
                {
                    std::partial_sort(
                        sPressureTrimCands.begin(),
                        sPressureTrimCands.begin() + static_cast<std::ptrdiff_t>(candKeepCount),
                        sPressureTrimCands.end(),
                        [](const PressureTrimCand& a, const PressureTrimCand& b) noexcept {
                            return a.allocBytes > b.allocBytes;
                        });
                    sPressureTrimCands.resize(candKeepCount);
                }
                else
                {
                    std::sort(
                        sPressureTrimCands.begin(),
                        sPressureTrimCands.end(),
                        [](const PressureTrimCand& a, const PressureTrimCand& b) noexcept {
                            return a.allocBytes > b.allocBytes;
                        });
                }

                U32 trimmedCount = 0u;
                U64 trimmedNewBytes = 0u;
                const U32 baseMaxPressureMipTrims = severePressure ? 10u : 4u;
                const U64 baseMaxPressureMipTrimNewBytes =
                    severePressure ? (16ull * 1024ull * 1024ull) : (8ull * 1024ull * 1024ull);
                const U32 effectiveMaxPressureMipTrims =
                    std::max(baseMaxPressureMipTrims, govTrimMaxTex);
                const U64 effectiveMaxPressureMipTrimNewBytes =
                    std::max(baseMaxPressureMipTrimNewBytes, govTrimMaxBytes);
                const auto trimStartTime = std::chrono::steady_clock::now();
                for (const auto& cand : sPressureTrimCands)
                {
                    if (trimmedCount >= effectiveMaxPressureMipTrims ||
                        trimmedNewBytes >= effectiveMaxPressureMipTrimNewBytes)
                    {
                        break;
                    }
                    if (trimmedCount > 0u)
                    {
                        const double elapsedMs = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - trimStartTime).count();
                        if (elapsedMs >= (govAllowDrawnSevere ? 1.5 : 1.25)) break;
                    }
                    U64 newPhysBytes = 0u;
                    U64 savedBytes = 0u;
                    U32 newExtent = 0u;
                    if (!trimWorldTexSlotOneMipLocked(
                            cand.wi, cand.allocBytes, curTexCheckFrame, true,
                            newPhysBytes, savedBytes, newExtent))
                    {
                        continue;
                    }
                    st.directPresentWorldTexOverGoalEpochs[cand.wi] = 0u;
                    trimmedNewBytes += newPhysBytes;
                    ++trimmedCount;
                    sWorldTexPressureMipTrimsTotal.fetch_add(1u, std::memory_order_relaxed);
                    sWorldTexPressureMipSavedBytesTotal.fetch_add(savedBytes, std::memory_order_relaxed);
                }
                if (trimmedCount > 0u)
                {
                    st.worldTexCommitSerialAtomic.fetch_add(1u, std::memory_order_release);
                }
            }
            flushEvictedWorldTexWarmHoldsUnlocked();
        }

        // R115 (Punkt 5): Demand-driven bidirectional world texture mip shrink with hysteresis.
        // Every ~2 seconds, evaluate per-slot demand (owner class + max screen goal) and increment
        // hysteresis epochs for ImpOnly, Unseen, >= 2-mip over-goal, and (>= 75% budget) 1-mip over-goal
        // slots. Gentle background CopyTextureRegion trims drop 1 mip (-75% VRAM) while keeping slots
        // 100% resident and never shrinking SelfAv or Terrain.
        if (st.directPresentWorldStarted && worldTexDemandMipShrinkEnabled())
        {
            static thread_local bool sDemandEpochInit = false;
            static thread_local std::chrono::steady_clock::time_point sLastDemandEpochTime{};
            const auto nowDemandTp = std::chrono::steady_clock::now();
            if (!sDemandEpochInit)
            {
                sDemandEpochInit = true;
                sLastDemandEpochTime = nowDemandTp;
            }
            else if (std::chrono::duration_cast<std::chrono::milliseconds>(nowDemandTp - sLastDemandEpochTime).count() >= 2000)
            {
                sLastDemandEpochTime = nowDemandTp;
                const U64 dxgiBudgetDem = st.lastMemoryStats.dxgiLocalBudgetBytes;
                const U64 dxgiUsageDem = st.lastMemoryStats.dxgiLocalUsageBytes;
                const U64 maxWorldDem = directNativeEffectiveWorldTexBudgetBytes(
                    dxgiBudgetDem, dxgiUsageDem, st.residentWorldTexGpuBytes);
                const U64 effWorldDem = worldTexBytesAgainstBudget(
                    st.residentWorldTexGpuBytes,
                    D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast(),
                    dxgiBudgetDem,
                    dxgiUsageDem);
                const bool softBudgetTier =
                    (maxWorldDem > 0u) && (effWorldDem * 100ull >= maxWorldDem * 75ull);
                const U64 curEpochViewerFrame = activeViewerFrameCount64();
                constexpr U64 kDemandRecentGpuActiveFrames = 180u;

                WorldTexRegistryLockGuard regLock(st);
                const U64 curDemandEpoch = ++st.worldTexDemandEpochSerial;
                if (st.worldTexDemandCooldownUntilEpochByKey.size() > 8192u)
                {
                    for (auto itCd = st.worldTexDemandCooldownUntilEpochByKey.begin();
                         itCd != st.worldTexDemandCooldownUntilEpochByKey.end();)
                    {
                        if (itCd->second <= curDemandEpoch)
                        {
                            itCd = st.worldTexDemandCooldownUntilEpochByKey.erase(itCd);
                        }
                        else
                        {
                            ++itCd;
                        }
                    }
                }
                for (std::size_t wordIdx = 0u; wordIdx < st.occupiedWorldTexSlotBits.size(); ++wordIdx)
                {
                    U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                    while (occWord != 0u)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, occWord);
                        occWord &= (occWord - 1ull);
                        const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                        if (wi >= kDirectNativeWorldTexSlotCount) continue;
                        std::uint8_t ownerMask =
                            st.directPresentWorldTexDemandOwnerMaskAtomic[wi].exchange(0u, std::memory_order_relaxed);
                        const U32 maxGoal = static_cast<U32>(
                            st.directPresentWorldTexDemandMaxGoalDimAtomic[wi].exchange(0u, std::memory_order_relaxed));
                        const U32 curExtent = st.directPresentWorldTexSubmittedExtent[wi];
                        if (!st.directPresentWorldTexD3D12[wi] ||
                            st.directPresentWorldTexKey[wi] == 0u ||
                            curExtent == 0u)
                        {
                            st.directPresentWorldTexOverGoalEpochs[wi] = 0u;
                            st.directPresentWorldTexDemandShrinkKind[wi] = 0u;
                            st.directPresentWorldTexDemandTargetDim[wi] = 0u;
                            continue;
                        }
                        if (isWorldTexSlotHudProtected(st, wi, curEpochViewerFrame))
                        {
                            ownerMask |= kWorldTexOwnerBitHud;
                        }
                        if (ownerMask == 0u)
                        {
                            // Never misclassify a slot as Unseen if a retained GPU draw path
                            // (static octree, water, sky, particles) actually drew it recently.
                            const U64 lastSubFrame = (st.worldTexLastSubmittedFrame[wi] > 0u)
                                ? (st.worldTexLastSubmittedFrame[wi] - 1u)
                                : 0u;
                            const U64 lastGpuActive = std::max(
                                st.directPresentWorldTexLastUsedFrame[wi], lastSubFrame);
                            if (lastGpuActive != 0u &&
                                curEpochViewerFrame <= lastGpuActive + kDemandRecentGpuActiveFrames)
                            {
                                ownerMask = kWorldTexOwnerBitWorld;
                            }
                        }
                        const U32 prevShrunkExt = static_cast<U32>(st.directPresentWorldTexDemandShrunkExtent[wi]);
                        const U64 slotTexKey = st.directPresentWorldTexKey[wi];
                        if (prevShrunkExt != 0u && curExtent > prevShrunkExt)
                        {
                            // Slot re-upgraded back up after a demand shrink: engage ~60s per-key
                            // anti-oscillation cooldown (survives eviction+reupload) and update net saved bytes.
                            sWorldTexDemandMipReupgradesTotal.fetch_add(1u, std::memory_order_relaxed);
                            switch (static_cast<WorldTexDemandShrinkKind>(st.directPresentWorldTexDemandShrunkKind[wi]))
                            {
                            case WorldTexDemandShrinkKind::ImpostorOnly:
                                sWorldTexDemandMipReupgradesImpOnly.fetch_add(1u, std::memory_order_relaxed);
                                break;
                            case WorldTexDemandShrinkKind::OverGoal2Mip:
                                sWorldTexDemandMipReupgradesOver2Mip.fetch_add(1u, std::memory_order_relaxed);
                                break;
                            case WorldTexDemandShrinkKind::Unseen:
                                sWorldTexDemandMipReupgradesUnseen.fetch_add(1u, std::memory_order_relaxed);
                                break;
                            case WorldTexDemandShrinkKind::OverGoal1MipSoft:
                                sWorldTexDemandMipReupgradesOver1MipSoft.fetch_add(1u, std::memory_order_relaxed);
                                break;
                            default:
                                break;
                            }
                            const U32 prevSavedBytes = st.directPresentWorldTexDemandShrunkSavedBytes[wi];
                            if (prevSavedBytes > 0u)
                            {
                                sWorldTexDemandMipNetSavedBytes.fetch_sub(
                                    static_cast<std::int64_t>(prevSavedBytes), std::memory_order_relaxed);
                            }
                            if (slotTexKey != 0u)
                            {
                                st.worldTexDemandCooldownUntilEpochByKey[slotTexKey] =
                                    curDemandEpoch + static_cast<U64>(kDemandMipShrinkCooldownEpochs);
                            }
                            st.directPresentWorldTexDemandShrunkExtent[wi] = 0u;
                            st.directPresentWorldTexDemandShrunkKind[wi] = 0u;
                            st.directPresentWorldTexDemandShrunkSavedBytes[wi] = 0u;
                            st.directPresentWorldTexDemandCooldownEpochs[wi] = kDemandMipShrinkCooldownEpochs;
                            st.directPresentWorldTexOverGoalEpochs[wi] = 0u;
                            st.directPresentWorldTexDemandShrinkKind[wi] = 0u;
                            st.directPresentWorldTexDemandTargetDim[wi] = 0u;
                            continue;
                        }
                        bool keyCooldownActive = false;
                        if (slotTexKey != 0u && !st.worldTexDemandCooldownUntilEpochByKey.empty())
                        {
                            const auto itCd = st.worldTexDemandCooldownUntilEpochByKey.find(slotTexKey);
                            if (itCd != st.worldTexDemandCooldownUntilEpochByKey.end())
                            {
                                if (itCd->second > curDemandEpoch)
                                {
                                    keyCooldownActive = true;
                                }
                                else
                                {
                                    st.worldTexDemandCooldownUntilEpochByKey.erase(itCd);
                                }
                            }
                        }
                        if (st.directPresentWorldTexDemandCooldownEpochs[wi] > 0u || keyCooldownActive)
                        {
                            if (st.directPresentWorldTexDemandCooldownEpochs[wi] > 0u)
                            {
                                --st.directPresentWorldTexDemandCooldownEpochs[wi];
                            }
                            st.directPresentWorldTexOverGoalEpochs[wi] = 0u;
                            st.directPresentWorldTexDemandShrinkKind[wi] = 0u;
                            st.directPresentWorldTexDemandTargetDim[wi] = 0u;
                            continue;
                        }
                        const WorldTexDemandShrinkPlan basePlan = firedodoEvaluateWorldTexDemandShrinkTarget(
                            curExtent, ownerMask, maxGoal, softBudgetTier);
                        const std::uint8_t gpuMinMip = firedodoQueryWorldTexPoolGpuMipFeedback(wi);
                        const WorldTexDemandShrinkPlan plan = firedodoRefineDemandShrinkPlanWithGpuFeedback(
                            basePlan, curExtent, gpuMinMip);
                        // Two of three textures that were shrunk because nobody looked at them had to be loaded again.
                        // Only do that when the room is needed.
                        if (plan.kind == WorldTexDemandShrinkKind::None ||
                            (plan.kind == WorldTexDemandShrinkKind::Unseen && !softBudgetTier))
                        {
                            st.directPresentWorldTexOverGoalEpochs[wi] = 0u;
                            st.directPresentWorldTexDemandShrinkKind[wi] = 0u;
                            st.directPresentWorldTexDemandTargetDim[wi] = 0u;
                        }
                        else
                        {
                            if (st.directPresentWorldTexOverGoalEpochs[wi] < 255u)
                            {
                                ++st.directPresentWorldTexOverGoalEpochs[wi];
                            }
                            st.directPresentWorldTexDemandShrinkKind[wi] = static_cast<std::uint8_t>(plan.kind);
                            st.directPresentWorldTexDemandTargetDim[wi] = static_cast<std::uint16_t>(plan.targetDim);
                        }
                    }
                }
            }

            const U64 dxgiBudgetShrinkNow = st.lastMemoryStats.dxgiLocalBudgetBytes;
            const U64 dxgiUsageShrinkNow = st.lastMemoryStats.dxgiLocalUsageBytes;
            const U64 maxWorldShrinkNow = directNativeEffectiveWorldTexBudgetBytes(
                dxgiBudgetShrinkNow, dxgiUsageShrinkNow, st.residentWorldTexGpuBytes);
            const U64 effWorldShrinkNow = worldTexBytesAgainstBudget(
                st.residentWorldTexGpuBytes,
                D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast(),
                dxgiBudgetShrinkNow,
                dxgiUsageShrinkNow);
            // When world textures approach or exceed >=90% of their VRAM budget target (e.g. heavy
            // clubs with thousands of over-goal textures), accelerate demand mip-shrink cadence and
            // per-sweep throughput so excess mips drain smoothly BEFORE DXR hits vram-pressure.
            const bool highWorldBudgetPressure =
                (maxWorldShrinkNow > 0u) && (effWorldShrinkNow * 100ull >= maxWorldShrinkNow * 90ull);
            const bool demandShrinkFrameDue =
                !pressureTrimFrameDue &&
                (highWorldBudgetPressure ? ((budgetSweepSerial & 3u) == 2u) : ((budgetSweepSerial & 7u) == 2u));
            if (demandShrinkFrameDue &&
                st.directPresentDevice &&
                cmdList &&
                st.directPresentSrvMasterHeap &&
                !st.localProbePendingScene &&
                texUploadElapsedMsNow() < 0.75)
            {
                const U64 curTexCheckFrame = activeViewerFrameCount64();
                constexpr U64 kDemandShrinkMinUploadAgeFrames = 300u;
                struct DemandShrinkCand
                {
                    U64 allocBytes = 0u;
                    U32 wi = 0u;
                    std::uint8_t kind = 0u;
                };
                static thread_local std::array<std::vector<DemandShrinkCand>, 4u> sDemandShrinkBuckets;
                for (auto& b : sDemandShrinkBuckets) b.clear();
                static thread_local std::vector<DemandShrinkCand> sDemandShrinkCands;
                sDemandShrinkCands.clear();

                {
                    WorldTexRegistryLockGuard regLock(st);
                    for (std::size_t wordIdx = 0u; wordIdx < st.occupiedWorldTexSlotBits.size(); ++wordIdx)
                    {
                        U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                        while (occWord != 0u)
                        {
                            unsigned long bit = 0ul;
                            _BitScanForward64(&bit, occWord);
                            occWord &= (occWord - 1ull);
                            const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                            if (wi >= kDirectNativeWorldTexSlotCount) continue;
                            const std::uint8_t kindRaw = st.directPresentWorldTexDemandShrinkKind[wi];
                            if (kindRaw == 0u) continue;
                            const auto kind = static_cast<WorldTexDemandShrinkKind>(kindRaw);
                            std::uint8_t reqEpochs = 255u;
                            std::size_t bucketIdx = 0u;
                            switch (kind)
                            {
                            case WorldTexDemandShrinkKind::ImpostorOnly:
                                reqEpochs = kDemandMipShrinkImpOnlyEpochs;
                                bucketIdx = 0u;
                                break;
                            case WorldTexDemandShrinkKind::OverGoal2Mip:
                                reqEpochs = kDemandMipShrinkOver2MipEpochs;
                                bucketIdx = 1u;
                                break;
                            case WorldTexDemandShrinkKind::Unseen:
                                reqEpochs = kDemandMipShrinkUnseenEpochs;
                                bucketIdx = 2u;
                                break;
                            case WorldTexDemandShrinkKind::OverGoal1MipSoft:
                                reqEpochs = kDemandMipShrinkOver1MipSoftEpochs;
                                bucketIdx = 3u;
                                break;
                            default:
                                continue;
                            }
                            if (st.directPresentWorldTexOverGoalEpochs[wi] < reqEpochs) continue;
                            const U32 curExtent = st.directPresentWorldTexSubmittedExtent[wi];
                            const U32 targetDim = static_cast<U32>(st.directPresentWorldTexDemandTargetDim[wi]);
                            if (curExtent < 512u || targetDim == 0u || curExtent <= targetDim) continue;
                            ID3D12Resource* const oldTex = st.directPresentWorldTexD3D12[wi];
                            const U64 key = st.directPresentWorldTexKey[wi];
                            if (!oldTex || key == 0u ||
                                st.directPresentWorldTexDirty[wi] ||
                                !st.directPresentWorldTexResourceInSrvState[wi] ||
                                st.directPresentWorldTexFirstResidentMip[wi] != 0u ||
                                wasWorldTexUploadRecorded(wi) ||
                                isPinnedWorldTexKey(key) ||
                                worldTextureMipSourceCapturedByProbe(st, oldTex))
                            {
                                continue;
                            }
                            const U64 lastUpFrame = st.worldTexUploadedFrame[wi];
                            if (lastUpFrame != 0u && curTexCheckFrame <= lastUpFrame + kDemandShrinkMinUploadAgeFrames)
                            {
                                continue;
                            }
                            const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                            const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX)
                                ? allocBytes
                                : static_cast<U64>(st.directPresentWorldTexGpuBytes[wi]);
                            if (physBytes >= (128ull * 1024ull))
                            {
                                sDemandShrinkBuckets[bucketIdx].push_back({physBytes, wi, kindRaw});
                            }
                        }
                    }

                    // Fair per-bucket interleaving (largest first in each bucket) so ImpOnly/Unseen
                    // cannot starve visible OverGoal2Mip and OverGoal1MipSoft candidates.
                    auto bytesDesc = [](const DemandShrinkCand& a, const DemandShrinkCand& b) noexcept {
                        return a.allocBytes > b.allocBytes;
                    };
                    const std::size_t perBucketKeep = highWorldBudgetPressure ? 8u : 4u;
                    for (auto& b : sDemandShrinkBuckets)
                    {
                        if (b.size() > perBucketKeep)
                        {
                            std::partial_sort(
                                b.begin(),
                                b.begin() + static_cast<std::ptrdiff_t>(perBucketKeep),
                                b.end(),
                                bytesDesc);
                            b.resize(perBucketKeep);
                        }
                        else
                        {
                            std::sort(b.begin(), b.end(), bytesDesc);
                        }
                    }
                    const std::size_t demandCandKeepCount = highWorldBudgetPressure ? 16u : 8u;
                    for (std::size_t round = 0u; round < perBucketKeep && sDemandShrinkCands.size() < demandCandKeepCount; ++round)
                    {
                        for (std::size_t bi = 0u; bi < sDemandShrinkBuckets.size() && sDemandShrinkCands.size() < demandCandKeepCount; ++bi)
                        {
                            if (round < sDemandShrinkBuckets[bi].size())
                            {
                                sDemandShrinkCands.push_back(sDemandShrinkBuckets[bi][round]);
                            }
                        }
                    }

                    U32 demandTrimmedCount = 0u;
                    U64 demandTrimmedNewBytes = 0u;
                    const U32 maxDemandMipShrinksPerSweep = highWorldBudgetPressure ? 12u : 6u;
                    const U64 maxDemandMipShrinkNewBytesPerSweep =
                        highWorldBudgetPressure ? (16ull * 1024ull * 1024ull) : (8ull * 1024ull * 1024ull);
                    const double demandTrimTimeCapMs = highWorldBudgetPressure ? 1.25 : 0.75;
                    const auto demandTrimStart = std::chrono::steady_clock::now();
                    for (const auto& cand : sDemandShrinkCands)
                    {
                        if (demandTrimmedCount >= maxDemandMipShrinksPerSweep ||
                            demandTrimmedNewBytes >= maxDemandMipShrinkNewBytesPerSweep)
                        {
                            break;
                        }
                        if (demandTrimmedCount > 0u)
                        {
                            const double elapsedMs = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - demandTrimStart).count();
                            if (elapsedMs >= demandTrimTimeCapMs) break;
                        }
                        U64 newPhysBytes = 0u;
                        U64 savedBytes = 0u;
                        U32 newExtent = 0u;
                        if (!trimWorldTexSlotOneMipLocked(
                                cand.wi, cand.allocBytes, curTexCheckFrame, false,
                                newPhysBytes, savedBytes, newExtent))
                        {
                            // R124 (Granskning 3.4): Do not leave a failing slot pinned in the top
                            // shrink bucket forever; clear its pending shrink and apply a short backoff.
                            sWorldTexDemandMipTrimFailsTotal.fetch_add(1u, std::memory_order_relaxed);
                            st.directPresentWorldTexOverGoalEpochs[cand.wi] = 0u;
                            st.directPresentWorldTexDemandShrinkKind[cand.wi] = 0u;
                            st.directPresentWorldTexDemandTargetDim[cand.wi] = 0u;
                            st.directPresentWorldTexDemandCooldownEpochs[cand.wi] =
                                std::max<std::uint8_t>(st.directPresentWorldTexDemandCooldownEpochs[cand.wi], 4u);
                            continue;
                        }
                        st.directPresentWorldTexOverGoalEpochs[cand.wi] = 0u;
                        st.directPresentWorldTexDemandShrunkExtent[cand.wi] =
                            static_cast<std::uint16_t>(std::min<U32>(newExtent, 65535u));
                        st.directPresentWorldTexDemandShrunkKind[cand.wi] = cand.kind;
                        const U64 accumSaved =
                            static_cast<U64>(st.directPresentWorldTexDemandShrunkSavedBytes[cand.wi]) + savedBytes;
                        st.directPresentWorldTexDemandShrunkSavedBytes[cand.wi] =
                            static_cast<U32>(std::min<U64>(accumSaved, 0xFFFFFFFFull));
                        if (newExtent <= static_cast<U32>(st.directPresentWorldTexDemandTargetDim[cand.wi]))
                        {
                            st.directPresentWorldTexDemandShrinkKind[cand.wi] = 0u;
                            st.directPresentWorldTexDemandTargetDim[cand.wi] = 0u;
                        }
                        demandTrimmedNewBytes += newPhysBytes;
                        ++demandTrimmedCount;
                        sWorldTexDemandMipShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
                        sWorldTexDemandMipSavedBytesTotal.fetch_add(savedBytes, std::memory_order_relaxed);
                        sWorldTexDemandMipNetSavedBytes.fetch_add(
                            static_cast<std::int64_t>(savedBytes), std::memory_order_relaxed);
                        switch (static_cast<WorldTexDemandShrinkKind>(cand.kind))
                        {
                        case WorldTexDemandShrinkKind::ImpostorOnly:
                            sWorldTexDemandMipShrinksImpOnly.fetch_add(1u, std::memory_order_relaxed);
                            break;
                        case WorldTexDemandShrinkKind::OverGoal2Mip:
                            sWorldTexDemandMipShrinksOver2Mip.fetch_add(1u, std::memory_order_relaxed);
                            break;
                        case WorldTexDemandShrinkKind::Unseen:
                            sWorldTexDemandMipShrinksUnseen.fetch_add(1u, std::memory_order_relaxed);
                            break;
                        case WorldTexDemandShrinkKind::OverGoal1MipSoft:
                            sWorldTexDemandMipShrinksOver1MipSoft.fetch_add(1u, std::memory_order_relaxed);
                            break;
                        default:
                            break;
                        }
                    }
                    if (demandTrimmedCount > 0u)
                    {
                        st.worldTexCommitSerialAtomic.fetch_add(1u, std::memory_order_release);
                    }
                }
                flushEvictedWorldTexWarmHoldsUnlocked();
            }
        }

        // Sparse 64 MB world-slab defragmentation & lossless GPU compaction:
        // Round 47: target the sparsest world slabs first (emptiest-slab-first) and run 4x more
        // often (every 8 frames) when slab slack >= 512 MiB so sparse 64 MB slabs drain completely
        // to 0 live resources and reapEmptySlabs() returns real VRAM to DXGI.
        const U64 worldBackedFastForDefrag = D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast();
        const U64 approxSlabSlackNow = (worldBackedFastForDefrag > st.residentWorldTexGpuBytes)
            ? (worldBackedFastForDefrag - st.residentWorldTexGpuBytes)
            : 0u;
        const bool urgentSlabReclaimNow =
            firedodoIsUrgentSlabReclaimRequested() ||
            (firedodoQueryDxrReservedVramForResumeBytes() > 0u);
        const bool highSlackCadence =
            (approxSlabSlackNow >= (512ull * 1024ull * 1024ull)) ||
            (urgentSlabReclaimNow && approxSlabSlackNow >= (256ull * 1024ull * 1024ull));
        const bool urgentDefragCadence =
            (urgentSlabReclaimNow && approxSlabSlackNow >= (256ull * 1024ull * 1024ull)) ||
            (approxSlabSlackNow >= (1024ull * 1024ull * 1024ull));
        const bool defragFrameDue =
            ((budgetSweepSerial & 31u) == 8u) ||
            (highSlackCadence && (budgetSweepSerial & 7u) == 0u) ||
            (urgentDefragCadence && (budgetSweepSerial & 1u) == 0u);
        const double defragUploadGateMs = urgentDefragCadence ? 4.0 : (highSlackCadence ? 2.0 : 0.75);
        if (defragFrameDue &&
            (!st.directPresentWorldStarted || texUploadElapsedMsNow() < defragUploadGateMs))
        {
            WorldTexRegistryLockGuard regLock(st);
            const auto curSlabStats = D3D12TextureSlabAllocator::instance().queryStats();
            const U64 unusedWorldSlabBytes =
                (curSlabStats.worldSlabBytes > curSlabStats.usedWorldPlacedBytes)
                    ? (curSlabStats.worldSlabBytes - curSlabStats.usedWorldPlacedBytes)
                    : 0u;
            if (curSlabStats.worldSlabCount >= 2u &&
                unusedWorldSlabBytes >= (64ull * 1024ull * 1024ull))
            {
                const U64 curTexCheckFrame = activeViewerFrameCount64();
                const bool defragVramPressured = worldTexVramPressureTierActive(
                    st.lastMemoryStats.dxgiLocalBudgetBytes,
                    st.lastMemoryStats.dxgiLocalUsageBytes);
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDescFallback = {};
                srvDescFallback.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDescFallback.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDescFallback.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDescFallback.Texture2D.MostDetailedMip = 0u;
                srvDescFallback.Texture2D.MipLevels = 1u;

                constexpr U32 kMaxTargetDefragSlabs = 8u;
                U32 phase1TargetSlabs[kMaxTargetDefragSlabs] = {};
                const U32 phase1TargetCount =
                    D3D12TextureSlabAllocator::instance().selectSparsestWorldSlabsForDefrag(
                        32ull * 1024ull * 1024ull,
                        16u,
                        2u,
                        phase1TargetSlabs,
                        kMaxTargetDefragSlabs);

                static thread_local std::vector<U32> sDefragSlotIdx;
                static thread_local std::vector<const void*> sDefragSlotKeys;
                static thread_local std::vector<U32> sDefragSlotRanks;
                struct DefragSlotCand
                {
                    U32 slabRank = UINT32_MAX;
                    U32 srcSlabId = 0u;
                    U64 allocBytes = 0u;
                    U32 wi = 0u;
                };
                static thread_local std::vector<DefragSlotCand> sDefragCandidates;

                if (phase1TargetCount > 0u)
                {
                    sDefragSlotIdx.clear();
                    sDefragSlotKeys.clear();
                    for (std::size_t wordIdx = 0u; wordIdx < st.occupiedWorldTexSlotBits.size(); ++wordIdx)
                    {
                        U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                        while (occWord != 0u)
                        {
                            unsigned long bit = 0ul;
                            _BitScanForward64(&bit, occWord);
                            occWord &= (occWord - 1ull);
                            const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                            if (wi >= kDirectNativeWorldTexSlotCount ||
                                !st.directPresentWorldTexD3D12[wi] ||
                                st.directPresentWorldTexDirty[wi])
                            {
                                continue;
                            }
                            if (isPinnedWorldTexKey(st.directPresentWorldTexKey[wi])) continue;
                            if (pktSceneTexPacket.matchesWorldSlotKey(
                                    firedodoWorldTexPoolIdxToSrvSlot(wi), st.directPresentWorldTexKey[wi]))
                            {
                                continue;
                            }
                            const U64 lastActiveFrame = std::max(
                                st.directPresentWorldTexLastUsedFrame[wi],
                                std::max(st.worldTexLastSubmittedFrame[wi], st.worldTexUploadedFrame[wi]));
                            if (curTexCheckFrame <= (defragVramPressured ? (lastActiveFrame + 600u) : (lastActiveFrame + 1200u)))
                            {
                                continue;
                            }
                            sDefragSlotIdx.push_back(wi);
                            sDefragSlotKeys.push_back(
                                static_cast<const void*>(static_cast<IUnknown*>(st.directPresentWorldTexD3D12[wi])));
                        }
                    }
                    sDefragSlotRanks.resize(sDefragSlotKeys.size());
                    if (!sDefragSlotKeys.empty())
                    {
                        D3D12TextureSlabAllocator::instance().mapResourcesToTargetSlabRanks(
                            sDefragSlotKeys.data(),
                            static_cast<U32>(sDefragSlotKeys.size()),
                            phase1TargetSlabs,
                            phase1TargetCount,
                            sDefragSlotRanks.data());
                    }
                    sDefragCandidates.clear();
                    for (std::size_t k = 0u; k < sDefragSlotIdx.size(); ++k)
                    {
                        const U32 rk = sDefragSlotRanks[k];
                        if (rk >= phase1TargetCount) continue;
                        const U32 wi = sDefragSlotIdx[k];
                        const WorldTexEvictionRank rank = classifyWorldTexSlotEvictionRank(
                            st, wi, curTexCheckFrame, &pktSceneTexPacket, false);
                        if (!rank.eligible(false)) continue;
                        const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                        const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX)
                            ? allocBytes
                            : static_cast<U64>(st.directPresentWorldTexGpuBytes[wi]);
                        sDefragCandidates.push_back({rk, phase1TargetSlabs[rk], physBytes, wi});
                    }
                    std::sort(
                        sDefragCandidates.begin(),
                        sDefragCandidates.end(),
                        [](const DefragSlotCand& a, const DefragSlotCand& b) noexcept {
                            if (a.slabRank != b.slabRank) return a.slabRank < b.slabRank;
                            if (a.allocBytes != b.allocBytes) return a.allocBytes > b.allocBytes;
                            return a.wi < b.wi;
                        });

                    U32 sparseSlabEvicted = 0u;
                    constexpr U32 kMaxSparseSlabEvictionsPerSweep = 64u;
                    for (const DefragSlotCand& cand : sDefragCandidates)
                    {
                        if (sparseSlabEvicted >= kMaxSparseSlabEvictionsPerSweep) break;
                        const U32 wi = cand.wi;
                        if (!st.directPresentWorldTexD3D12[wi] || st.directPresentWorldTexDirty[wi]) continue;

                        const U32 tw = st.directPresentWorldTexWidth[wi] ? static_cast<U32>(st.directPresentWorldTexWidth[wi]) : 256u;
                        const U32 th = st.directPresentWorldTexHeight[wi] ? static_cast<U32>(st.directPresentWorldTexHeight[wi]) : 256u;
                        const U64 slotBytes = st.directPresentWorldTexGpuBytes[wi]
                            ? static_cast<U64>(st.directPresentWorldTexGpuBytes[wi])
                            : (static_cast<U64>(tw) * th * 4u);
                        const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                        const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX) ? allocBytes : slotBytes;

                        st.deferredReleaseQueue.push_back({
                            st.directPresentWorldTexD3D12[wi],
                            st.directPresentFenceValue + 1u,
                            slotBytes,
                            allocBytes});
                        st.directPresentWorldTexD3D12[wi] = nullptr;
                        syncWorldTexGpuBc5BitLocked(wi, false);
                        st.directPresentWorldTexAllocationBytes[wi] = 0u;
                        clearWorldTexSlotDirtyAndStagingLocked(st, wi);
                        const U64 oldKey = st.directPresentWorldTexKey[wi];
                        if (oldKey != 0u)
                        {
                            sWorldBudgetEvictionHistory.evicted(oldKey, st.directPresentFrameSerial);
                            st.directPresentWorldTexKeyToSlotIdx.erase(static_cast<std::uintptr_t>(oldKey));
                            eraseWorldTexStagedMirrorKey(oldKey);
                            sEvictedWorldTexKeysToInvalidate.push_back(oldKey);
                        }
                        st.directPresentWorldTexKey[wi] = 0u;
                        if (st.directPresentWorldTexFirstResidentMip[wi] != 0u)
                            removeWorldTextureMipRestoreLocked(wi);
                        bumpWorldTexSlotGenerationLocked(st, wi, oldKey);
                        st.worldTexLastSubmittedFrame[wi] = 0u;
                        st.worldTexLastHudSubmittedFrame[wi] = 0u;
                        st.worldTexUploadedFrame[wi] = 0u;
                        st.directPresentWorldTexKeyAtomic[wi].store(0u, std::memory_order_release);
                        st.directPresentWorldTexSrcExtent[wi] = 0u;
                        st.directPresentWorldTexSrcExtentAtomic[wi].store(0u, std::memory_order_release);
                        st.directPresentWorldTexFormat[wi] = 0u;
                        st.directPresentWorldTexMipCount[wi] = 0u;
                        st.directPresentWorldTexGpuBytes[wi] = 0u;
                        st.directPresentWorldTexHasAlpha[wi] = false;
                        st.directPresentWorldTexHasAlphaAtomic[wi].store(false, std::memory_order_release);
                        gpuMipFeedbackTable().hasSemiAlpha[wi].store(0u, std::memory_order_release);
                        st.directPresentWorldTexIsFullyTransparentAtomic[wi].store(false, std::memory_order_release);
                        clearWorldTexDemandTrackingSlot(st, wi);
                        st.directPresentWorldTexSubmittedExtent[wi] = 0u;
                        st.directPresentWorldTexFirstResidentMip[wi] = 0u;
                        st.directPresentWorldTexResourceInSrvState[wi] = false;
                        pushFreeWorldTexSlotLocked(st, wi);
                        recordWorldTexDirtyResidencySlot(wi);
                        bumpWorldTexResidencyMutationEpoch();
                        if (st.directPresentDefaultTexD3D12[0] && st.directPresentSrvMasterHeap)
                        {
                            const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                            D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                            cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) * st.directPresentSrvDescriptorSize;
                            st.directPresentDevice->CreateShaderResourceView(st.directPresentDefaultTexD3D12[0], &srvDescFallback, cpuSrv);
                            markMasterSrvDescriptorDirtyLocked(srvSlot);
                        }
                        st.residentWorldTexGpuBytes = (st.residentWorldTexGpuBytes > physBytes) ? (st.residentWorldTexGpuBytes - physBytes) : 0u;
                        if (st.residentWorldTexGpuCount > 0u) --st.residentWorldTexGpuCount;
                        ++st.worldGpuBudgetEvictionsTotal;
                        ++sparseSlabEvicted;
                    }
                }

                if (st.directPresentDevice &&
                    cmdList &&
                    st.directPresentSrvMasterHeap &&
                    !st.localProbePendingScene)
                {
                    // Round 46/47: 3-tier slack-scaled, emptiest-slab-first slab defragmentation
                    // so 1.5-3.0 GB of slab slack drains whole 64 MB slabs to 0 live resources.
                    const bool severeSlabFragmentation =
                        (unusedWorldSlabBytes >= (1024ull * 1024ull * 1024ull)) ||
                        (urgentSlabReclaimNow && unusedWorldSlabBytes >= (256ull * 1024ull * 1024ull));
                    const bool highSlabFragmentation =
                        severeSlabFragmentation ||
                        (unusedWorldSlabBytes >= (512ull * 1024ull * 1024ull)) ||
                        defragVramPressured;
                    U32 sparseSlabCompacted = 0u;
                    U64 sparseSlabCompactedBytes = 0u;
                    constexpr U32 kMaxSparseSlabCompactionsPerSweep = 4u;
                    constexpr U64 kMaxSparseSlabCompactionBytesPerSweep = 8ull * 1024ull * 1024ull;
                    const U32 effectiveMaxSparseSlabCompactions =
                        severeSlabFragmentation ? 96u : (highSlabFragmentation ? 32u : kMaxSparseSlabCompactionsPerSweep);
                    const U64 effectiveMaxSparseSlabCompactionBytes =
                        severeSlabFragmentation
                            ? (96ull * 1024ull * 1024ull)
                            : (highSlabFragmentation ? (32ull * 1024ull * 1024ull) : kMaxSparseSlabCompactionBytesPerSweep);
                    const U64 sparseSlabMaxUsedBytes =
                        severeSlabFragmentation
                            ? (52ull * 1024ull * 1024ull)
                            : (highSlabFragmentation ? (40ull * 1024ull * 1024ull) : (24ull * 1024ull * 1024ull));
                    const U32 sparseSlabMaxLiveCount =
                        severeSlabFragmentation ? 96u : (highSlabFragmentation ? 48u : 16u);
                    const double effectiveCompactCpuBudgetMs =
                        severeSlabFragmentation ? 4.5 : (highSlabFragmentation ? 2.0 : 1.25);

                    // More than a few: what a reflection probe is reading cannot move, and it lies in the sparsest blocks as well.
                    constexpr U32 kMaxSourceSlabs = 32u;
                    U32 targetSlabIds[kMaxSourceSlabs] = {};
                    const U32 targetSlabCount =
                        D3D12TextureSlabAllocator::instance().selectSparsestWorldSlabsForDefrag(
                            sparseSlabMaxUsedBytes,
                            sparseSlabMaxLiveCount,
                            2u,
                            targetSlabIds,
                            kMaxSourceSlabs);

                    if (targetSlabCount > 0u)
                    {
                        sDefragSlotIdx.clear();
                        sDefragSlotKeys.clear();
                        for (std::size_t wordIdx = 0u; wordIdx < st.occupiedWorldTexSlotBits.size(); ++wordIdx)
                        {
                            U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                            while (occWord != 0u)
                            {
                                unsigned long bit = 0ul;
                                _BitScanForward64(&bit, occWord);
                                occWord &= (occWord - 1ull);
                                const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                                if (wi >= kDirectNativeWorldTexSlotCount) continue;
                                ID3D12Resource* const oldTex = st.directPresentWorldTexD3D12[wi];
                                if (!oldTex ||
                                    st.directPresentWorldTexDirty[wi] ||
                                    !st.directPresentWorldTexResourceInSrvState[wi] ||
                                    st.directPresentWorldTexSubmittedExtent[wi] == 0u ||
                                    st.directPresentWorldTexFirstResidentMip[wi] != 0u ||
                                    wasWorldTexUploadRecorded(wi))
                                {
                                    continue;
                                }
                                sDefragSlotIdx.push_back(wi);
                                sDefragSlotKeys.push_back(static_cast<const void*>(static_cast<IUnknown*>(oldTex)));
                            }
                        }
                        sDefragSlotRanks.resize(sDefragSlotKeys.size());
                        if (!sDefragSlotKeys.empty())
                        {
                            D3D12TextureSlabAllocator::instance().mapResourcesToTargetSlabRanks(
                                sDefragSlotKeys.data(),
                                static_cast<U32>(sDefragSlotKeys.size()),
                                targetSlabIds,
                                targetSlabCount,
                                sDefragSlotRanks.data());
                        }
                        sDefragCandidates.clear();
                        for (std::size_t k = 0u; k < sDefragSlotIdx.size(); ++k)
                        {
                            const U32 rk = sDefragSlotRanks[k];
                            if (rk >= targetSlabCount) continue;
                            const U32 wi = sDefragSlotIdx[k];
                            if (worldTextureMipSourceCapturedByProbe(st, st.directPresentWorldTexD3D12[wi])) continue;
                            const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                            const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX)
                                ? allocBytes
                                : static_cast<U64>(st.directPresentWorldTexGpuBytes[wi]);
                            sDefragCandidates.push_back({rk, targetSlabIds[rk], physBytes, wi});
                        }
                        std::sort(
                            sDefragCandidates.begin(),
                            sDefragCandidates.end(),
                            [](const DefragSlotCand& a, const DefragSlotCand& b) noexcept {
                                if (a.slabRank != b.slabRank) return a.slabRank < b.slabRank;
                                if (a.allocBytes != b.allocBytes) return a.allocBytes > b.allocBytes;
                                return a.wi < b.wi;
                            });

                        const auto compactStartTime = std::chrono::steady_clock::now();
                        U64 noHoleBytes = UINT64_MAX; // no block has a hole for a texture of this size
                        for (const DefragSlotCand& cand : sDefragCandidates)
                        {
                            if (cand.allocBytes >= noHoleBytes) continue;
                            if (sparseSlabCompacted >= effectiveMaxSparseSlabCompactions ||
                                sparseSlabCompactedBytes >= effectiveMaxSparseSlabCompactionBytes)
                            {
                                break;
                            }
                            const double compactElapsedMs = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - compactStartTime).count();
                            if (compactElapsedMs >= effectiveCompactCpuBudgetMs)
                            {
                                break;
                            }
                            const U32 wi = cand.wi;
                            ID3D12Resource* const oldTex = st.directPresentWorldTexD3D12[wi];
                            if (!oldTex || st.directPresentWorldTexDirty[wi]) continue;
                            try
                            {
                                pendingWorldTexAllocs.reserve(pendingWorldTexAllocs.size() + 1u);
                            }
                            catch (...)
                            {
                                break;
                            }
                            const D3D12_RESOURCE_DESC oldDesc = oldTex->GetDesc();
                            ID3D12Resource* newTex = nullptr;
                            U64 newAllocBytes = 0u;
                            if (!D3D12TextureSlabAllocator::instance().tryPlaceInDenserWorldSlab(
                                    st.directPresentDevice,
                                    cand.srcSlabId,
                                    oldDesc,
                                    D3D12_RESOURCE_STATE_COPY_DEST,
                                    newTex,
                                    newAllocBytes) ||
                                !newTex)
                            {
                                noHoleBytes = cand.allocBytes;
                                continue;
                            }

                            D3D12_RESOURCE_BARRIER toCopySrc = {};
                            toCopySrc.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            toCopySrc.Transition.pResource = oldTex;
                            toCopySrc.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                            toCopySrc.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                            toCopySrc.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                            cmdList->ResourceBarrier(1u, &toCopySrc);

                            cmdList->CopyResource(newTex, oldTex);
                            sparseSlabCompactedBytes += newAllocBytes;
                            D3D12TextureSlabAllocator::instance().noteWorldSlabDefragMove();

                            D3D12_RESOURCE_BARRIER postCopyBars[2] = {};
                            postCopyBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            postCopyBars[0].Transition.pResource = oldTex;
                            postCopyBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                            postCopyBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                            postCopyBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                            postCopyBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            postCopyBars[1].Transition.pResource = newTex;
                            postCopyBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                            postCopyBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                            postCopyBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                            cmdList->ResourceBarrier(2u, postCopyBars);
                            perf.resourceBarrierCalls += 2u;
                            perf.resourceTransitionsCount += 3u;

                            const U32 oldLogicalBytes = st.directPresentWorldTexGpuBytes[wi];
                            const U64 oldRetireBytes = oldLogicalBytes
                                ? static_cast<U64>(oldLogicalBytes)
                                : newAllocBytes;
                            const U64 oldAllocBytes = st.directPresentWorldTexAllocationBytes[wi];
                            const U64 oldPhysBytes = (oldAllocBytes != 0u && oldAllocBytes != UINT64_MAX)
                                ? oldAllocBytes
                                : oldRetireBytes;
                            const U64 newPhysBytes = (newAllocBytes != 0u && newAllocBytes != UINT64_MAX)
                                ? newAllocBytes
                                : oldRetireBytes;

                            pendingWorldTexAllocs.push_back({
                                wi,
                                oldTex,
                                oldAllocBytes,
                                oldRetireBytes,
                                oldLogicalBytes,
                                st.directPresentWorldTexSubmittedExtent[wi],
                                true,
                                newTex,
                                newPhysBytes});
                            st.directPresentWorldTexD3D12[wi] = newTex;
                            syncWorldTexGpuBc5BitLocked(wi, oldDesc.Format == DXGI_FORMAT_BC5_UNORM);
                            st.directPresentWorldTexAllocationBytes[wi] = newAllocBytes;
                            st.directPresentWorldTexResourceInSrvState[wi] = true;
                            recordWorldTexDirtyResidencySlot(wi);
                            bumpWorldTexResidencyMutationEpoch();
                            st.residentWorldTexGpuBytes =
                                ((st.residentWorldTexGpuBytes >= oldPhysBytes)
                                    ? (st.residentWorldTexGpuBytes - oldPhysBytes)
                                    : 0u) + newPhysBytes;

                            const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                            D3D12_SHADER_RESOURCE_VIEW_DESC movedSrv = {};
                            movedSrv.Format = oldDesc.Format;
                            movedSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                            movedSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                            movedSrv.Texture2D.MostDetailedMip = 0u;
                            movedSrv.Texture2D.MipLevels = std::max<UINT>(1u, oldDesc.MipLevels);
                            D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv =
                                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                            cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) * st.directPresentSrvDescriptorSize;
                            st.directPresentDevice->CreateShaderResourceView(newTex, &movedSrv, cpuSrv);
                            markMasterSrvDescriptorDirtyLocked(srvSlot);
                            ++sparseSlabCompacted;
                        }
                    }
                }
            }
        }
        flushEvictedWorldTexWarmHoldsUnlocked();

        // Round 40/47: promptly return emptied 64 MB world texture slabs to DXGI (4x cadence when
        // slab slack >= 512 MiB, every 2 frames during urgent VRAM reclaim), and gently reclaim long-idle textures (>3600 frames untouched).
        const bool reapSlabsDue =
            ((budgetSweepSerial & 31u) == 16u) ||
            (highSlackCadence && (budgetSweepSerial & 7u) == 4u) ||
            (urgentDefragCadence && (budgetSweepSerial & 1u) == 1u);
        if (reapSlabsDue && st.directPresentWorldStarted)
        {
            const auto slabSnap = D3D12TextureSlabAllocator::instance().queryStats();
            const U64 unusedSlabs = (slabSnap.worldSlabBytes > slabSnap.usedWorldPlacedBytes)
                ? (slabSnap.worldSlabBytes - slabSnap.usedWorldPlacedBytes)
                : 0u;
            if (slabSnap.worldSlabCount >= 2u && unusedSlabs >= (64ull * 1024ull * 1024ull))
            {
                const bool reapZeroWarm =
                    urgentSlabReclaimNow ||
                    (unusedSlabs >= (512ull * 1024ull * 1024ull)) ||
                    worldTexVramPressureTierActive(
                        st.lastMemoryStats.dxgiLocalBudgetBytes,
                        st.lastMemoryStats.dxgiLocalUsageBytes);
                if (reapZeroWarm)
                {
                    (void)D3D12TextureSlabAllocator::instance().reapEmptySlabs(0u);
                }
                else
                {
                    (void)D3D12TextureSlabAllocator::instance().reapEmptySlabs(1u);
                }
            }
            // R116 (Punkt 7): Release the 96 MiB GPU BCn DEFAULT scratch buffers once idle (~20 s).
            if ((budgetSweepSerial & 127u) == 16u)
            {
                (void)releaseIdleDirectNativeGpuBcnScratchLocked(st, activeViewerFrameCount64());
            }
        }
        else if ((budgetSweepSerial & 31u) == 24u &&
                 st.directPresentWorldStarted &&
                 texUploadElapsedMsNow() < 0.75)
        {
            WorldTexRegistryLockGuard regLock(st);
            const U64 maxWorldBytes = directNativeEffectiveWorldTexBudgetBytes(
                st.lastMemoryStats.dxgiLocalBudgetBytes,
                st.lastMemoryStats.dxgiLocalUsageBytes,
                st.residentWorldTexGpuBytes);
            const U64 effectiveWorldBytes = std::max(
                st.residentWorldTexGpuBytes,
                D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast());
            if (effectiveWorldBytes > (maxWorldBytes * 75u) / 100u)
            {
                const U64 curTexCheckFrame = activeViewerFrameCount64();
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDescFallback = {};
                srvDescFallback.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDescFallback.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDescFallback.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDescFallback.Texture2D.MostDetailedMip = 0u;
                srvDescFallback.Texture2D.MipLevels = 1u;
                U32 idleEvicted = 0u;
                U64 idleEvictedBytes = 0u;
                constexpr U32 kMaxIdleStaleEvictionsPerSweep = 32u;
                constexpr U64 kMaxIdleStaleBytesPerSweep = 32ull * 1024ull * 1024ull;
                constexpr U64 kIdleStaleAgeFrames = 3600u;
                for (std::size_t wordIdx = 0u;
                     wordIdx < st.occupiedWorldTexSlotBits.size() &&
                     idleEvicted < kMaxIdleStaleEvictionsPerSweep &&
                     idleEvictedBytes < kMaxIdleStaleBytesPerSweep;
                     ++wordIdx)
                {
                    U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                    while (occWord != 0u &&
                           idleEvicted < kMaxIdleStaleEvictionsPerSweep &&
                           idleEvictedBytes < kMaxIdleStaleBytesPerSweep)
                    {
                        unsigned long bit = 0ul;
                        _BitScanForward64(&bit, occWord);
                        occWord &= (occWord - 1ull);
                        const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                        if (wi >= kDirectNativeWorldTexSlotCount ||
                            !st.directPresentWorldTexD3D12[wi] ||
                            st.directPresentWorldTexDirty[wi])
                        {
                            continue;
                        }
                        const U64 key = st.directPresentWorldTexKey[wi];
                        if (key == 0u ||
                            isPinnedWorldTexKey(key) ||
                            pktSceneTexPacket.matchesWorldSlotKey(firedodoWorldTexPoolIdxToSrvSlot(wi), key))
                        {
                            continue;
                        }
                        const U64 lastActiveFrame = std::max(
                            st.directPresentWorldTexLastUsedFrame[wi],
                            std::max(st.worldTexLastSubmittedFrame[wi], st.worldTexUploadedFrame[wi]));
                        if (curTexCheckFrame <= lastActiveFrame + kIdleStaleAgeFrames)
                        {
                            continue;
                        }
                        const WorldTexEvictionRank rank = classifyWorldTexSlotEvictionRank(
                            st, wi, curTexCheckFrame, &pktSceneTexPacket, false);
                        if (!rank.eligible(false)) continue;
                        const U32 tw = st.directPresentWorldTexWidth[wi] ? static_cast<U32>(st.directPresentWorldTexWidth[wi]) : 256u;
                        const U32 th = st.directPresentWorldTexHeight[wi] ? static_cast<U32>(st.directPresentWorldTexHeight[wi]) : 256u;
                        const U64 slotBytes = st.directPresentWorldTexGpuBytes[wi]
                            ? static_cast<U64>(st.directPresentWorldTexGpuBytes[wi])
                            : (static_cast<U64>(tw) * th * 4u);
                        const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                        const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX) ? allocBytes : slotBytes;
                        retireCleanWorldTexSlotLocked(wi, srvDescFallback, physBytes, slotBytes, allocBytes);
                        idleEvictedBytes += physBytes;
                        ++idleEvicted;
                    }
                }
            }
        }
        // Post-teleport old-region texture drain (budget-gated):
        // After a region change or large teleport (>= 128 m), sAsyncWorldTexTeleportCutoffFrame marks
        // the pre-teleport frame. Keep recently visited sims' textures warm in VRAM while headroom is
        // plentiful so hopping back avoids BCN disk re-reads/re-uploads; only start draining dead
        // old-region slots (lastActiveFrame <= teleportCutoff) once VRAM usage exceeds 72% of the
        // world texture budget (or DXGI/residency pressure fires), stopping once usage drops to 65%.
        if (st.directPresentWorldStarted && (budgetSweepSerial & 3u) == 2u)
        {
            const U64 teleportCutoff = sAsyncWorldTexTeleportCutoffFrame.load(std::memory_order_acquire);
            const U64 curTexCheckFrame = activeViewerFrameCount64();
            static U64 sActiveTeleportDrainCutoff = 0u;
            static U64 sCompletedTeleportDrainCutoff = 0u;
            static std::size_t sTeleportDrainWordCursor = 0u;
            static U32 sTeleportDrainTotalEvicted = 0u;
            static U64 sTeleportDrainTotalBytes = 0u;

            if (teleportCutoff != 0u &&
                teleportCutoff != sCompletedTeleportDrainCutoff &&
                curTexCheckFrame >= teleportCutoff + 60u)
            {
                const U64 dxgiBudget = st.lastMemoryStats.dxgiLocalBudgetBytes;
                const U64 dxgiUsage = st.lastMemoryStats.dxgiLocalUsageBytes;
                const U64 maxWorldBytes = directNativeEffectiveWorldTexBudgetBytes(
                    dxgiBudget, dxgiUsage, st.residentWorldTexGpuBytes);
                const U64 effectiveWorldBytes = std::max(
                    st.residentWorldTexGpuBytes,
                    D3D12TextureSlabAllocator::instance().worldBackedDxgiBytesFast());
                const bool vramPressureTier =
                    worldTexVramPressureTierActive(dxgiBudget, dxgiUsage) ||
                    st.worldTexResidencyPressure.load(std::memory_order_relaxed);
                const U64 startDrainBytes = (maxWorldBytes * 72u) / 100u;
                const U64 stopDrainBytes = (maxWorldBytes * 65u) / 100u;
                const bool drainAlreadyActive = (sActiveTeleportDrainCutoff == teleportCutoff);

                if (drainAlreadyActive || vramPressureTier || effectiveWorldBytes > startDrainBytes)
                {
                    if (!drainAlreadyActive)
                    {
                        sActiveTeleportDrainCutoff = teleportCutoff;
                        sTeleportDrainWordCursor = 0u;
                        sTeleportDrainTotalEvicted = 0u;
                        sTeleportDrainTotalBytes = 0u;
                    }
                    WorldTexRegistryLockGuard regLock(st);
                    D3D12_SHADER_RESOURCE_VIEW_DESC srvDescFallback = {};
                    srvDescFallback.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    srvDescFallback.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    srvDescFallback.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    srvDescFallback.Texture2D.MostDetailedMip = 0u;
                    srvDescFallback.Texture2D.MipLevels = 1u;

                    constexpr U32 kMaxTeleportDrainSlotsPerSweep = 256u;
                    constexpr U64 kMaxTeleportDrainBytesPerSweep = 256ull * 1024ull * 1024ull;
                    U32 sweptSlots = 0u;
                    U64 sweptBytes = 0u;
                    bool reachedStopTarget = (!vramPressureTier && effectiveWorldBytes <= stopDrainBytes);
                    std::size_t wordIdx = sTeleportDrainWordCursor;
                    for (; !reachedStopTarget &&
                           wordIdx < st.occupiedWorldTexSlotBits.size() &&
                           sweptSlots < kMaxTeleportDrainSlotsPerSweep &&
                           sweptBytes < kMaxTeleportDrainBytesPerSweep;
                         ++wordIdx)
                    {
                        U64 occWord = st.occupiedWorldTexSlotBits[wordIdx];
                        while (occWord != 0u && !reachedStopTarget)
                        {
                            unsigned long bit = 0ul;
                            _BitScanForward64(&bit, occWord);
                            occWord &= (occWord - 1ull);
                            const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                            if (wi >= kDirectNativeWorldTexSlotCount ||
                                !st.directPresentWorldTexD3D12[wi] ||
                                st.directPresentWorldTexDirty[wi])
                            {
                                continue;
                            }
                            const U64 key = st.directPresentWorldTexKey[wi];
                            if (key == 0u ||
                                isPinnedWorldTexKey(key) ||
                                pktSceneTexPacket.matchesWorldSlotKey(firedodoWorldTexPoolIdxToSrvSlot(wi), key))
                            {
                                continue;
                            }
                            const U64 lastActiveFrame = std::max(
                                st.directPresentWorldTexLastUsedFrame[wi],
                                std::max(st.worldTexLastSubmittedFrame[wi], st.worldTexUploadedFrame[wi]));
                            if (lastActiveFrame > teleportCutoff)
                            {
                                continue;
                            }
                            if (firedodoIsD3D12TextureWantedByVisibleAlphaOrMask(
                                    key, static_cast<std::uint32_t>(curTexCheckFrame), 60u))
                            {
                                continue;
                            }
                            const U32 tw = st.directPresentWorldTexWidth[wi] ? static_cast<U32>(st.directPresentWorldTexWidth[wi]) : 256u;
                            const U32 th = st.directPresentWorldTexHeight[wi] ? static_cast<U32>(st.directPresentWorldTexHeight[wi]) : 256u;
                            const U64 slotBytes = st.directPresentWorldTexGpuBytes[wi]
                                ? static_cast<U64>(st.directPresentWorldTexGpuBytes[wi])
                                : (static_cast<U64>(tw) * th * 4u);
                            const U64 allocBytes = st.directPresentWorldTexAllocationBytes[wi];
                            const U64 physBytes = (allocBytes != 0u && allocBytes != UINT64_MAX) ? allocBytes : slotBytes;
                            retireCleanWorldTexSlotLocked(wi, srvDescFallback, physBytes, slotBytes, allocBytes);
                            sweptBytes += physBytes;
                            ++sweptSlots;
                            const U64 estAfter = (effectiveWorldBytes > sweptBytes) ? (effectiveWorldBytes - sweptBytes) : 0u;
                            if (!vramPressureTier && estAfter <= stopDrainBytes)
                            {
                                reachedStopTarget = true;
                            }
                        }
                    }
                    sTeleportDrainWordCursor = wordIdx;
                    sTeleportDrainTotalEvicted += sweptSlots;
                    sTeleportDrainTotalBytes += sweptBytes;

                    if (reachedStopTarget || sTeleportDrainWordCursor >= st.occupiedWorldTexSlotBits.size())
                    {
                        sCompletedTeleportDrainCutoff = teleportCutoff;
                        sActiveTeleportDrainCutoff = 0u;
                        sTeleportDrainWordCursor = 0u;
                        sTeleportWorldTexDrainCompletedBytes.store(sTeleportDrainTotalBytes, std::memory_order_relaxed);
                        sTeleportWorldTexDrainCompletedFrame.store(curTexCheckFrame, std::memory_order_relaxed);
                        sTeleportWorldTexDrainCompletedCutoff.store(teleportCutoff, std::memory_order_release);
                        if (sTeleportDrainTotalEvicted > 0u)
                        {
                            LL_INFOS("Firedodo")
                                << "[VRAM] Post-teleport old-region texture drain complete: evicted="
                                << sTeleportDrainTotalEvicted << " slots ("
                                << (sTeleportDrainTotalBytes / (1024ull * 1024ull)) << " MiB)" << LL_ENDL;
                        }
                    }
                }
            }
        }
        flushEvictedWorldTexWarmHoldsUnlocked();
        partEnds(lasted.makeRoom);

        struct PendingWorldTexArenaUpload
        {
            U32 wi = 0u;
            U32 arenaOffset = 0u;
            ID3D12Resource* destination = nullptr;
            D3D12WorldTexUploadLayout layout{};
            bool uploadViaAsyncCopy = false;
            bool inPlaceWasSrv = false;
            std::vector<std::uint8_t> stagedBytes;
        };
        static thread_local std::vector<PendingWorldTexArenaUpload> sReadyWorldTexUploads;
        sReadyWorldTexUploads.clear();
        auto& ngCopy = nextGenState();
        bool anyDirtyWorldSlots = false;
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> dirtyBitsSnap{};
        {
            WorldTexRegistryLockGuard regLock(st);
            anyDirtyWorldSlots = hasAnyDirtyWorldTexSlotsLocked(st);
            if (anyDirtyWorldSlots)
            {
                dirtyBitsSnap = st.dirtyWorldTexSlotBits;
            }
        }
        bool dirtyUploadBacklog = false;
        if (anyDirtyWorldSlots && st.directPresentWorldStarted)
        {
            U32 dirtyApprox = 0u;
            for (U64 w : dirtyBitsSnap)
            {
                while (w != 0u)
                {
                    w &= (w - 1ull);
                    if (++dirtyApprox > 64u)
                    {
                        dirtyUploadBacklog = true;
                        break;
                    }
                }
                if (dirtyUploadBacklog) break;
            }
        }
        const bool vramPressuredUpload = st.worldTexResidencyPressure.load(std::memory_order_relaxed);
        // With a backlog the bytes and the time below set the pace. The number only has to stop a flood: small first versions
        // take 0.01 ms each, and as long as they stand in the slots the sharp ones wait behind them.
        const U32 maxTexUploadsThisFrame = st.directPresentWorldStarted
            ? (vramPressuredUpload ? 16u : (dirtyUploadBacklog ? 128u : 24u))
            : 192u;
        const U64 maxTexUploadBytesThisFrame = st.directPresentWorldStarted
            ? (vramPressuredUpload
                   ? (6ull * 1024ull * 1024ull)
                   : (dirtyUploadBacklog ? (16ull * 1024ull * 1024ull) : (8ull * 1024ull * 1024ull)))
            : std::max<U64>(firedodo_d3d12_texture_flow::kMaxUploadBytesPerFrame, 96ull * 1024ull * 1024ull);
        const double maxTexUploadLoopWallMs = st.directPresentWorldStarted
            ? (vramPressuredUpload ? 1.5 : (dirtyUploadBacklog ? 2.5 : 1.65))
            : 12.0;
        bool syncTexUploadWallCapHit = false;
        const bool asyncCopyReady =
            anyDirtyWorldSlots &&
            ensureDirectNativeAsyncCopyReadyLocked(st, slot) &&
            ngCopy.copyCmdListOpen &&
            ngCopy.copyCmdList != nullptr;
        const U64 curFrameForEvict = activeViewerFrameCount64();
        U32 frameTexUploadsCount = 0u;
        U64 frameTexUploadBytes = 0u;
        U32 totalArenaUploadBytes = 0u;
        bool cleanedStaleDirtySlot = false;
        // It goes on where it stopped in the last frame. From the start of the table each time, the textures at the end of it
        // would never get their turn while others keep coming, and they take up the room that roomInSlots() gives.
        static std::size_t sNextDirtyWord = 0u;
        const std::size_t firstDirtyWord = sNextDirtyWord;
        for (U32 priorityPass = 0u; anyDirtyWorldSlots && priorityPass < 2u; ++priorityPass)
        {
            if (syncTexUploadWallCapHit ||
                frameTexUploadsCount >= maxTexUploadsThisFrame ||
                frameTexUploadBytes >= maxTexUploadBytesThisFrame)
            {
                break;
            }
            for (std::size_t wordTurn = 0u; wordTurn < dirtyBitsSnap.size(); ++wordTurn)
            {
                const std::size_t dirtyWordIdx = (firstDirtyWord + wordTurn) % dirtyBitsSnap.size();
                U64 dirtyWord = dirtyBitsSnap[dirtyWordIdx] & ~recordedWorldTexUploadMask[dirtyWordIdx];
                if (dirtyWord == 0u) continue;
                if (syncTexUploadWallCapHit ||
                    frameTexUploadsCount >= maxTexUploadsThisFrame ||
                    (frameTexUploadsCount > 0u && frameTexUploadBytes >= maxTexUploadBytesThisFrame))
                {
                    break;
                }
                while (dirtyWord != 0u)
                {
                    if (frameTexUploadsCount > 0u &&
                        std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - tTexUpload0).count() >= maxTexUploadLoopWallMs)
                    {
                        syncTexUploadWallCapHit = true;
                        break;
                    }
                    unsigned long dirtyBit = 0ul;
                    _BitScanForward64(&dirtyBit, dirtyWord);
                    dirtyWord &= (dirtyWord - 1ull);
                    const U32 wi = static_cast<U32>(dirtyWordIdx * 64u + dirtyBit);
                    if (wi >= kDirectNativeWorldTexSlotCount || wasWorldTexUploadRecorded(wi))
                    {
                        continue;
                    }
                    if (frameTexUploadsCount >= maxTexUploadsThisFrame ||
                        (frameTexUploadsCount > 0u && frameTexUploadBytes >= maxTexUploadBytesThisFrame))
                    {
                        break;
                    }

                    U64 candKey = 0u;
                    U32 texW = kDirectNativeWorldTexDim;
                    U32 texH = kDirectNativeWorldTexDim;
                    DXGI_FORMAT texFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
                    D3D12WorldTexUploadLayout layout{};
                    U32 requiredUploadBytes = 0u;
                    ID3D12Resource* oldTex = nullptr;
                    D3D12_RESOURCE_DESC existingDesc = {};
                    bool needsAllocation = false;
                    bool restoringMip = false;
                    bool inPlaceWasSrv = false;
                    std::vector<std::uint8_t> extractedStagedBytes;
                    {
                        WorldTexRegistryLockGuard regLock(st);
                        if (!st.directPresentWorldTexDirty[wi] ||
                            st.directPresentWorldTexKey[wi] == 0u ||
                            wasWorldTexUploadRecorded(wi))
                        {
                            clearWorldTexSlotDirtyLocked(st, wi);
                            continue;
                        }
                        const bool isRecentlyUsed =
                            (curFrameForEvict <= 8u) ||
                            (st.directPresentWorldTexLastUsedFrame[wi] + 8u >= curFrameForEvict) ||
                            st.directPresentWorldTexSubmittedExtent[wi] == 0u;
                        if ((priorityPass == 0u && !isRecentlyUsed) ||
                            (priorityPass == 1u && isRecentlyUsed))
                        {
                            continue;
                        }
                        candKey = st.directPresentWorldTexKey[wi];
                        texW = st.directPresentWorldTexWidth[wi]
                            ? static_cast<U32>(st.directPresentWorldTexWidth[wi])
                            : kDirectNativeWorldTexDim;
                        texH = st.directPresentWorldTexHeight[wi]
                            ? static_cast<U32>(st.directPresentWorldTexHeight[wi])
                            : kDirectNativeWorldTexDim;
                        texFmt = st.directPresentWorldTexFormat[wi]
                            ? static_cast<DXGI_FORMAT>(st.directPresentWorldTexFormat[wi])
                            : DXGI_FORMAT_R8G8B8A8_UNORM;
                        if (texFmt == DXGI_FORMAT_BC5_UNORM && !worldBc5TrialWantsNormal(candKey))
                        {
                            sWorldBc5CanceledStagingBytes += st.directPresentWorldTexCpuStaging[wi].size();
                            clearWorldTexSlotDirtyLocked(st, wi);
                            std::vector<std::uint8_t>().swap(st.directPresentWorldTexCpuStaging[wi]);
                            continue;
                        }
                        const U32 mipCount = st.directPresentWorldTexMipCount[wi]
                            ? static_cast<U32>(st.directPresentWorldTexMipCount[wi])
                            : 1u;
                        layout = computeD3D12WorldTexUploadLayout(texW, texH, texFmt, mipCount);
                        requiredUploadBytes = layout.totalUploadBytes;
                        if (requiredUploadBytes == 0u ||
                            st.directPresentWorldTexCpuStaging[wi].size() < requiredUploadBytes)
                        {
                            clearWorldTexSlotDirtyAndStagingLocked(st, wi);
                            cleanedStaleDirtySlot = true;
                            continue;
                        }
                        oldTex = st.directPresentWorldTexD3D12[wi];
                        if (oldTex) existingDesc = oldTex->GetDesc();
                        const bool capturedByProbe = oldTex && st.directPresentLocalProbe &&
                            st.directPresentLocalProbe->captureTextures.count(oldTex) != 0u;
                        needsAllocation = !oldTex || existingDesc.Width != texW ||
                            existingDesc.Height != texH || existingDesc.Format != texFmt ||
                            existingDesc.MipLevels != static_cast<UINT16>(layout.mipCount) || capturedByProbe;
                        restoringMip = st.directPresentWorldTexFirstResidentMip[wi] != 0u;
                        if (restoringMip && (!needsAllocation || sampleWorldTextureMemory))
                        {
                            continue;
                        }
                        inPlaceWasSrv = (!needsAllocation && st.directPresentWorldTexResourceInSrvState[wi]);
                        std::swap(extractedStagedBytes, st.directPresentWorldTexCpuStaging[wi]);
                        clearWorldTexSlotDirtyLocked(st, wi);
                    }

                    auto restoreExtractedStagingOnSkip = [&]() noexcept {
                        WorldTexRegistryLockGuard regLock(st);
                        if (st.directPresentWorldTexKey[wi] == candKey &&
                            st.directPresentWorldTexCpuStaging[wi].empty())
                        {
                            std::swap(st.directPresentWorldTexCpuStaging[wi], extractedStagedBytes);
                            markWorldTexSlotDirtyLocked(st, wi);
                        }
                    };

                    ID3D12Resource* destination = oldTex;
                    bool itemUploadViaAsyncCopy = false;
                    if (needsAllocation)
                    {
                        D3D12_RESOURCE_DESC wTexDesc = {};
                        wTexDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                        wTexDesc.Width = texW;
                        wTexDesc.Height = texH;
                        wTexDesc.DepthOrArraySize = 1;
                        wTexDesc.MipLevels = static_cast<UINT16>(layout.mipCount);
                        wTexDesc.Format = texFmt;
                        wTexDesc.SampleDesc.Count = 1u;
                        wTexDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
                        wTexDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

                        if (restoringMip)
                        {
                            const U32 remainingUploads = (maxTexUploadsThisFrame > frameTexUploadsCount + 1u)
                                ? (maxTexUploadsThisFrame - frameTexUploadsCount - 1u)
                                : 0u;
                            bool restoreOk = false;
                            {
                                WorldTexRegistryLockGuard regLock(st);
                                if (st.directPresentWorldTexKey[wi] == candKey)
                                {
                                    restoreOk = worldMipRestore.prepareRestoreLocked(
                                        st, wi, wTexDesc, layout.totalGpuBytes, remainingUploads);
                                }
                            }
                            if (!restoreOk)
                            {
                                restoreExtractedStagingOnSkip();
                                continue;
                            }
                            destination = worldMipRestore.replacement.Get();
                        }
                        else
                        {
                            const bool useAsyncCopyForNewTex = asyncCopyReady;
                            ID3D12Resource* newTex = nullptr;
                            U64 allocationBytes = 0u;
                            if (!textureSlabAllocator().allocateTexture2D(
                                    st.directPresentDevice,
                                    wTexDesc,
                                    useAsyncCopyForNewTex ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_COPY_DEST,
                                    newTex,
                                    allocationBytes) ||
                                !newTex)
                            {
                                if (newTex) newTex->Release();
                                restoreExtractedStagingOnSkip();
                                continue;
                            }

                            bool committedAlloc = false;
                            {
                                WorldTexRegistryLockGuard regLock(st);
                                if (st.directPresentWorldTexKey[wi] == candKey)
                                {
                                    try
                                    {
                                        pendingWorldTexAllocs.reserve(pendingWorldTexAllocs.size() + 1u);
                                        if (st.directPresentWorldTexD3D12[wi])
                                        {
                                            st.deferredReleaseQueue.reserve(
                                                st.deferredReleaseQueue.size() + pendingWorldTexAllocs.size() + 1u);
                                        }
                                        committedAlloc = true;
                                    }
                                    catch (...)
                                    {
                                        committedAlloc = false;
                                    }
                                }
                                if (committedAlloc)
                                {
                                    ID3D12Resource* curOldTex = st.directPresentWorldTexD3D12[wi];
                                    D3D12_RESOURCE_DESC curOldDesc = {};
                                    if (curOldTex) curOldDesc = curOldTex->GetDesc();
                                    const U32 oldLogicalBytes = st.directPresentWorldTexGpuBytes[wi];
                                    const U64 oldTexBytes = curOldTex
                                        ? (oldLogicalBytes
                                            ? static_cast<U64>(oldLogicalBytes)
                                            : (static_cast<U64>(curOldDesc.Width) * curOldDesc.Height * 4u))
                                        : 0u;
                                    const U64 oldAllocBytes = st.directPresentWorldTexAllocationBytes[wi];
                                    const U64 oldPhysBytes = curOldTex
                                        ? ((oldAllocBytes != 0u && oldAllocBytes != UINT64_MAX)
                                            ? oldAllocBytes
                                            : oldTexBytes)
                                        : 0u;
                                    const U64 newPhysBytes = (allocationBytes != 0u && allocationBytes != UINT64_MAX)
                                        ? allocationBytes
                                        : static_cast<U64>(layout.totalGpuBytes);

                                    pendingWorldTexAllocs.push_back(PendingWorldTexAllocCommit{
                                        wi,
                                        curOldTex,
                                        oldAllocBytes,
                                        oldTexBytes,
                                        oldLogicalBytes,
                                        st.directPresentWorldTexSubmittedExtent[wi],
                                        st.directPresentWorldTexResourceInSrvState[wi],
                                        newTex,
                                        newPhysBytes});

                                    st.directPresentWorldTexD3D12[wi] = newTex;
                                    syncWorldTexGpuBc5BitLocked(wi, texFmt == DXGI_FORMAT_BC5_UNORM);
                                    st.directPresentWorldTexAllocationBytes[wi] = newPhysBytes;
                                    st.directPresentWorldTexSubmittedExtent[wi] = 0u;
                                    st.directPresentWorldTexResourceInSrvState[wi] = false;
                                    recordWorldTexDirtyResidencySlot(wi);
                                    bumpWorldTexResidencyMutationEpoch();
                                    st.directPresentWorldTexGpuBytes[wi] = layout.totalGpuBytes;
                                    st.residentWorldTexGpuBytes =
                                        ((st.residentWorldTexGpuBytes >= oldPhysBytes)
                                            ? (st.residentWorldTexGpuBytes - oldPhysBytes)
                                            : 0u) + newPhysBytes;
                                    if (!curOldTex) ++st.residentWorldTexGpuCount;

                                    const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                                    D3D12_SHADER_RESOURCE_VIEW_DESC wSrvDesc = {};
                                    wSrvDesc.Format = texFmt;
                                    wSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                                    wSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                                    wSrvDesc.Texture2D.MostDetailedMip = 0u;
                                    wSrvDesc.Texture2D.MipLevels = layout.mipCount;
                                    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv =
                                        st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                                    cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) * st.directPresentSrvDescriptorSize;
                                    st.directPresentDevice->CreateShaderResourceView(
                                        st.directPresentWorldTexD3D12[wi], &wSrvDesc, cpuSrv);
                                    markMasterSrvDescriptorDirtyLocked(srvSlot);
                                    itemUploadViaAsyncCopy = useAsyncCopyForNewTex;
                                    destination = newTex;
                                }
                            }
                            if (!committedAlloc)
                            {
                                newTex->Release();
                                restoreExtractedStagingOnSkip();
                                continue;
                            }
                        }
                    }
                    else
                    {
                        WorldTexRegistryLockGuard regLock(st);
                        if (st.directPresentWorldTexKey[wi] != candKey ||
                            st.directPresentWorldTexD3D12[wi] != destination)
                        {
                            if (st.directPresentWorldTexKey[wi] == candKey &&
                                st.directPresentWorldTexCpuStaging[wi].empty())
                            {
                                std::swap(st.directPresentWorldTexCpuStaging[wi], extractedStagedBytes);
                                markWorldTexSlotDirtyLocked(st, wi);
                            }
                            continue;
                        }
                        st.directPresentWorldTexGpuBytes[wi] = layout.totalGpuBytes;
                    }

                    const U32 alignedArenaOffset = (totalArenaUploadBytes + 511u) & ~511u;
                    totalArenaUploadBytes = (alignedArenaOffset + requiredUploadBytes + 511u) & ~511u;
                    sReadyWorldTexUploads.push_back({
                        wi,
                        alignedArenaOffset,
                        destination,
                        layout,
                        itemUploadViaAsyncCopy,
                        inPlaceWasSrv,
                        std::move(extractedStagedBytes)});
                    recordedWorldTexUploadMask[wi / 64u] |= U64{1} << (wi % 64u);
                    recordedWorldTexUploads[recordedWorldTexUploadCount++] = {wi, std::max(texW, texH)};
                    sNextDirtyWord = dirtyWordIdx;
                    const U64 uploadBytes = static_cast<U64>(requiredUploadBytes);
                    perf.textureBytesUploaded += uploadBytes;
                    frameTexUploadBytes += uploadBytes;
                    ++frameTexUploadsCount;
                }
            }
        }
        if (frameTexUploadsCount > 0u || cleanedStaleDirtySlot)
        {
            WorldTexRegistryLockGuard regLock(st);
            refreshDirtyWorldTexBacklogAtomicsLocked(st);
        }
        partEnds(lasted.newTextures);

        // Round 44: keep warm texture upload arenas up to 32 MB for 1800 idle frames (~30-60 s)
        // instead of discarding >4 MB arenas after only 256 frames, which triggered 253-281 ms
        // synchronous UPLOAD buffer recreations in R43 whenever a new avatar's 2K textures arrived.
        constexpr U32 kTexUploadArenaKeepCapBytes = 32u * 1024u * 1024u;
        constexpr U32 kTexUploadArenaIdleTrimFrames = 1800u;
        {
            const U32 curTexArenaCap = st.directPresentTexUploadArenaCapBytes[slot];
            if (st.directPresentTexUploadArena[slot] &&
                curTexArenaCap > kTexUploadArenaKeepCapBytes &&
                static_cast<U64>(totalArenaUploadBytes) * 4ull < static_cast<U64>(curTexArenaCap))
            {
                ++sWorldTexUploadIdleFrames[slot];
            }
            else
            {
                sWorldTexUploadIdleFrames[slot] = 0u;
            }
        }

        if (sReadyWorldTexUploads.empty())
        {
            if (st.directPresentTexUploadArena[slot] &&
                sWorldTexUploadIdleFrames[slot] >= kTexUploadArenaIdleTrimFrames)
            {
                bool retiredArena = false;
                try
                {
                    st.deferredReleaseQueue.push_back(
                        {st.directPresentTexUploadArena[slot],
                         st.directPresentFenceValue + 1u,
                         static_cast<U64>(st.directPresentTexUploadArenaCapBytes[slot])});
                    retiredArena = true;
                }
                catch (...)
                {
                }
                if (retiredArena)
                {
                    if (st.directPresentTexUploadArenaMapped[slot])
                    {
                        st.directPresentTexUploadArena[slot]->Unmap(0u, nullptr);
                        st.directPresentTexUploadArenaMapped[slot] = nullptr;
                    }
                    st.directPresentTexUploadArena[slot] = nullptr;
                    st.directPresentTexUploadArenaCapBytes[slot] = 0u;
                    sWorldTexUploadIdleFrames[slot] = 0u;
                }
            }
        }
        else if (ensureDirectNativeUploadBuffer(
                     st.directPresentDevice,
                     totalArenaUploadBytes,
                     st.directPresentTexUploadArena[slot],
                     st.directPresentTexUploadArenaCapBytes[slot],
                     &st.directPresentTexUploadArenaMapped[slot],
                     sWorldTexUploadIdleFrames[slot] >= kTexUploadArenaIdleTrimFrames,
                     cpuProbe) &&
                 st.directPresentTexUploadArena[slot] &&
                 st.directPresentTexUploadArenaMapped[slot])
        {
            if (sWorldTexUploadIdleFrames[slot] >= kTexUploadArenaIdleTrimFrames)
            {
                sWorldTexUploadIdleFrames[slot] = 0u;
            }
            auto* arenaBasePtr = static_cast<std::uint8_t*>(st.directPresentTexUploadArenaMapped[slot]);
            partEnds(lasted.buffer);
            for (auto& item : sReadyWorldTexUploads)
            {
                std::memcpy(
                    arenaBasePtr + item.arenaOffset,
                    item.stagedBytes.data(),
                    item.layout.totalUploadBytes);
                std::vector<std::uint8_t>().swap(item.stagedBytes);
                if (!item.uploadViaAsyncCopy && item.inPlaceWasSrv)
                {
                    D3D12_RESOURCE_BARRIER toCopy = {};
                    toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toCopy.Transition.pResource = item.destination;
                    toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                    sTexToCopyBarriers.push_back(toCopy);
                }
            }
            partEnds(lasted.copy);

            if (!sTexToCopyBarriers.empty())
            {
                cmdList->ResourceBarrier(
                    static_cast<UINT>(sTexToCopyBarriers.size()),
                    sTexToCopyBarriers.data());
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += static_cast<U32>(sTexToCopyBarriers.size());
            }

            for (const auto& item : sReadyWorldTexUploads)
            {
                const auto& layout = item.layout;
                ID3D12GraphicsCommandList* targetCopyList =
                    item.uploadViaAsyncCopy ? ngCopy.copyCmdList : cmdList;
                for (U32 mip = 0u; mip < layout.mipCount; ++mip)
                {
                    const auto& mipInfo = layout.mips[mip];
                    D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                    dstLoc.pResource = item.destination;
                    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    dstLoc.SubresourceIndex = mip;

                    D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                    srcLoc.pResource = st.directPresentTexUploadArena[slot];
                    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    srcLoc.PlacedFootprint.Offset = static_cast<UINT64>(item.arenaOffset) + mipInfo.uploadOffset;
                    srcLoc.PlacedFootprint.Footprint.Format = layout.format;
                    srcLoc.PlacedFootprint.Footprint.Width = mipInfo.width;
                    srcLoc.PlacedFootprint.Footprint.Height = mipInfo.height;
                    srcLoc.PlacedFootprint.Footprint.Depth = 1u;
                    srcLoc.PlacedFootprint.Footprint.RowPitch = mipInfo.rowPitch;
                    // Newly created COMMON textures on COPY queue use implicit COMMON -> COPY_DEST promotion
                    // with ZERO barriers on the COPY command list, decaying back to COMMON on completion.
                    targetCopyList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
                }
                if (item.uploadViaAsyncCopy)
                {
                    ++asyncCopyRecordedCount;
                    asyncCopyRecordedBytes += static_cast<U64>(layout.totalUploadBytes);
                    if (item.wi < kDirectNativeWorldTexSlotCount)
                    {
                        asyncCopyWorldTexUploadMask[item.wi / 64u] |= U64{1} << (item.wi % 64u);
                    }
                }

                if (item.uploadViaAsyncCopy && asyncComputeEnabledThisFrame)
                {
                    sAsyncCopyToSrvItems.push_back({item.wi, item.destination});
                }
                else
                {
                    D3D12_RESOURCE_BARRIER toSrv = {};
                    toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toSrv.Transition.pResource = item.destination;
                    toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    toSrv.Transition.StateBefore = item.uploadViaAsyncCopy
                        ? D3D12_RESOURCE_STATE_COMMON
                        : D3D12_RESOURCE_STATE_COPY_DEST;
                    toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    sTexToSrvBarriers.push_back(toSrv);
                }

                // CPU staging and committed readiness remain unchanged until Execute.
            }
        }
        else
        {
            // Arena allocation failed — roll back any newly placed/committed world textures and restore staging + dirty flags.
            asyncCopyRecordedCount = 0u;
            asyncCopyRecordedBytes = 0u;
            asyncCopyWorldTexUploadMask.fill(0u);
            sAsyncCopyToSrvItems.clear();
            rollbackPendingWorldTexAllocs();
            worldMipRestore.replacement.Reset();
            recordedWorldTexUploadMask.fill(0u);
            recordedWorldTexUploadCount = 0u;
            {
                WorldTexRegistryLockGuard regLock(st);
                for (auto& item : sReadyWorldTexUploads)
                {
                    if (st.directPresentWorldTexCpuStaging[item.wi].empty() && !item.stagedBytes.empty())
                    {
                        std::swap(st.directPresentWorldTexCpuStaging[item.wi], item.stagedBytes);
                    }
                    if (!st.directPresentWorldTexCpuStaging[item.wi].empty())
                    {
                        markWorldTexSlotDirtyLocked(st, item.wi);
                    }
                }
                refreshDirtyWorldTexBacklogAtomicsLocked(st);
            }
        }

        partEnds(lasted.commands);

        // Phase 11 Domain 2: Zero-Stall GPU Compute Mip Pyramid + BC1/BC3/BC5 Pipeline
        if (gpuBcnEnabled() &&
            sPendingGpuBcnQueuedCount.load(std::memory_order_relaxed) > 0u &&
            recordedWorldTexUploadCount < recordedWorldTexUploads.size())
        {
            struct ScheduledGpuBcnItem
            {
                PendingGpuBcnRawJob job;
                U32 wi = 0u;
                ID3D12Resource* destination = nullptr;
                D3D12WorldTexUploadLayout layout{};
                U32 rawUploadOffset = 0u;
                std::array<U32, kDirectNativeWorldTexMipCapacity> mipScratchOffsets{};
                U32 outBlockOffset = 0u;
                U32 copyTotalBytes = 0u;
                bool wantsReadback = false;
                U32 rbBaseOffset = 0u;
                std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, kDirectNativeWorldTexMipCapacity> footprints{};
                std::array<UINT, kDirectNativeWorldTexMipCapacity> numRows{};
                std::array<UINT64, kDirectNativeWorldTexMipCapacity> rowSizes{};
            };
            static thread_local std::vector<ScheduledGpuBcnItem> sGpuBcnBatch;
            static thread_local std::vector<PendingGpuBcnRawJob> sPoppedBcnJobs;
            sGpuBcnBatch.clear();
            sPoppedBcnJobs.clear();

            const auto tGpuBcnBatch0 = std::chrono::steady_clock::now();
            const double elapsedBeforeGpuBcnMs =
                std::chrono::duration<double, std::milli>(tGpuBcnBatch0 - tTexUpload0).count();
            const double remainingGpuBcnBudgetMs = st.directPresentWorldStarted
                ? std::max(0.0, 3.5 - elapsedBeforeGpuBcnMs)
                : 8.0;
            const double maxGpuBcnWallMs = st.directPresentWorldStarted
                ? std::min(2.5, remainingGpuBcnBudgetMs)
                : 8.0;
            const auto& ngBcnCap = nextGenState();
            U32 bcnInflightSlots = 0u;
            for (U32 s = 0u; s < 3u; ++s)
            {
                if (isDirectNativeGpuBcnSlotBusyLocked(ngBcnCap, s) || !sBcnPendingReadbacks[s].empty())
                {
                    ++bcnInflightSlots;
                }
            }
            const U32 adaptiveWorldBcnCap = (bcnInflightSlots <= 2u) ? 16u : 8u;
            const bool bcnVramPressure = st.worldTexResidencyPressure.load(std::memory_order_relaxed);
            const U32 steadyWorldBcnCap = bcnVramPressure
                ? std::min<U32>(adaptiveWorldBcnCap, 8u)
                : std::min<U32>(adaptiveWorldBcnCap, 12u);
            const U32 gpuBcnFrameCap = st.directPresentWorldStarted
                ? ((remainingGpuBcnBudgetMs >= 0.25) ? steadyWorldBcnCap : 0u)
                : kGpuBcnMaxTexturesPerFrame;
            const U32 maxRawBytesPerBcnBatch = st.directPresentWorldStarted
                ? (bcnVramPressure ? (16u * 1024u * 1024u) : (24u * 1024u * 1024u))
                : kGpuBcnMaxRawUploadBytesPerSlot;
            const U32 maxBatchItems = std::min<U32>(
                gpuBcnFrameCap,
                static_cast<U32>(recordedWorldTexUploads.size() - recordedWorldTexUploadCount));
            if (!isDirectNativeGpuBcnSlotBusyLocked(ngBcnCap, slot))
            {
                std::lock_guard<std::mutex> qlock(sPendingGpuBcnMutex);
                U32 estRawBytes = 0u;
                std::size_t poppedBytes = 0u;
                while (!sPendingGpuBcnQueue.empty() &&
                       sPoppedBcnJobs.size() < maxBatchItems)
                {
                    const auto& front = sPendingGpuBcnQueue.front();
                    const U32 jobRawBytes = static_cast<U32>(front.rawPixels.size());
                    const U32 alignedRaw = (estRawBytes + 15u) & ~15u;
                    if (alignedRaw + jobRawBytes > maxRawBytesPerBcnBatch &&
                        (!sPoppedBcnJobs.empty() || alignedRaw + jobRawBytes > kGpuBcnMaxRawUploadBytesPerSlot))
                    {
                        break;
                    }
                    estRawBytes = alignedRaw + jobRawBytes;
                    poppedBytes += front.rawPixels.size();
                    sPoppedBcnJobs.push_back(std::move(sPendingGpuBcnQueue.front()));
                    sPendingGpuBcnQueue.pop_front();
                }
                const std::size_t prevQueued = sPendingGpuBcnQueuedBytes.load(std::memory_order_relaxed);
                sPendingGpuBcnQueuedBytes.store(
                    (prevQueued >= poppedBytes) ? (prevQueued - poppedBytes) : 0u,
                    std::memory_order_relaxed);
                sPendingGpuBcnQueuedCount.store(
                    static_cast<U32>(sPendingGpuBcnQueue.size()),
                    std::memory_order_relaxed);
            }

            const U64 curGlobalEpoch = sAsyncWorldTexGlobalEpoch.load(std::memory_order_acquire);
            const U32 curGlobalEpoch32 = static_cast<U32>(curGlobalEpoch);
            U32 batchRawBytes = 0u;
            U32 batchMipScratchBytes = 0u;
            U32 batchCompressedBytes = 0u;
            U32 batchReadbackBytes = 0u;

            for (std::size_t ji = 0u; ji < sPoppedBcnJobs.size(); ++ji)
            {
                if (!sGpuBcnBatch.empty() &&
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tGpuBcnBatch0).count() >= maxGpuBcnWallMs)
                {
                    for (std::size_t rem = ji; rem < sPoppedBcnJobs.size(); ++rem)
                    {
                        requeuePendingGpuBcnRawJob(sPoppedBcnJobs[rem]);
                    }
                    break;
                }
                auto& job = sPoppedBcnJobs[ji];
                struct ReleaseUnmovedMediaTicket
                {
                    std::unique_ptr<GpuBcnMediaRefreshTicket>& ticket;
                    ~ReleaseUnmovedMediaTicket() noexcept { ticket.reset(); }
                } releaseOnDrop{job.mediaRefresh};
                const U64 epoch = job.mediaRefresh ? curGlobalEpoch : curGlobalEpoch32;
                if (job.enqueueEpoch != epoch || job.rawPixels.empty() || job.textureKey == 0u)
                {
                    continue;
                }
                if (((job.chosenFormat == DXGI_FORMAT_BC3_UNORM || job.chosenFormat == DXGI_FORMAT_BC7_UNORM) &&
                     job.hasSemiTransparentPixels &&
                     (job.modeFlags & kGpuBcnModeFlagPreserveZeroAlphaNonBlackRgb) == 0u &&
                     worldTexRequiresLegacyEmissiveRgb(job.textureKey)) ||
                    (job.chosenFormat == DXGI_FORMAT_BC5_UNORM && !worldBc5TrialWantsNormal(job.textureKey)))
                {
                    continue;
                }
                const bool preserveBc7Mat =
                    job.preserveBc7Material || worldTexWantsBc7MaterialQuality(job.textureKey);
                if (job.chosenFormat == DXGI_FORMAT_BC7_UNORM &&
                    (!gpuBc7Enabled() ||
                     (firedodoOpaqueBc1Preferred() && !job.hasSemiTransparentPixels && !preserveBc7Mat)))
                {
                    job.chosenFormat = job.hasSemiTransparentPixels
                        ? DXGI_FORMAT_BC3_UNORM
                        : DXGI_FORMAT_BC1_UNORM;
                }
                bool skipJob = false;
                bool deferJob = false;
                {
                    WorldTexRegistryLockGuard regLock(st);
                    if (job.mediaRefresh)
                    {
                        skipJob = !canRecordGpuBcnMediaRefreshLocked(st, job, *job.mediaRefresh);
                    }
                    else if (gpuBcnMediaOwnsKeyLocked(st, job.textureKey))
                    {
                        skipJob = true;
                    }
                    else if (job.preReservedSlotIdx < kDirectNativeWorldTexSlotCount)
                    {
                        if (st.directPresentWorldTexKey[job.preReservedSlotIdx] != job.textureKey ||
                            st.directPresentWorldTexSlotGeneration[job.preReservedSlotIdx] != job.preReservedSlotGen)
                        {
                            skipJob = true;
                        }
                    }
                    if (!skipJob)
                    {
                        const auto itEx = st.directPresentWorldTexKeyToSlotIdx.find(
                            static_cast<std::uintptr_t>(job.textureKey));
                        if (itEx != st.directPresentWorldTexKeyToSlotIdx.end() &&
                            itEx->second < kDirectNativeWorldTexSlotCount &&
                            st.directPresentWorldTexKey[itEx->second] == job.textureKey)
                        {
                            const U32 exWi = itEx->second;
                            if (job.preReservedSlotIdx == UINT32_MAX &&
                                st.directPresentWorldTexSrcExtent[exWi] > job.cappedSrcExtent)
                            {
                                skipJob = true;
                            }
                            else if (wasWorldTexUploadRecorded(exWi))
                            {
                                deferJob = true;
                            }
                        }
                    }
                }
                if (skipJob)
                {
                    continue;
                }
                if (deferJob)
                {
                    requeuePendingGpuBcnRawJob(job);
                    continue;
                }

                ScheduledGpuBcnItem cand{};
                cand.layout = computeD3D12WorldTexUploadLayout(
                    job.targetW, job.targetH, job.chosenFormat, job.mipCount);
                if (cand.layout.mipCount == 0u || cand.layout.totalUploadBytes == 0u)
                {
                    continue;
                }

                U32 reqMipScratch = batchMipScratchBytes;
                bool mipFits = true;
                for (U32 mip = 0u; mip < cand.layout.mipCount; ++mip)
                {
                    reqMipScratch = (reqMipScratch + 15u) & ~15u;
                    const U64 mipRgbaBytes = static_cast<U64>(cand.layout.mips[mip].width) *
                        cand.layout.mips[mip].height * 4u;
                    if (static_cast<U64>(reqMipScratch) + mipRgbaBytes > kGpuBcnMipScratchBytes)
                    {
                        mipFits = false;
                        break;
                    }
                    cand.mipScratchOffsets[mip] = reqMipScratch;
                    reqMipScratch += static_cast<U32>((mipRgbaBytes + 15u) & ~15ull);
                }
                if (!mipFits)
                {
                    requeuePendingGpuBcnRawJob(job);
                    continue;
                }

                D3D12_RESOURCE_DESC footDesc = {};
                footDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                footDesc.Width = job.targetW;
                footDesc.Height = job.targetH;
                footDesc.DepthOrArraySize = 1;
                footDesc.MipLevels = static_cast<UINT16>(cand.layout.mipCount);
                footDesc.Format = job.chosenFormat;
                footDesc.SampleDesc.Count = 1u;
                footDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
                footDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

                const U32 alignedOutOff = (batchCompressedBytes + 511u) & ~511u;
                UINT64 totalCopyBytes64 = 0u;
                st.directPresentDevice->GetCopyableFootprints(
                    &footDesc,
                    0u,
                    cand.layout.mipCount,
                    alignedOutOff,
                    cand.footprints.data(),
                    cand.numRows.data(),
                    cand.rowSizes.data(),
                    &totalCopyBytes64);
                if (totalCopyBytes64 == 0u ||
                    static_cast<U64>(alignedOutOff) + totalCopyBytes64 > kGpuBcnCompressedBlockBytes)
                {
                    requeuePendingGpuBcnRawJob(job);
                    continue;
                }

                const U32 alignedRawOff = (batchRawBytes + 15u) & ~15u;
                const U32 rawLen = static_cast<U32>(job.rawPixels.size());
                if (alignedRawOff + rawLen > kGpuBcnMaxRawUploadBytesPerSlot)
                {
                    requeuePendingGpuBcnRawJob(job);
                    continue;
                }

                cand.rawUploadOffset = alignedRawOff;
                cand.outBlockOffset = alignedOutOff;
                cand.copyTotalBytes = static_cast<U32>(totalCopyBytes64);
                batchRawBytes = alignedRawOff + rawLen;
                batchMipScratchBytes = reqMipScratch;
                batchCompressedBytes = alignedOutOff + cand.copyTotalBytes;

                if (job.hasAssetUuid)
                {
                    const U32 alignedRbOff = (batchReadbackBytes + 511u) & ~511u;
                    const U64 maxReadbackBytesThisBatch = st.directPresentWorldStarted
                        ? (6ull * 1024ull * 1024ull)
                        : static_cast<U64>(kGpuBcnReadbackBytesPerSlot);
                    if (static_cast<U64>(alignedRbOff) + cand.copyTotalBytes <= maxReadbackBytesThisBatch)
                    {
                        cand.wantsReadback = true;
                        cand.rbBaseOffset = alignedRbOff;
                        batchReadbackBytes = alignedRbOff + cand.copyTotalBytes;
                    }
                }

                cand.job = std::move(job);
                sGpuBcnBatch.push_back(std::move(cand));
            }

            if (!sGpuBcnBatch.empty())
            {
                if (!ensureDirectNativeGpuBcnPipelineAndBuffersLocked(
                        st, slot, batchRawBytes, batchReadbackBytes))
                {
                    // Pipeline/buffer init failed: spill batch to CPU async encoder so no texture is lost.
                    for (auto& bItem : sGpuBcnBatch)
                    {
                        if (bItem.job.mediaRefresh && !bItem.job.mediaRefresh->initialUpload) continue;
                        bItem.job.mediaRefresh.reset();
                        WorldTextureSlotOwner spillOwner{};
                        if (bItem.job.preReservedSlotIdx < kDirectNativeWorldTexSlotCount)
                        {
                            spillOwner = {bItem.job.preReservedSlotIdx, bItem.job.preReservedSlotGen};
                        }
                        (void)enqueueAsyncWorldTexEncode(
                            bItem.job.textureKey,
                            bItem.job.srcWidth,
                            bItem.job.srcHeight,
                            bItem.job.rawPixels.data(),
                            bItem.job.srcComponents,
                            bItem.job.isAlphaOnlyFormat,
                            curFrameForEvict,
                            spillOwner,
                            true);
                    }
                    sGpuBcnBatch.clear();
                }
            }

            std::size_t validWriteIdx = 0u;
            U32 maxBatchMipCount = 1u;
            auto& ngBcn = nextGenState();
            U8* rawUploadBase = (!sGpuBcnBatch.empty() && ngBcn.bcnRawUploadMapped[slot])
                ? static_cast<U8*>(ngBcn.bcnRawUploadMapped[slot])
                : nullptr;

            for (std::size_t bi = 0u; rawUploadBase && bi < sGpuBcnBatch.size(); ++bi)
            {
                if (validWriteIdx > 0u &&
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tGpuBcnBatch0).count() >= maxGpuBcnWallMs)
                {
                    for (std::size_t rem = bi; rem < sGpuBcnBatch.size(); ++rem)
                    {
                        requeuePendingGpuBcnRawJob(sGpuBcnBatch[rem].job);
                    }
                    break;
                }
                auto& item = sGpuBcnBatch[bi];

                D3D12_RESOURCE_DESC wTexDesc = {};
                wTexDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                wTexDesc.Width = item.job.targetW;
                wTexDesc.Height = item.job.targetH;
                wTexDesc.DepthOrArraySize = 1;
                wTexDesc.MipLevels = static_cast<UINT16>(item.layout.mipCount);
                wTexDesc.Format = item.job.chosenFormat;
                wTexDesc.SampleDesc.Count = 1u;
                wTexDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
                wTexDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

                // CRITICAL D3D12 BARRIER LAW: Allocate fresh placed texture + memcpy raw pixels OUTSIDE st.mutex!
                ID3D12Resource* newTex = nullptr;
                U64 allocationBytes = 0u;
                if (!textureSlabAllocator().allocateTexture2D(
                        st.directPresentDevice,
                        wTexDesc,
                        D3D12_RESOURCE_STATE_COMMON,
                        newTex,
                        allocationBytes) ||
                    !newTex)
                {
                    if (newTex) newTex->Release();
                    requeuePendingGpuBcnRawJob(item.job);
                    continue;
                }

                U32 chosenIdx = kDirectNativeWorldTexSlotCount;
                bool committedBcnSlot = false;
                bool staleMediaRefresh = false;
                {
                    WorldTexRegistryLockGuard regLock(st);
                    const U64 texKey = item.job.textureKey;
                    const auto* media = item.job.mediaRefresh.get();
                    const bool generic = !media && !gpuBcnMediaOwnsKeyLocked(st, texKey);
                    if (media)
                    {
                        staleMediaRefresh = !canRecordGpuBcnMediaRefreshLocked(st, item.job, *media);
                        if (!staleMediaRefresh) chosenIdx = media->slot;
                    }
                    else if (!generic)
                    {
                        staleMediaRefresh = true;
                    }
                    else if (item.job.preReservedSlotIdx < kDirectNativeWorldTexSlotCount &&
                        st.directPresentWorldTexKey[item.job.preReservedSlotIdx] == texKey)
                    {
                        chosenIdx = item.job.preReservedSlotIdx;
                    }
                    if (generic && chosenIdx >= kDirectNativeWorldTexSlotCount)
                    {
                        auto itExisting = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(texKey));
                        if (itExisting != st.directPresentWorldTexKeyToSlotIdx.end() &&
                            itExisting->second < kDirectNativeWorldTexSlotCount &&
                            st.directPresentWorldTexKey[itExisting->second] == texKey)
                        {
                            chosenIdx = itExisting->second;
                        }
                    }
                    if (generic && chosenIdx >= kDirectNativeWorldTexSlotCount)
                    {
                        chosenIdx = popFreeWorldTexSlotLocked(st);
                    }
                    if (generic && chosenIdx >= kDirectNativeWorldTexSlotCount)
                    {
                        while (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount &&
                               st.directPresentWorldTexKey[st.nextFreeWorldTexSlotHint] != 0u)
                        {
                            ++st.nextFreeWorldTexSlotHint;
                        }
                        if (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount)
                        {
                            chosenIdx = st.nextFreeWorldTexSlotHint++;
                        }
                    }
                    if (generic && chosenIdx >= kDirectNativeWorldTexSlotCount)
                    {
                        constexpr U32 kClockProbeBudget = 512u;
                        WorldTexEvictionRank bestRank{};
                        U32 cursor = st.worldTexEvictCursor;
                        if (cursor >= kDirectNativeWorldTexSlotCount) cursor = 0u;
                        for (U32 step = 0u; step < kClockProbeBudget; ++step)
                        {
                            const U32 si = cursor;
                            cursor = (cursor + 1u < kDirectNativeWorldTexSlotCount) ? (cursor + 1u) : 0u;
                            if (st.directPresentWorldTexKey[si] == 0u && !wasWorldTexUploadRecorded(si))
                            {
                                chosenIdx = si;
                                st.worldTexEvictCursor = cursor;
                                break;
                            }
                            if (st.directPresentWorldTexDirty[si] || wasWorldTexUploadRecorded(si)) continue;
                            const WorldTexEvictionRank rank = classifyWorldTexSlotEvictionRank(
                                st, si, curFrameForEvict, &pktSceneTexPacket, true);
                            if (rank.eligible(true))
                            {
                                if (rank.tier <= 1u)
                                {
                                    chosenIdx = si;
                                    st.worldTexEvictCursor = cursor;
                                    break;
                                }
                                if (chosenIdx >= kDirectNativeWorldTexSlotCount || rank < bestRank)
                                {
                                    chosenIdx = si;
                                    bestRank = rank;
                                }
                            }
                        }
                        st.worldTexEvictCursor = cursor;
                        if (chosenIdx >= kDirectNativeWorldTexSlotCount)
                        {
                            for (U32 step = kClockProbeBudget; step < kDirectNativeWorldTexSlotCount; ++step)
                            {
                                const U32 si = cursor;
                                cursor = (cursor + 1u < kDirectNativeWorldTexSlotCount) ? (cursor + 1u) : 0u;
                                if (st.directPresentWorldTexKey[si] == 0u && !wasWorldTexUploadRecorded(si))
                                {
                                    chosenIdx = si;
                                    st.worldTexEvictCursor = cursor;
                                    break;
                                }
                                if (st.directPresentWorldTexDirty[si] || wasWorldTexUploadRecorded(si)) continue;
                                const WorldTexEvictionRank rank = classifyWorldTexSlotEvictionRank(
                                    st, si, curFrameForEvict, &pktSceneTexPacket, true);
                                if (rank.eligible(true))
                                {
                                    chosenIdx = si;
                                    st.worldTexEvictCursor = cursor;
                                    break;
                                }
                            }
                        }
                    }

                    if (chosenIdx < kDirectNativeWorldTexSlotCount && !wasWorldTexUploadRecorded(chosenIdx))
                    {
                        ID3D12Resource* oldTex = st.directPresentWorldTexD3D12[chosenIdx];
                        bool canReserve = false;
                        try
                        {
                            pendingWorldTexAllocs.reserve(pendingWorldTexAllocs.size() + 1u);
                            if (oldTex)
                            {
                                st.deferredReleaseQueue.reserve(
                                    st.deferredReleaseQueue.size() + pendingWorldTexAllocs.size() + 1u);
                            }
                            canReserve = true;
                        }
                        catch (...)
                        {
                            canReserve = false;
                        }
                        if (canReserve)
                        {
                            D3D12_RESOURCE_DESC existingDesc = {};
                            if (oldTex) existingDesc = oldTex->GetDesc();
                            const U32 oldLogicalBytes = st.directPresentWorldTexGpuBytes[chosenIdx];
                            const U64 oldTexBytes = oldTex
                                ? (oldLogicalBytes
                                    ? static_cast<U64>(oldLogicalBytes)
                                    : (static_cast<U64>(existingDesc.Width) * existingDesc.Height * 4u))
                                : 0u;
                            const U64 oldAllocBytes = st.directPresentWorldTexAllocationBytes[chosenIdx];
                            const U64 oldPhysBytes = oldTex
                                ? ((oldAllocBytes != 0u && oldAllocBytes != UINT64_MAX) ? oldAllocBytes : oldTexBytes)
                                : 0u;
                            const U64 newPhysBytes = (allocationBytes != 0u && allocationBytes != UINT64_MAX)
                                ? allocationBytes
                                : static_cast<U64>(item.layout.totalGpuBytes);

                            pendingWorldTexAllocs.push_back(PendingWorldTexAllocCommit{
                                chosenIdx,
                                oldTex,
                                oldAllocBytes,
                                oldTexBytes,
                                oldLogicalBytes,
                                st.directPresentWorldTexSubmittedExtent[chosenIdx],
                                st.directPresentWorldTexResourceInSrvState[chosenIdx],
                                newTex,
                                newPhysBytes});

                            const U64 evictedKey = st.directPresentWorldTexKey[chosenIdx];
                            if (evictedKey != texKey)
                            {
                                st.directPresentWorldTexKeyAtomic[chosenIdx].store(0u, std::memory_order_release);
                                if (st.hasWorldMediaSlots) st.worldMediaSlots.reset(chosenIdx);
                                if (st.directPresentWorldTexFirstResidentMip[chosenIdx] != 0u)
                                {
                                    removeWorldTextureMipRestoreLocked(chosenIdx);
                                }
                                bumpWorldTexSlotGenerationLocked(st, chosenIdx, evictedKey);
                                st.worldTexLastSubmittedFrame[chosenIdx] = 0u;
                                st.worldTexLastHudSubmittedFrame[chosenIdx] = 0u;
                            }
                            if (evictedKey != 0u && evictedKey != texKey)
                            {
                                st.directPresentWorldTexKeyToSlotIdx.erase(static_cast<std::uintptr_t>(evictedKey));
                                ++st.worldSlotReplacementsTotal;
                                clearWorldTexDemandTrackingSlot(st, chosenIdx);
                            }

                            clearWorldTexSlotDirtyAndStagingLocked(st, chosenIdx);
                            st.directPresentWorldTexKey[chosenIdx] = texKey;
                            markWorldTexSlotOccupiedLocked(st, chosenIdx);
                            st.directPresentWorldTexKeyToSlotIdx[static_cast<std::uintptr_t>(texKey)] = chosenIdx;
                            st.directPresentWorldTexSrcExtent[chosenIdx] = item.job.cappedSrcExtent;
                            st.directPresentWorldTexSrcExtentAtomic[chosenIdx].store(
                                item.job.cappedSrcExtent, std::memory_order_release);
                            st.directPresentWorldTexWidth[chosenIdx] = static_cast<std::uint16_t>(item.job.targetW);
                            st.directPresentWorldTexHeight[chosenIdx] = static_cast<std::uint16_t>(item.job.targetH);
                            st.directPresentWorldTexFormat[chosenIdx] = static_cast<std::uint16_t>(item.job.chosenFormat);
                            st.directPresentWorldTexMipCount[chosenIdx] = static_cast<std::uint8_t>(item.layout.mipCount);
                            st.directPresentWorldTexHasAlpha[chosenIdx] = item.job.hasAlphaMaskPixels;
                            st.directPresentWorldTexHasAlphaAtomic[chosenIdx].store(
                                item.job.hasAlphaMaskPixels, std::memory_order_release);
                            gpuMipFeedbackTable().hasSemiAlpha[chosenIdx].store(
                                (item.job.hasSemiTransparentPixels || item.job.hasAlphaMaskPixels ||
                                 item.job.chosenFormat == DXGI_FORMAT_BC3_UNORM ||
                                 item.job.chosenFormat == DXGI_FORMAT_BC3_UNORM_SRGB) ? 1u : 0u,
                                std::memory_order_release);
                            st.directPresentWorldTexIsFullyTransparentAtomic[chosenIdx].store(
                                false, std::memory_order_release);
                            st.directPresentWorldTexLru[chosenIdx] = ++st.directPresentWorldTexLruClock;
                            st.directPresentWorldTexLastUsedFrame[chosenIdx] = curFrameForEvict;
                            st.directPresentWorldTexKeyAtomic[chosenIdx].store(texKey, std::memory_order_release);
                            st.worldTexCommitSerialAtomic.fetch_add(1u, std::memory_order_release);
                            updateWorldTexStagedMirrorOnCommit(
                                evictedKey,
                                texKey,
                                item.job.targetW,
                                item.job.targetH,
                                item.job.cappedSrcExtent,
                                item.job.chosenFormat,
                                true,
                                item.job.hasAlphaMaskPixels,
                                item.job.hasSemiTransparentPixels ||
                                item.job.hasAlphaMaskPixels ||
                                item.job.chosenFormat == DXGI_FORMAT_BC3_UNORM ||
                                item.job.chosenFormat == DXGI_FORMAT_BC3_UNORM_SRGB);

                            st.directPresentWorldTexD3D12[chosenIdx] = newTex;
                            syncWorldTexGpuBc5BitLocked(chosenIdx, item.job.chosenFormat == DXGI_FORMAT_BC5_UNORM);
                            st.directPresentWorldTexAllocationBytes[chosenIdx] = newPhysBytes;
                            st.directPresentWorldTexSubmittedExtent[chosenIdx] = 0u;
                            st.directPresentWorldTexFirstResidentMip[chosenIdx] = 0u;
                            st.directPresentWorldTexResourceInSrvState[chosenIdx] = false;
                            recordWorldTexDirtyResidencySlot(chosenIdx);
                            bumpWorldTexResidencyMutationEpoch();
                            st.directPresentWorldTexGpuBytes[chosenIdx] = item.layout.totalGpuBytes;
                            st.residentWorldTexGpuBytes =
                                ((st.residentWorldTexGpuBytes >= oldPhysBytes)
                                    ? (st.residentWorldTexGpuBytes - oldPhysBytes)
                                    : 0u) + newPhysBytes;
                            if (!oldTex) ++st.residentWorldTexGpuCount;

                            const U32 srvSlot = firedodoWorldTexPoolIdxToSrvSlot(chosenIdx);
                            D3D12_SHADER_RESOURCE_VIEW_DESC wSrvDesc = {};
                            wSrvDesc.Format = item.job.chosenFormat;
                            wSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                            wSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                            wSrvDesc.Texture2D.MostDetailedMip = 0u;
                            wSrvDesc.Texture2D.MipLevels = item.layout.mipCount;
                            D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv =
                                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                            cpuSrv.ptr += static_cast<SIZE_T>(srvSlot) *
                                st.directPresentSrvDescriptorSize;
                            st.directPresentDevice->CreateShaderResourceView(newTex, &wSrvDesc, cpuSrv);
                            markMasterSrvDescriptorDirtyLocked(srvSlot);
                            committedBcnSlot = true;
                        }
                    }
                }

                if (!committedBcnSlot)
                {
                    newTex->Release();
                    if (staleMediaRefresh) item.job.mediaRefresh.reset();
                    else requeuePendingGpuBcnRawJob(item.job);
                    continue;
                }

                std::memcpy(
                    rawUploadBase + item.rawUploadOffset,
                    item.job.rawPixels.data(),
                    item.job.rawPixels.size());
                // The GPU reads the upload resource; this job's CPU allocation has no later reader.
                releaseGpuBcnRawAfterUpload(item.job);

                item.wi = chosenIdx;
                item.destination = newTex;
                maxBatchMipCount = std::max(maxBatchMipCount, item.layout.mipCount);

                recordedWorldTexUploadMask[chosenIdx / 64u] |= U64{1} << (chosenIdx % 64u);
                recordedWorldTexUploads[recordedWorldTexUploadCount++] = {
                    chosenIdx, std::max(item.job.targetW, item.job.targetH)};
                if (item.job.mediaRefresh)
                {
                    if (!recordedMediaRefreshes) recordedMediaRefreshes.emplace();
                    auto& receipt = *recordedMediaRefreshes;
                    receipt.entries[receipt.count++] = {std::move(item.job.mediaRefresh), newTex};
                }
                perf.textureBytesUploaded += static_cast<U64>(item.copyTotalBytes);

                if (validWriteIdx != bi)
                {
                    sGpuBcnBatch[validWriteIdx] = std::move(item);
                }
                ++validWriteIdx;
            }
            sGpuBcnBatch.resize(validWriteIdx);

            if (!sGpuBcnBatch.empty())
            {
                const bool useDedicatedComputeQueue =
                    ensureDirectNativeGpuBcnComputeQueueReadyLocked(st, slot) &&
                    ngBcn.bcnComputeCmdListOpen &&
                    ngBcn.bcnComputeCmdList != nullptr;
                ID3D12GraphicsCommandList* bcnCmd = useDedicatedComputeQueue
                    ? ngBcn.bcnComputeCmdList
                    : cmdList;

                // 1. Symmetric COMMON -> UNORDERED_ACCESS entry barriers on scratch & compressed buffers
                D3D12_RESOURCE_BARRIER entryBars[2] = {};
                entryBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                entryBars[0].Transition.pResource = ngBcn.bcnMipScratchDefault;
                entryBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                entryBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                entryBars[0].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

                entryBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                entryBars[1].Transition.pResource = ngBcn.bcnCompressedBlockDefault;
                entryBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                entryBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                entryBars[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                bcnCmd->ResourceBarrier(2u, entryBars);

                bcnCmd->SetComputeRootSignature(ngBcn.bcnRootSig);
                // Phase A tables: t0 = rawUpload, t1 = null; u0 = mipScratch, u1 = null
                bcnCmd->SetComputeRootDescriptorTable(1u, gpuBcnSvGpuHandle(ngBcn, slot, 0u));
                bcnCmd->SetComputeRootDescriptorTable(2u, gpuBcnSvGpuHandle(ngBcn, slot, 2u));

                // 2. Pass 1: CSUnpackBaseMip0Main across all batch items
                bcnCmd->SetPipelineState(ngBcn.bcnUnpackMip0Pso);
                U32 defaultCutoffBits = 0u;
                {
                    const float defaultCutoff = 0.5f;
                    std::memcpy(&defaultCutoffBits, &defaultCutoff, sizeof(U32));
                }
                for (const auto& item : sGpuBcnBatch)
                {
                    if (item.job.hasAlphaMaskPixels && item.layout.mipCount > 1u)
                    {
                        sFas18Telemetry.bcnCutoutMaskCoveragePreservedTotal.fetch_add(
                            1u, std::memory_order_relaxed);
                    }
                    const U32 blockBytes = (item.job.chosenFormat == DXGI_FORMAT_BC1_UNORM) ? 8u : 16u;
                    const U32 cutoffBits = item.job.hasAlphaMaskPixels ? defaultCutoffBits : 0u;
                    const U32 cb[16] = {
                        item.job.srcWidth,
                        item.job.srcHeight,
                        item.job.targetW,
                        item.job.targetH,
                        item.rawUploadOffset,
                        item.mipScratchOffsets[0],
                        0u,
                        item.job.modeFlags,
                        item.job.srcComponents,
                        blockBytes,
                        cutoffBits,
                        0u,
                        0u, 0u, 0u, 0u};
                    bcnCmd->SetComputeRoot32BitConstants(0u, 16u, cb, 0u);
                    bcnCmd->Dispatch(
                        (item.job.targetW + 7u) / 8u,
                        (item.job.targetH + 7u) / 8u,
                        1u);
                }

                D3D12_RESOURCE_BARRIER mipUavBar = {};
                mipUavBar.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                mipUavBar.UAV.pResource = ngBcn.bcnMipScratchDefault;
                bcnCmd->ResourceBarrier(1u, &mipUavBar);

                // 3. Pass 2: CSDownsampleMipPyramidMain across mip levels 1..maxBatchMipCount-1
                if (maxBatchMipCount > 1u)
                {
                    bcnCmd->SetPipelineState(ngBcn.bcnDownsampleMipPso);
                    for (U32 mip = 1u; mip < maxBatchMipCount; ++mip)
                    {
                        bool anyDispatchedAtMip = false;
                        for (const auto& item : sGpuBcnBatch)
                        {
                            if (mip >= item.layout.mipCount) continue;
                            const U32 srcW = item.layout.mips[mip - 1u].width;
                            const U32 srcH = item.layout.mips[mip - 1u].height;
                            const U32 dstW = item.layout.mips[mip].width;
                            const U32 dstH = item.layout.mips[mip].height;
                            const U32 blockBytes = (item.job.chosenFormat == DXGI_FORMAT_BC1_UNORM) ? 8u : 16u;
                            const U32 cutoffBits = item.job.hasAlphaMaskPixels ? defaultCutoffBits : 0u;
                            const U32 cb[16] = {
                                srcW,
                                srcH,
                                dstW,
                                dstH,
                                item.mipScratchOffsets[mip - 1u],
                                item.mipScratchOffsets[mip],
                                0u,
                                item.job.modeFlags,
                                4u,
                                blockBytes,
                                cutoffBits,
                                mip,
                                0u, 0u, 0u, 0u};
                            bcnCmd->SetComputeRoot32BitConstants(0u, 16u, cb, 0u);
                            bcnCmd->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);
                            anyDispatchedAtMip = true;
                        }
                        if (anyDispatchedAtMip && (mip + 1u) < maxBatchMipCount)
                        {
                            bcnCmd->ResourceBarrier(1u, &mipUavBar);
                        }
                    }
                }

                // 4. Transition bcnMipScratchDefault: UNORDERED_ACCESS -> NON_PIXEL_SHADER_RESOURCE
                D3D12_RESOURCE_BARRIER scratchToSrv = {};
                scratchToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                scratchToSrv.Transition.pResource = ngBcn.bcnMipScratchDefault;
                scratchToSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                scratchToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                scratchToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                bcnCmd->ResourceBarrier(1u, &scratchToSrv);

                // 5. Bind Phase B tables: t0 = rawUpload, t1 = mipScratch; u0 = null, u1 = compressedBlocks
                bcnCmd->SetComputeRootDescriptorTable(1u, gpuBcnSvGpuHandle(ngBcn, slot, 4u));
                bcnCmd->SetComputeRootDescriptorTable(2u, gpuBcnSvGpuHandle(ngBcn, slot, 6u));

                const DXGI_FORMAT psoFormats[4] = {
                    DXGI_FORMAT_BC1_UNORM,
                    DXGI_FORMAT_BC3_UNORM,
                    DXGI_FORMAT_BC5_UNORM,
                    DXGI_FORMAT_BC7_UNORM};
                ID3D12PipelineState* const encodePsos[4] = {
                    ngBcn.bcnEncodeBc1Pso,
                    ngBcn.bcnEncodeBc3Pso,
                    ngBcn.bcnEncodeBc5Pso,
                    ngBcn.bcnEncodeBc7Pso};
                for (U32 fi = 0u; fi < 4u; ++fi)
                {
                    bool psoBound = false;
                    const DXGI_FORMAT curFmt = psoFormats[fi];
                    const U32 blockBytes = (curFmt == DXGI_FORMAT_BC1_UNORM) ? 8u : 16u;
                    for (const auto& item : sGpuBcnBatch)
                    {
                        if (item.job.chosenFormat != curFmt) continue;
                        if (!psoBound)
                        {
                            bcnCmd->SetPipelineState(encodePsos[fi]);
                            psoBound = true;
                        }
                        const U32 cutoffBits = item.job.hasAlphaMaskPixels ? defaultCutoffBits : 0u;
                        for (U32 mip = 0u; mip < item.layout.mipCount; ++mip)
                        {
                            const U32 mipW = item.layout.mips[mip].width;
                            const U32 mipH = item.layout.mips[mip].height;
                            const U32 blocksX = std::max<U32>(1u, (mipW + 3u) / 4u);
                            const U32 blocksY = std::max<U32>(1u, (mipH + 3u) / 4u);
                            const U32 cb[16] = {
                                mipW,
                                mipH,
                                mipW,
                                mipH,
                                item.mipScratchOffsets[mip],
                                static_cast<U32>(item.footprints[mip].Offset),
                                item.footprints[mip].Footprint.RowPitch,
                                item.job.modeFlags,
                                4u,
                                blockBytes,
                                cutoffBits,
                                mip,
                                0u, 0u, 0u, 0u};
                            bcnCmd->SetComputeRoot32BitConstants(0u, 16u, cb, 0u);
                            bcnCmd->Dispatch((blocksX + 7u) / 8u, (blocksY + 7u) / 8u, 1u);
                        }
                    }
                }

                // 6. Batched Copy-Prep Barrier
                static thread_local std::vector<D3D12_RESOURCE_BARRIER> sBcnBars;
                sBcnBars.clear();
                sBcnBars.reserve(2u + sGpuBcnBatch.size());
                {
                    D3D12_RESOURCE_BARRIER b = {};
                    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

                    b.Transition.pResource = ngBcn.bcnCompressedBlockDefault;
                    b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                    sBcnBars.push_back(b);

                    b.Transition.pResource = ngBcn.bcnMipScratchDefault;
                    b.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    sBcnBars.push_back(b);

                    for (const auto& item : sGpuBcnBatch)
                    {
                        b.Transition.pResource = item.destination;
                        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                        sBcnBars.push_back(b);
                    }
                }
                bcnCmd->ResourceBarrier(static_cast<UINT>(sBcnBars.size()), sBcnBars.data());

                // 7. CopyTextureRegion (using GetCopyableFootprints for <4x4 tail mips!) + Disk Readback Copy
                for (const auto& item : sGpuBcnBatch)
                {
                    for (U32 mip = 0u; mip < item.layout.mipCount; ++mip)
                    {
                        D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                        dstLoc.pResource = item.destination;
                        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                        dstLoc.SubresourceIndex = mip;

                        D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                        srcLoc.pResource = ngBcn.bcnCompressedBlockDefault;
                        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                        srcLoc.PlacedFootprint = item.footprints[mip];
                        bcnCmd->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
                    }

                    if (item.wantsReadback && ngBcn.bcnReadbackRing[slot] &&
                        (item.rbBaseOffset + item.copyTotalBytes) <= ngBcn.bcnReadbackCapBytes[slot])
                    {
                        bcnCmd->CopyBufferRegion(
                            ngBcn.bcnReadbackRing[slot],
                            item.rbBaseOffset,
                            ngBcn.bcnCompressedBlockDefault,
                            item.outBlockOffset,
                            item.copyTotalBytes);

                        PendingGpuBcnReadbackItem rbItem{};
                        rbItem.usedDirectQueue = !useDedicatedComputeQueue;
                        rbItem.assetUuid = item.job.assetUuid;
                        rbItem.chosenFormat = item.job.chosenFormat;
                        rbItem.targetW = static_cast<U16>(item.job.targetW);
                        rbItem.targetH = static_cast<U16>(item.job.targetH);
                        rbItem.cappedSrcExtent = static_cast<U16>(std::min<U32>(item.job.cappedSrcExtent, 65535u));
                        rbItem.fullWidth = item.job.fullSrcWidth;
                        rbItem.fullHeight = item.job.fullSrcHeight;
                        rbItem.mipCount = static_cast<U8>(item.layout.mipCount);
                        rbItem.metaFlags = static_cast<U8>(
                            kFiredodoBcnMetaFlagAlphaClassKnown |
                            kFiredodoBcnMetaFlagZeroAlphaRgbPreserved |
                            kFiredodoBcnMetaFlagStrictAlphaMaskV2 |
                            (item.job.hasAlphaMaskPixels ? kFiredodoBcnMetaFlagHasAlphaMaskPixels : 0u) |
                            (item.job.hasSemiTransparentPixels ? kFiredodoBcnMetaFlagHasSemiTransparentPixels : 0u) |
                            (item.job.preserveBc7Material ? kFiredodoBcnMetaFlagPreserveBc7Material : 0u));
                        rbItem.unpaddedGpuBytes = item.layout.totalGpuBytes;
                        rbItem.readbackEndOffset = item.rbBaseOffset + item.copyTotalBytes;
                        U32 tightSum = 0u;
                        for (U32 mip = 0u; mip < item.layout.mipCount; ++mip)
                        {
                            const U32 relOff = static_cast<U32>(item.footprints[mip].Offset) - item.outBlockOffset;
                            rbItem.mips[mip].offsetInReadback = item.rbBaseOffset + relOff;
                            rbItem.mips[mip].rowPitch = item.footprints[mip].Footprint.RowPitch;
                            rbItem.mips[mip].tightRowBytes = item.layout.mips[mip].rawRowBytes;
                            rbItem.mips[mip].numRows = item.layout.mips[mip].rowCount;
                            tightSum += rbItem.mips[mip].tightRowBytes * rbItem.mips[mip].numRows;
                        }
                        rbItem.tightTotalBytes = tightSum;
                        sStagedGpuBcnReadbacks.push_back(rbItem);
                    }
                }

                // 8. Symmetric COMMON exit on bcnComputeCmdList + PIXEL_SHADER_RESOURCE on DIRECT cmdList
                sBcnBars.clear();
                {
                    D3D12_RESOURCE_BARRIER b = {};
                    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

                    b.Transition.pResource = ngBcn.bcnCompressedBlockDefault;
                    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    sBcnBars.push_back(b);

                    if (useDedicatedComputeQueue)
                    {
                        for (const auto& item : sGpuBcnBatch)
                        {
                            b.Transition.pResource = item.destination;
                            b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                            b.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                            sBcnBars.push_back(b);

                            if (item.wi < kDirectNativeWorldTexSlotCount)
                            {
                                gpuBcnWorldTexUploadMask[item.wi / 64u] |= U64{1} << (item.wi % 64u);
                            }
                            if (asyncComputeEnabledThisFrame)
                            {
                                sBcnComputeToSrvItems.push_back({item.wi, item.destination});
                            }
                            else
                            {
                                D3D12_RESOURCE_BARRIER toSrv = b;
                                toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                                toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                                sTexToSrvBarriers.push_back(toSrv);
                            }
                        }
                    }
                    else
                    {
                        for (const auto& item : sGpuBcnBatch)
                        {
                            D3D12_RESOURCE_BARRIER toSrv = b;
                            toSrv.Transition.pResource = item.destination;
                            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                            toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                            sTexToSrvBarriers.push_back(toSrv);
                        }
                    }
                }
                bcnCmd->ResourceBarrier(static_cast<UINT>(sBcnBars.size()), sBcnBars.data());

                gpuBcnBatchTotalCount = static_cast<U32>(sGpuBcnBatch.size());
                for (const auto& item : sGpuBcnBatch)
                {
                    if (item.job.chosenFormat == DXGI_FORMAT_BC7_UNORM ||
                        item.job.chosenFormat == DXGI_FORMAT_BC7_UNORM_SRGB)
                    {
                        ++gpuBcnBc7BatchCount;
                    }
                }
                if (useDedicatedComputeQueue)
                {
                    gpuBcnComputeRecordedCount = gpuBcnBatchTotalCount;
                }
                else
                {
                    perf.resourceBarrierCalls += 5u;
                    perf.resourceTransitionsCount += static_cast<U32>(4u + sGpuBcnBatch.size());
                    // Direct CL remains bound to unified global descriptor heaps.
                }
            }
        }


        if (!sTexToSrvBarriers.empty())
        {
            cmdList->ResourceBarrier(
                static_cast<UINT>(sTexToSrvBarriers.size()),
                sTexToSrvBarriers.data());
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += static_cast<U32>(sTexToSrvBarriers.size());
        }

        if (asyncComputeEnabledThisFrame &&
            (asyncCopyRecordedCount > 0u || gpuBcnComputeRecordedCount > 0u))
        {
            auto& ngEarly = nextGenState();
            if (asyncCopyRecordedCount > 0u)
            {
                HRESULT earlyCopyCloseHr = S_OK;
                if (ngEarly.copyCmdListOpen && ngEarly.copyCmdList)
                {
                    if (ngEarly.copyTsQueryHeap && ngEarly.copyTsReadback)
                    {
                        const U32 tsBase = slot * DirectNativeNextGenState::kCopyTsSlotsPerFrame;
                        ngEarly.copyCmdList->EndQuery(
                            ngEarly.copyTsQueryHeap,
                            D3D12_QUERY_TYPE_TIMESTAMP,
                            tsBase + 1u);
                        ngEarly.copyCmdList->ResolveQueryData(
                            ngEarly.copyTsQueryHeap,
                            D3D12_QUERY_TYPE_TIMESTAMP,
                            tsBase + 0u,
                            2u,
                            ngEarly.copyTsReadback,
                            static_cast<UINT64>(tsBase + 0u) * sizeof(UINT64));
                        ngEarly.copyTsValidMask[slot] = 1u;
                    }
                    earlyCopyCloseHr = ngEarly.copyCmdList->Close();
                    ngEarly.copyCmdListOpen = false;
                }
                if (FAILED(earlyCopyCloseHr) ||
                    !ngEarly.copyQueue || !ngEarly.copyFence || !ngEarly.copyCmdList ||
                    ngEarly.copyFenceValue >= UINT64_MAX - 1u)
                {
                    return false;
                }
                ID3D12CommandList* copyLists[] = {ngEarly.copyCmdList};
                ngEarly.copyQueue->ExecuteCommandLists(1u, copyLists);
                earlyAsyncCopySigVal = ++ngEarly.copyFenceValue;
                ngEarly.copySlotFenceValues[slot] = earlyAsyncCopySigVal;
                if (FAILED(ngEarly.copyQueue->Signal(ngEarly.copyFence, earlyAsyncCopySigVal)))
                {
                    (void)drainDirectNativeAsyncCopyQueueLocked(st, "early-async-copy-signal-fail", true);
                    return false;
                }
                ngEarly.asyncCopyTexturesUploaded += asyncCopyRecordedCount;
                ngEarly.asyncCopyBytesUploaded += asyncCopyRecordedBytes;
                ++perf.executeCommandListsCount;
                asyncCopySubmittedEarly = true;
                if (earlyCopySubmittedPtr) *earlyCopySubmittedPtr = true;
            }
            if (gpuBcnComputeRecordedCount > 0u)
            {
                HRESULT earlyBcnCloseHr = S_OK;
                if (ngEarly.bcnComputeCmdListOpen && ngEarly.bcnComputeCmdList)
                {
                    earlyBcnCloseHr = ngEarly.bcnComputeCmdList->Close();
                    ngEarly.bcnComputeCmdListOpen = false;
                }
                if (FAILED(earlyBcnCloseHr) ||
                    !ngEarly.bcnComputeQueue || !ngEarly.bcnComputeFence || !ngEarly.bcnComputeCmdList ||
                    ngEarly.bcnComputeFenceValue >= UINT64_MAX - 1u)
                {
                    return false;
                }
                ID3D12CommandList* bcnLists[] = {ngEarly.bcnComputeCmdList};
                ngEarly.bcnComputeQueue->ExecuteCommandLists(1u, bcnLists);
                earlyBcnComputeSigVal = ++ngEarly.bcnComputeFenceValue;
                ngEarly.bcnComputeSlotFenceValues[slot] = earlyBcnComputeSigVal;
                ngEarly.bcnLastSubmitFrame = activeViewerFrameCount64();
                ngEarly.bcnLastSubmitTime = std::chrono::steady_clock::now();
                if (FAILED(ngEarly.bcnComputeQueue->Signal(ngEarly.bcnComputeFence, earlyBcnComputeSigVal)))
                {
                    (void)drainDirectNativeGpuBcnQueueLocked(st, "early-gpu-bcn-signal-fail", true);
                    return false;
                }
                ++perf.executeCommandListsCount;
                bcnComputeSubmittedEarly = true;
                if (earlyBcnSubmittedPtr) *earlyBcnSubmittedPtr = true;
            }
        }
    }
    if (recordedWorldTexUploadCount > 0u)
    {
        bool anyAlphaUploadForCsm = false;
        for (U32 ui = 0u; ui < recordedWorldTexUploadCount; ++ui)
        {
            const U32 uwi = recordedWorldTexUploads[ui].slot;
            if (uwi < kDirectNativeWorldTexSlotCount &&
                st.directPresentWorldTexHasAlphaAtomic[uwi].load(std::memory_order_relaxed))
            {
                anyAlphaUploadForCsm = true;
                break;
            }
        }
        if (anyAlphaUploadForCsm)
        {
            ++sCsmWorldTexUploadEpoch;
        }
    }
    const auto tTexUpload1 = std::chrono::steady_clock::now();
    perf.cpuTexUploadRecordMs = std::chrono::duration<double, std::milli>(tTexUpload1 - tTexUpload0).count();
    partEnds(lasted.compress);
    if (perf.cpuTexUploadRecordMs >= 100.0)
    {
        LL_INFOS("Firedodo")
            << "[D3D12TexUploadSlow] frame=" << st.directPresentFrameSerial
            << " ms=" << perf.cpuTexUploadRecordMs
            << " queue=" << lasted.queue
            << " makeRoom=" << lasted.makeRoom
            << " newTextures=" << lasted.newTextures
            << " buffer=" << lasted.buffer
            << " copy=" << lasted.copy
            << " commands=" << lasted.commands
            << " compress=" << lasted.compress
            << " uploads=" << recordedWorldTexUploadCount
            << " uploadedMB=" << (static_cast<double>(perf.textureBytesUploaded) / (1024.0 * 1024.0))
            << LL_ENDL;
    }
    textureUploadCpu.finish();
    return true;
    }

    bool DirectNativePresentRecorder::runFrameConstantsTargetsAndVertexUpload()
    {
        const auto& pktSettings = *pktSettingsPtr;
        const auto& pktSceneVerts = *pktSceneVertsPtr;
        const auto& pktSceneIndices = *pktSceneIndicesPtr;
        const auto& pktSceneDraws = *pktSceneDrawsPtr;
        const auto& pktPickableObjs = *pktPickableObjsPtr;
        const auto& pktSceneTexPacket = *pktSceneTexPacketPtr;
        const auto& pktScenePbrRolePairs = *pktScenePbrRolePairsPtr;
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
        const auto& pktPunctualLights = *pktPunctualLightsPtr;
        const auto& pktTerrainRegions = *pktTerrainRegionsPtr;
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
        const auto& pktEepSkyParams = *pktEepSkyParamsPtr;
        const auto& pktEepSunColor = *pktEepSunColorPtr;
        const auto& pktEepAmbientColor = *pktEepAmbientColorPtr;
        const auto& pktEepZenithMoon = *pktEepZenithMoonPtr;
        const auto& pktEepHorizonHaze = *pktEepHorizonHazePtr;
        const auto& pktEepCloudColor = *pktEepCloudColorPtr;
        const auto& pktEepWaterFogColor = *pktEepWaterFogColorPtr;
        const auto& pktPbrSkyLighting = *pktPbrSkyLightingPtr;
        const auto& pktPlanarMirrorVp = *pktPlanarMirrorVpPtr;
        const auto& pktPlanarMirrorPlane = *pktPlanarMirrorPlanePtr;
        const auto& pktCloudScrollXY = *pktCloudScrollXYPtr;
        const auto& pktCloudScaleCoverageDensity = *pktCloudScaleCoverageDensityPtr;
        const auto& pktMoonDirection = *pktMoonDirectionPtr;
        const auto& pktMoonPhaseAndBrightness = *pktMoonPhaseAndBrightnessPtr;
        const auto& pktStarBrightnessAndTime = *pktStarBrightnessAndTimePtr;
        const auto& pktSunBillboardUpAndScale = *pktSunBillboardUpAndScalePtr;
        const auto& pktMoonBillboardUpAndScale = *pktMoonBillboardUpAndScalePtr;
        const auto& pktLocalProbePosAndRadius = *pktLocalProbePosAndRadiusPtr;
        const auto& pktLocalProbeExtentsAndAmbiance = *pktLocalProbeExtentsAndAmbiancePtr;
        const auto& pktLocalProbeKeys = *pktLocalProbeKeysPtr;
        const auto& pktLocalProbeInvQuat = *pktLocalProbeInvQuatPtr;
        const auto& pktDisplayPolicy = *pktDisplayPolicyPtr;
        (void)pktSettings; (void)pktSceneVerts; (void)pktSceneIndices; (void)pktSceneDraws; (void)pktPickableObjs;
        (void)pktSceneTexPacket; (void)pktScenePbrRolePairs;
        (void)pktImpostorVerts; (void)pktImpostorIndices; (void)pktImpostorDraws; (void)pktImpostorJobs; (void)pktImpostorBillboards;
        (void)pktWaterExclVerts; (void)pktWaterExclIndices; (void)pktWaterExclDraws;
        (void)pktSelectionOutlineVerts; (void)pktSelectionFaceOverlay; (void)pktSelectionOutlines;
        (void)pktSelectionMeshVerts; (void)pktSelectionMeshIndices;
        (void)pktPunctualLights; (void)pktTerrainRegions; (void)pktRegionWaterEntries;
        (void)pktProjectorSpheres; (void)pktProjectorViewProjs;
        (void)pktViewMatrix; (void)pktProjMatrix; (void)pktViewProjMatrix; (void)pktInvViewProjMatrix;
        (void)pktCamOrigin; (void)pktSunDir; (void)pktJitterPixels;
        (void)pktEepSkyParams; (void)pktEepSunColor; (void)pktEepAmbientColor; (void)pktEepZenithMoon;
        (void)pktEepHorizonHaze; (void)pktEepCloudColor; (void)pktEepWaterFogColor; (void)pktPbrSkyLighting;
        (void)pktPlanarMirrorVp; (void)pktPlanarMirrorPlane;
        (void)pktCloudScrollXY; (void)pktCloudScaleCoverageDensity; (void)pktMoonDirection;
        (void)pktMoonPhaseAndBrightness; (void)pktStarBrightnessAndTime; (void)pktSunBillboardUpAndScale; (void)pktMoonBillboardUpAndScale;
        (void)pktLocalProbePosAndRadius; (void)pktLocalProbeExtentsAndAmbiance; (void)pktLocalProbeKeys; (void)pktLocalProbeInvQuat; (void)pktDisplayPolicy;
        auto& frameProbe = st.directPresentLocalProbeFrames[slot]; (void)frameProbe;
    NativeSceneCpuPhaseScope frameSetupCpu(cpuProbe, CpuPhase::FrameSetup);

    curQuantizedSunDir = {
        static_cast<S32>(std::lround(
            (std::isfinite(pktSunDir[0]) ? pktSunDir[0] : 0.0f) * 512.0f)),
        static_cast<S32>(std::lround(
            (std::isfinite(pktSunDir[1]) ? pktSunDir[1] : 0.0f) * 512.0f)),
        static_cast<S32>(std::lround(
            (std::isfinite(pktSunDir[2]) ? pktSunDir[2] : 1.0f) * 512.0f))};
    rtxReplaceShadowsActive = pktSettings.renderRtxReplaceShadows;
    const float rtxShadowPenumbra = std::clamp(pktSettings.renderRtxShadowPenumbra, 0.0f, 2.5f);
    // R79 (B3): Respect full UI range [0.5, 4.0] (default 1.5) instead of clamping to [0, 1].
    const float rtxShadowClarity = std::clamp(pktSettings.renderRtxShadowClarity, 0.5f, 4.0f);
    const double rtxCascade0Rad = firedodoCsmCascadeOrthoRadiusMeters(0u, rtxReplaceShadowsActive, rtxShadowClarity);

    activeShadowDim = std::max<U32>(512u, st.directPresentShadowMapDim);
    static thread_local bool sHasCachedCsm = false;
    static thread_local U32 sLastCsmShadowMapDim = 0u;
    static thread_local bool sLastCsmRtxReplaceShadowsActive = false;
    static thread_local float sLastCsmRtxShadowClarity = 1.5f;
    static thread_local std::array<S32, 3> sLastCsmQuantizedSunDir = {0, 0, 0};
    static thread_local std::array<float, 3> sLastCsmCamOrigin = {0.0f, 0.0f, 0.0f};
    static thread_local std::array<float, 4> sLastCsmSplits = {0.0f, 0.0f, 0.0f, 0.0f};
    static thread_local std::array<std::array<float, 16>, 4> sLastCsmViewProj{};
    bool allCascadesAnchoredAndSameSun = true;
    for (std::size_t ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
    {
        const auto& cmMeta = sStaticShadowCache.cascades[ci];
        if (!cmMeta.hasWorldAnchor ||
            cmMeta.quantizedSunDir != curQuantizedSunDir ||
            cmMeta.rtxReplaceShadowsActive != rtxReplaceShadowsActive)
        {
            allCascadesAnchoredAndSameSun = false;
            break;
        }
    }
    if (sHasCachedCsm &&
        sLastCsmShadowMapDim == activeShadowDim &&
        allCascadesAnchoredAndSameSun &&
        sLastCsmRtxReplaceShadowsActive == rtxReplaceShadowsActive &&
        std::fabs(sLastCsmRtxShadowClarity - rtxShadowClarity) <= 1e-4f &&
        sLastCsmQuantizedSunDir == curQuantizedSunDir &&
        pktCamOrigin == sLastCsmCamOrigin)
    {
        st.csmSplits = sLastCsmSplits;
        st.csmViewProj = sLastCsmViewProj;
    }
    else
    {
        std::array<float, 3> snappedSunDir = {
            static_cast<float>(curQuantizedSunDir[0]) / 4096.0f,
            static_cast<float>(curQuantizedSunDir[1]) / 4096.0f,
            static_cast<float>(curQuantizedSunDir[2]) / 4096.0f};
        const float sunNormSq =
            snappedSunDir[0] * snappedSunDir[0] +
            snappedSunDir[1] * snappedSunDir[1] +
            snappedSunDir[2] * snappedSunDir[2];
        if (sunNormSq > 1e-6f)
        {
            const float invSunNorm = 1.0f / std::sqrt(sunNormSq);
            snappedSunDir[0] *= invSunNorm;
            snappedSunDir[1] *= invSunNorm;
            snappedSunDir[2] *= invSunNorm;
        }
        else
        {
            snappedSunDir = pktSunDir;
        }
        buildD3D12CascadedShadowMatrices(
            snappedSunDir,
            pktCamOrigin,
            0.25f,
            220.0f,
            activeShadowDim,
            st.csmSplits,
            st.csmViewProj);
        {
            const double camX = std::isfinite(pktCamOrigin[0]) ? static_cast<double>(pktCamOrigin[0]) : 0.0;
            const double camY = std::isfinite(pktCamOrigin[1]) ? static_cast<double>(pktCamOrigin[1]) : 0.0;
            const double camZ = std::isfinite(pktCamOrigin[2]) ? static_cast<double>(pktCamOrigin[2]) : 0.0;

            // Fas 19 (P0.5): World-anchor all 4 CSM cascades [0..3] independently in light space so static
            // shadow cache slices [0..3] remain valid across sub-roam camera motion & stationary camera frames!
            const auto& mRef = st.csmViewProj[3];
            const double refOldSpan = static_cast<double>(st.csmSplits[3]) * 2.0;
            const double refInvSx = refOldSpan * 0.5;
            const double rx = static_cast<double>(mRef[0]) * refInvSx;
            const double ry = static_cast<double>(mRef[1]) * refInvSx;
            const double rz = static_cast<double>(mRef[2]) * refInvSx;
            const double ux = static_cast<double>(mRef[4]) * refInvSx;
            const double uy = static_cast<double>(mRef[5]) * refInvSx;
            const double uz = static_cast<double>(mRef[6]) * refInvSx;
            const double refOldZSpan = std::max(refOldSpan * 1.5, 160.0) * 2.0;
            const double fx = static_cast<double>(mRef[8]) * refOldZSpan;
            const double fy = static_cast<double>(mRef[9]) * refOldZSpan;
            const double fz = static_cast<double>(mRef[10]) * refOldZSpan;

            const double lightCamX = rx * camX + ry * camY + rz * camZ;
            const double lightCamY = ux * camX + uy * camY + uz * camZ;
            const double lightCamZWorld = fx * camX + fy * camY + fz * camZ;
            const double resD = static_cast<double>(std::max<U32>(64u, activeShadowDim));

            const std::array<double, 4> kCascadeRad = {
                rtxCascade0Rad,
                firedodoCsmCascadeOrthoRadiusMeters(1u, rtxReplaceShadowsActive, rtxShadowClarity),
                firedodoCsmCascadeOrthoRadiusMeters(2u, rtxReplaceShadowsActive, rtxShadowClarity),
                firedodoCsmCascadeOrthoRadiusMeters(3u, rtxReplaceShadowsActive, rtxShadowClarity)};
            const std::array<double, 4> kCascadeRoamMargin = {
                rtxReplaceShadowsActive ? std::clamp(kCascadeRad[0] * 0.44, 1.8, 4.5) : 2.5,
                rtxReplaceShadowsActive ? std::clamp(kCascadeRad[1] * 0.19, 3.0, 6.5) : 6.0,
                rtxReplaceShadowsActive ? 10.0 : 14.0,
                14.0};
            const std::array<double, 4> kCascadeZHalf = {
                160.0,
                160.0,
                rtxReplaceShadowsActive ? 320.0 : 708.0,
                708.0};
            const std::array<double, 4> kCascadeZStepMeters = {
                16.0,
                16.0,
                rtxReplaceShadowsActive ? 16.0 : 32.0,
                32.0};

            st.csmSplits = rtxReplaceShadowsActive
                ? std::array<float, 4>{
                      static_cast<float>(6.25 * (kCascadeRad[0] / 6.8)),
                      static_cast<float>(20.0 * (kCascadeRad[1] / 24.0)),
                      static_cast<float>(68.0 * (kCascadeRad[2] / 78.0)),
                      220.0f}
                : std::array<float, 4>{6.25f, 28.0f, 90.0f, 220.0f};
            for (std::size_t ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
            {
                auto& sliceMeta = sStaticShadowCache.cascades[ci];
                const double radC = kCascadeRad[ci];
                const double roamC = kCascadeRoamMargin[ci];
                const double zHalfC = kCascadeZHalf[ci];
                const double szC = 1.0 / (zHalfC * 2.0);
                const double zStepNdcC = kCascadeZStepMeters[ci] * szC;
                const double lightCamZNdc = lightCamZWorld * szC;
                // In stock mode, far cascades 2 & 3 share Cascade 3's texel snap grid since 236m == 2 * 118m.
                const double snapRad = (ci >= 2u && !rtxReplaceShadowsActive) ? kCascadeRad[3] : radC;
                const double texelSizeC = (snapRad * 2.0) / resD;

                const bool needReanchor =
                    !sliceMeta.hasWorldAnchor ||
                    sliceMeta.rtxReplaceShadowsActive != rtxReplaceShadowsActive ||
                    std::fabs(sliceMeta.orthoRadiusMeters - static_cast<float>(radC)) > 1e-4f ||
                    sliceMeta.quantizedSunDir != curQuantizedSunDir ||
                    std::fabs(lightCamX - sliceMeta.anchorLightX) > roamC ||
                    std::fabs(lightCamY - sliceMeta.anchorLightY) > roamC ||
                    std::fabs(lightCamZNdc - sliceMeta.anchorLightZ) > zStepNdcC;
                if (needReanchor)
                {
                    sliceMeta.anchorLightX = std::floor(lightCamX / texelSizeC) * texelSizeC;
                    sliceMeta.anchorLightY = std::floor(lightCamY / texelSizeC) * texelSizeC;
                    sliceMeta.anchorLightZ = std::floor(lightCamZNdc / zStepNdcC) * zStepNdcC;
                    sliceMeta.quantizedSunDir = curQuantizedSunDir;
                    sliceMeta.rtxReplaceShadowsActive = rtxReplaceShadowsActive;
                    sliceMeta.orthoRadiusMeters = static_cast<float>(radC);
                    sliceMeta.hasWorldAnchor = true;
                    sliceMeta.valid = false;
                }

                const double sx = 1.0 / radC;
                const float tx = static_cast<float>((lightCamX - sliceMeta.anchorLightX) * sx);
                const float ty = static_cast<float>((lightCamY - sliceMeta.anchorLightY) * sx);
                const float tz = static_cast<float>(0.5 + (lightCamZNdc - sliceMeta.anchorLightZ));
                st.csmViewProj[ci] = {
                    static_cast<float>(rx * sx), static_cast<float>(ry * sx), static_cast<float>(rz * sx), tx,
                    static_cast<float>(ux * sx), static_cast<float>(uy * sx), static_cast<float>(uz * sx), ty,
                    static_cast<float>(fx * szC), static_cast<float>(fy * szC), static_cast<float>(fz * szC), tz,
                    0.0f, 0.0f, 0.0f, 1.0f};
            }
        }
        sLastCsmShadowMapDim = activeShadowDim;
        sLastCsmRtxReplaceShadowsActive = rtxReplaceShadowsActive;
        sLastCsmRtxShadowClarity = rtxShadowClarity;
        sLastCsmQuantizedSunDir = curQuantizedSunDir;
        sLastCsmCamOrigin = pktCamOrigin;
        sLastCsmSplits = st.csmSplits;
        sLastCsmViewProj = st.csmViewProj;
        sHasCachedCsm = true;
    }

    timeSec = (pktTimeSeconds >= 0.0f)
        ? pktTimeSeconds
        : static_cast<float>(activeElapsedSeconds());
    const auto& activeShadowViewProj = st.csmViewProj[2]; activeShadowViewProjPtr = &activeShadowViewProj;

    // Wave B: Initialize master SRV fallback descriptors ONLY ONCE per st.directPresentSrvMasterHeap instance
    // (never overwrite live 5u CSM / 8210..8211u Impostor / 8214..8217u Water+Mirror / 8218..8225u Multi-Probe SRVs!).
    if (st.directPresentSrvMasterHeap &&
        masterSrvCacheState().lastWave2BFallbackInitMasterHeap != st.directPresentSrvMasterHeap)
    {
        writeWave2BMasterHeapTypedFallbackSrvsLocked(
            st.directPresentDevice,
            st.directPresentSrvMasterHeap,
            st.directPresentSrvDescriptorSize,
            st.directPresentShadowDepthD3D12);
    }
    ebActiveThisFrame = isEnhancedBarriersActiveForDevice(st.directPresentDevice);
    {
        auto& ngPlan = nextGenState();
        ngPlan.gtaoOcclusionInCommon = true;
        if (hdrWorldColor && !zeroGlStartupOrDisconnected && st.directPresentWorldStarted &&
            st.directPresentDevice != nullptr)
        {
            using namespace firedodo_d3d12_render_graph;
            const bool aliasingOn = transientAliasingEnabled();
            RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
            RgDeferReleaseFn deferFn =
                (st.directPresentFence != nullptr) ? rgDeferReleaseToQueue : nullptr;

            auto makeTexReq = [](
                RgTransientSlot slotEnum,
                U32 w,
                U32 h,
                DXGI_FORMAT texFmt,
                D3D12_RESOURCE_FLAGS flags,
                U32 firstPass,
                U32 lastPass,
                bool hasClear = true,
                float clearValRgb = 0.0f,
                float clearValAlpha = 0.0f) noexcept
            {
                FiredodoTransientHeapPool::SlotRequest req{};
                req.slot = slotEnum;
                req.desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                req.desc.Width = std::max<U32>(1u, w);
                req.desc.Height = std::max<U32>(1u, h);
                req.desc.DepthOrArraySize = 1;
                req.desc.MipLevels = 1;
                req.desc.Format = texFmt;
                req.desc.SampleDesc.Count = 1u;
                req.desc.Flags = flags;
                req.hasClearValue = hasClear;
                if (hasClear)
                {
                    req.clearValue.Format = texFmt;
                    req.clearValue.Color[0] = clearValRgb;
                    req.clearValue.Color[1] = clearValRgb;
                    req.clearValue.Color[2] = clearValRgb;
                    req.clearValue.Color[3] = clearValAlpha;
                }
                req.firstUsePass = firstPass;
                req.lastUsePass = lastPass;
                req.queueKind = RgQueueKind::Direct;
                return req;
            };

            std::array<FiredodoTransientHeapPool::SlotRequest, 15> directReqs{};
            std::size_t directReqN = 0u;
            const bool planGtao = !pktNoPost && !pktDisplayPolicy.noPost && pktGtaoEnabled && pktSsaoEffect > 1e-4f;
            if (planGtao)
            {
                // GTAO packs AO (R) + bent normals (GBA) in RGBA8_UNORM (nextgen_targets.cpp:1448, 1500).
                // Match the transient plan format and clear value so ensureDynamicSlot reuses the placed
                // aliased resources instead of falling back to per-frame committed allocations.
                static const bool sGtaoRgba8Plan = readEnvBoolFlag("FIREDODO_D3D12_GTAO_RG_RGBA8", true);
                const DXGI_FORMAT gtaoPlanFmt = sGtaoRgba8Plan
                    ? DXGI_FORMAT_R8G8B8A8_UNORM
                    : DXGI_FORMAT_R8_UNORM;
                auto makeGtaoReq = [&](RgTransientSlot slotEnum, U32 firstPass, U32 lastPass) noexcept {
                    auto req = makeTexReq(
                        slotEnum, renderW, renderH, gtaoPlanFmt,
                        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, firstPass, lastPass, true, 1.0f, 1.0f);
                    if (sGtaoRgba8Plan)
                    {
                        req.clearValue.Color[0] = 1.0f;
                        req.clearValue.Color[1] = 0.5f;
                        req.clearValue.Color[2] = 0.5f;
                        req.clearValue.Color[3] = 1.0f;
                    }
                    return req;
                };
                directReqs[directReqN++] = makeGtaoReq(RgTransientSlot::GtaoRaw, 0u, 0u);
                directReqs[directReqN++] = makeGtaoReq(RgTransientSlot::GtaoOcclusion, 0u, 3u);
            }
            // Keep WaterExclusion alive through Epilogue VolFogComposite (pass 6) so per-pixel water
            // exclusion masks never alias with DlssReactiveMask (4..6) or DxrScratchA/B (5..6).
            directReqs[directReqN++] = makeTexReq(
                RgTransientSlot::WaterExclusion, renderW, renderH, DXGI_FORMAT_R8_UNORM,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 2u, 6u, true, 0.0f, 0.0f);
            if (wboitTrialEnabled() || riggedAlphaWboitEnabled())
            {
                directReqs[directReqN++] = makeTexReq(
                    RgTransientSlot::WboitAccum, renderW, renderH, DXGI_FORMAT_R16G16B16A16_FLOAT,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 2u, 3u, true, 0.0f, 0.0f);
                directReqs[directReqN++] = makeTexReq(
                    RgTransientSlot::WboitReveal, renderW, renderH, DXGI_FORMAT_R8_UNORM,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 2u, 3u, true, 1.0f, 1.0f);
            }
            if (pktSettings.renderDlssMode != 0)
            {
                directReqs[directReqN++] = makeTexReq(
                    RgTransientSlot::DlssReactiveMask, renderW, renderH, DXGI_FORMAT_R8_UNORM,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    4u, 6u, true, 0.0f, 0.0f);
            }
            if (pktSettings.renderDirectXRaytracing &&
                (firedodoQueryDirectNativeDxrReflectionsEnabled() ||
                 firedodoQueryDirectNativeDxrIndirectBounceEnabled()))
            {
                directReqs[directReqN++] = makeTexReq(
                    RgTransientSlot::DxrScratchA, renderW, renderH, DXGI_FORMAT_R16G16B16A16_FLOAT,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    5u, 5u, true, 0.0f, 0.0f);
                directReqs[directReqN++] = makeTexReq(
                    RgTransientSlot::DxrScratchB, renderW, renderH, DXGI_FORMAT_R16G16B16A16_FLOAT,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    5u, 6u, true, 0.0f, 0.0f);
            }
            const bool postSrcScaled = (pktSettings.renderDlssMode != 0) || (pktSettings.renderFsaaType == 4u) || pktSettings.renderNativeTaa;
            const U32 postW = postSrcScaled ? width : renderW;
            const U32 postH = postSrcScaled ? height : renderH;
            if (!pktNoPost && !pktDisplayPolicy.noPost && (pktDisplayPolicy.dofEnabled || pktDofEnabled))
            {
                directReqs[directReqN++] = makeTexReq(
                    RgTransientSlot::PostDofHdr, postW, postH, DXGI_FORMAT_R16G16B16A16_FLOAT,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 7u, 8u, true, 0.0f, 0.0f);
            }
            if (!pktNoPost && !pktDisplayPolicy.noPost &&
                ((pktDisplayPolicy.bloomEnabled && pktDisplayPolicy.bloomIntensity > 1e-4f) ||
                 (pktBloomEnabled && pktBloomIntensity > 1e-4f)))
            {
                U32 bw = postW;
                U32 bh = postH;
                for (U32 bm = 0u; bm < 5u; ++bm)
                {
                    bw = std::max<U32>(1u, bw >> 1u);
                    bh = std::max<U32>(1u, bh >> 1u);
                    directReqs[directReqN++] = makeTexReq(
                        static_cast<RgTransientSlot>(static_cast<U32>(RgTransientSlot::PostBloomMip0) + bm),
                        bw, bh, DXGI_FORMAT_R16G16B16A16_FLOAT,
                        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 8u, 8u, true, 0.0f, 0.0f);
                }
            }
            if (!pktNoPost && !pktDisplayPolicy.noPost &&
                (pktDisplayPolicy.fsaaMode > 0u || pktFsaaMode > 0u || pktDisplayPolicy.casSharpness > 1e-3f))
            {
                directReqs[directReqN++] = makeTexReq(
                    RgTransientSlot::PostAaTemp, width, height, fmt,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 8u, 9u, true, 0.0f, 0.0f);
            }
            ngPlan.directTransientPool.planFrame(
                st.directPresentDevice, directReqs.data(), directReqN, aliasingOn, deferFn, &deferCtx);

            std::array<FiredodoTransientHeapPool::SlotRequest, 4> epReqs{};
            std::size_t epReqN = 0u;
            const U32 halfW = std::max<U32>(1u, renderW / 2u);
            const U32 halfH = std::max<U32>(1u, renderH / 2u);
            auto makeEpReq = [&](RgTransientSlot slotEnum, U32 passIdx) noexcept {
                auto req = makeTexReq(
                    slotEnum, halfW, halfH, DXGI_FORMAT_R16G16B16A16_FLOAT,
                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, passIdx, passIdx, false);
                req.queueKind = RgQueueKind::Compute;
                return req;
            };
            if (pktSettings.renderUseSsgi && pktSettings.renderSsgiBounceIntensity > 1e-3f)
            {
                epReqs[epReqN++] = makeEpReq(RgTransientSlot::SsgiRaw, 0u);
            }
            if (pktSettings.renderScreenSpaceReflections)
            {
                epReqs[epReqN++] = makeEpReq(RgTransientSlot::SsrHalfRes, 1u);
            }
            if (pktSettings.renderVolumetricRays && pktSettings.renderVolumetricDensity > 1e-3f)
            {
                epReqs[epReqN++] = makeEpReq(RgTransientSlot::VolRaysHalfRes, 2u);
            }
            // R91: Volumetric Fog uses dedicated 160x90x64 Texture3D froxel volumes instead of 2D VolFogHalfRes.
            ngPlan.epilogueComputeTransientPool.planFrame(
                st.directPresentDevice, epReqs.data(), epReqN, aliasingOn, deferFn, &deferCtx);

            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::GtaoRaw)) ngPlan.gtaoRawTex = nullptr;
            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::GtaoOcclusion)) ngPlan.gtaoOcclusionTex = nullptr;
            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::WaterExclusion)) ngPlan.waterExclusionMaskD3D12 = nullptr;
            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::WboitAccum)) ngPlan.wboitAccumD3D12 = nullptr;
            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::WboitReveal)) ngPlan.wboitRevealD3D12 = nullptr;
            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::DlssReactiveMask)) ngPlan.directPresentDlssReactiveMaskD3D12 = nullptr;
            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::DxrScratchA)) ngPlan.dxrDenoiseScratchA_D3D12 = nullptr;
            if (!ngPlan.directTransientPool.getResource(RgTransientSlot::DxrScratchB)) ngPlan.dxrDenoiseScratchB_D3D12 = nullptr;
            if (!ngPlan.epilogueComputeTransientPool.getResource(RgTransientSlot::SsgiRaw)) ngPlan.ssgiRawD3D12 = nullptr;
            if (!ngPlan.epilogueComputeTransientPool.getResource(RgTransientSlot::SsrHalfRes)) ngPlan.ssrHalfResD3D12 = nullptr;
            if (!ngPlan.epilogueComputeTransientPool.getResource(RgTransientSlot::VolRaysHalfRes)) ngPlan.volRaysHalfResD3D12 = nullptr;
            if (!ngPlan.epilogueComputeTransientPool.getResource(RgTransientSlot::VolFogHalfRes)) ngPlan.volFogHalfResD3D12 = nullptr;
        }
    }
    const DXGI_FORMAT activeWaveBWorldHdrFmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
    waterTargetsReadyThisFrame =
        hdrWorldColor &&
        !zeroGlStartupOrDisconnected &&
        st.directPresentWorldStarted &&
        st.directPresentWorldHdrD3D12 != nullptr &&
        st.directPresentDepthD3D12 != nullptr &&
        ensureDirectNativeWave2BWaterTargetsLocked(st, renderW, renderH, activeWaveBWorldHdrFmt);
    nextGenState().wave2bWaterDepthSrvBoundLastFrame.store(
        waterTargetsReadyThisFrame ? 1u : 0u, std::memory_order_relaxed);

    planarMirrorTargetsReadyThisFrame =
        pktPlanarMirrorActive &&
        hdrWorldColor &&
        !zeroGlStartupOrDisconnected &&
        st.directPresentWorldStarted &&
        ensureDirectNativePlanarMirrorTargetsLocked(
            st, renderW, renderH, activeWaveBWorldHdrFmt, nativeMainReverseZTrialEnabled());

    std::array<std::array<float, 4>, 4> computedMultiProbeMipAndFlags{};
    activeMultiProbeCubeCount = 0u;
    {
        // R86: 16-Probe TextureCubeArray (8218u radiance / 8222u irradiance) + Metadata StructuredBuffer (8219u).
        auto& ngMp = nextGenState();
        const float defaultProbeAmb = std::isfinite(pktEepAmbientColor[3])
            ? std::max(0.0f, pktEepAmbientColor[3])
            : 0.0f;
        const auto& slotMultiPubs = sMultiProbeFrames[slot % 3u];

        struct ResolvedProbeSlot
        {
            ID3D12Resource* radRes = nullptr;
            U64 radGen = 0u;
            U32 radMips = 1u;
            ID3D12Resource* irrRes = nullptr;
            U64 irrGen = 0u;
            U32 irrMips = 1u;
        };
        std::array<ResolvedProbeSlot, kDirectNativeMaxLocalProbeCubes> resolved{};
        U32 targetRadDim = (ngMp.multiProbeRadArrayDim > 0u) ? ngMp.multiProbeRadArrayDim : 128u;
        U32 targetRadMips = (ngMp.multiProbeRadArrayMips > 0u) ? ngMp.multiProbeRadArrayMips : 8u;
        DXGI_FORMAT targetRadFmt = (ngMp.multiProbeRadArrayFmt != DXGI_FORMAT_UNKNOWN)
            ? ngMp.multiProbeRadArrayFmt
            : DXGI_FORMAT_R11G11B10_FLOAT;
        U32 targetIrrDim = (ngMp.multiProbeIrrArrayDim > 0u) ? ngMp.multiProbeIrrArrayDim : 32u;
        U32 targetIrrMips = (ngMp.multiProbeIrrArrayMips > 0u) ? ngMp.multiProbeIrrArrayMips : 1u;
        DXGI_FORMAT targetIrrFmt = (ngMp.multiProbeIrrArrayFmt != DXGI_FORMAT_UNKNOWN)
            ? ngMp.multiProbeIrrArrayFmt
            : DXGI_FORMAT_R11G11B10_FLOAT;
        bool pickedRadSpec = false;
        bool pickedIrrSpec = false;

        for (U32 pi = 0u; pi < kDirectNativeMaxLocalProbeCubes; ++pi)
        {
            // R79 (A7): Match each local probe slot strictly by probeKey so moving between rooms
            // never binds a previous/neighboring room's cubemap under the new room's bounds.
            const U64 expectedProbeKey = (pi < pktLocalProbeCount) ? pktLocalProbeKeys[pi] : 0u;
            const CutoverLocalProbePublication* pub = nullptr;
            bool allowExternalFallback = true;
            if (expectedProbeKey != 0u)
            {
                allowExternalFallback = false;
                auto matchesKey = [expectedProbeKey](const CutoverLocalProbePublication* cand) noexcept -> bool {
                    return cand != nullptr &&
                           (cand->probeKey == expectedProbeKey) &&
                           (cand->radiance.valid() || cand->irradiance.valid());
                };
                if (matchesKey(slotMultiPubs[pi].get()))
                {
                    pub = slotMultiPubs[pi].get();
                }
                else
                {
                    for (U32 oi = 0u; oi < kDirectNativeMaxLocalProbeCubes; ++oi)
                    {
                        if (matchesKey(slotMultiPubs[oi].get()))
                        {
                            pub = slotMultiPubs[oi].get();
                            break;
                        }
                    }
                    if (!pub && matchesKey(frameProbe.get()))
                    {
                        pub = frameProbe.get();
                    }
                }
            }
            else
            {
                pub = slotMultiPubs[pi].get();
                if (!pub && pi == 0u && frameProbe)
                {
                    pub = frameProbe.get();
                }
            }

            ID3D12Resource* curRadRes = (pub && pub->radiance.valid())
                ? pub->radiance.resource()
                : ((allowExternalFallback && pi < st.externalLocalProbeRadianceCubes.size())
                      ? st.externalLocalProbeRadianceCubes[pi]
                      : nullptr);
            const U64 curRadGen = (pub && pub->radiance.valid())
                ? pub->radiance.info().generation
                : (curRadRes ? 1u : 0u);
            U32 curRadMips = 1u;
            if (curRadRes)
            {
                const D3D12_RESOURCE_DESC rd = curRadRes->GetDesc();
                if (pub && pub->radiance.valid())
                {
                    curRadMips = std::max<U32>(1u, std::min<U32>(rd.MipLevels, pub->radiance.srv().TextureCube.MipLevels));
                }
                else
                {
                    curRadMips = std::max<U32>(1u, std::min<U32>(rd.MipLevels, st.externalLocalProbeRadianceMips[pi]));
                }
                if (!pickedRadSpec && rd.Width > 0u && rd.Height == rd.Width && rd.DepthOrArraySize >= 6u)
                {
                    targetRadDim = static_cast<U32>(rd.Width);
                    targetRadMips = std::max<U32>(1u, rd.MipLevels);
                    targetRadFmt = (rd.Format != DXGI_FORMAT_UNKNOWN) ? rd.Format : DXGI_FORMAT_R11G11B10_FLOAT;
                    pickedRadSpec = true;
                }
            }

            ID3D12Resource* curIrrRes = (pub && pub->irradiance.valid())
                ? pub->irradiance.resource()
                : ((allowExternalFallback && pi < st.externalLocalProbeIrradianceCubes.size())
                      ? st.externalLocalProbeIrradianceCubes[pi]
                      : nullptr);
            const U64 curIrrGen = (pub && pub->irradiance.valid())
                ? pub->irradiance.info().generation
                : (curIrrRes ? 1u : 0u);
            U32 curIrrMips = 1u;
            if (curIrrRes)
            {
                const D3D12_RESOURCE_DESC id = curIrrRes->GetDesc();
                curIrrMips = std::max<U32>(1u, id.MipLevels);
                if (!pickedIrrSpec && id.Width > 0u && id.Height == id.Width && id.DepthOrArraySize >= 6u)
                {
                    targetIrrDim = static_cast<U32>(id.Width);
                    targetIrrMips = std::max<U32>(1u, id.MipLevels);
                    targetIrrFmt = (id.Format != DXGI_FORMAT_UNKNOWN) ? id.Format : DXGI_FORMAT_R11G11B10_FLOAT;
                    pickedIrrSpec = true;
                }
            }
            resolved[pi] = {curRadRes, curRadGen, curRadMips, curIrrRes, curIrrGen, curIrrMips};
        }

        const bool arraysReady =
            (cmdList != nullptr) &&
            ensureDirectNativeMultiProbeCubeArraysLocked(
                st, targetRadDim, targetRadMips, targetRadFmt, targetIrrDim, targetIrrMips, targetIrrFmt);

        std::array<FiredodoGpuLocalProbeMeta, kDirectNativeMaxLocalProbeCubes> gpuProbeMeta{};
        if (arraysReady && ngMp.multiProbeRadCubeArrayD3D12 && ngMp.multiProbeIrrCubeArrayD3D12 &&
            ngMp.multiProbeMetaUpload[slot] && ngMp.multiProbeMetaMapped[slot])
        {
            struct SliceCopyJob
            {
                U32 slotIdx = 0u;
                ID3D12Resource* srcRes = nullptr;
                U32 srcMips = 1u;
                U32 copyMips = 1u;
            };
            std::array<SliceCopyJob, kDirectNativeMaxLocalProbeCubes> radJobs{};
            U32 radJobCount = 0u;
            std::array<SliceCopyJob, kDirectNativeMaxLocalProbeCubes> irrJobs{};
            U32 irrJobCount = 0u;

            for (U32 pi = 0u; pi < kDirectNativeMaxLocalProbeCubes; ++pi)
            {
                const auto& r = resolved[pi];
                bool radValid = false;
                U32 radEffMips = 1u;
                if (r.radRes)
                {
                    const D3D12_RESOURCE_DESC rd = r.radRes->GetDesc();
                    if (rd.Width == ngMp.multiProbeRadArrayDim &&
                        rd.Height == ngMp.multiProbeRadArrayDim &&
                        rd.Format == ngMp.multiProbeRadArrayFmt &&
                        rd.DepthOrArraySize >= 6u)
                    {
                        radValid = true;
                        const U32 srcRadMips = std::max<U32>(1u, rd.MipLevels);
                        radEffMips = std::min<U32>({r.radMips, srcRadMips, ngMp.multiProbeRadArrayMips});
                        if (r.radRes != masterSrvCacheState().lastBoundMultiProbeRadRes[pi] ||
                            r.radGen != masterSrvCacheState().lastBoundMultiProbeRadGen[pi])
                        {
                            radJobs[radJobCount++] = {pi, r.radRes, srcRadMips, radEffMips};
                            masterSrvCacheState().lastBoundMultiProbeRadRes[pi] = r.radRes;
                            masterSrvCacheState().lastBoundMultiProbeRadGen[pi] = r.radGen;
                        }
                    }
                }
                else
                {
                    masterSrvCacheState().lastBoundMultiProbeRadRes[pi] = nullptr;
                    masterSrvCacheState().lastBoundMultiProbeRadGen[pi] = 0u;
                }

                bool irrValid = false;
                if (r.irrRes)
                {
                    const D3D12_RESOURCE_DESC id = r.irrRes->GetDesc();
                    if (id.Width == ngMp.multiProbeIrrArrayDim &&
                        id.Height == ngMp.multiProbeIrrArrayDim &&
                        id.Format == ngMp.multiProbeIrrArrayFmt &&
                        id.DepthOrArraySize >= 6u)
                    {
                        irrValid = true;
                        const U32 srcIrrMips = std::max<U32>(1u, id.MipLevels);
                        const U32 irrCopyMips = std::min<U32>({r.irrMips, srcIrrMips, ngMp.multiProbeIrrArrayMips});
                        if (r.irrRes != masterSrvCacheState().lastBoundMultiProbeIrrRes[pi] ||
                            r.irrGen != masterSrvCacheState().lastBoundMultiProbeIrrGen[pi])
                        {
                            irrJobs[irrJobCount++] = {pi, r.irrRes, srcIrrMips, irrCopyMips};
                            masterSrvCacheState().lastBoundMultiProbeIrrRes[pi] = r.irrRes;
                            masterSrvCacheState().lastBoundMultiProbeIrrGen[pi] = r.irrGen;
                        }
                    }
                }
                else
                {
                    masterSrvCacheState().lastBoundMultiProbeIrrRes[pi] = nullptr;
                    masterSrvCacheState().lastBoundMultiProbeIrrGen[pi] = 0u;
                }

                const bool hasBoundCube = (radValid || irrValid);
                const float probeAmb = (hasBoundCube && pi < pktLocalProbeCount &&
                                        std::isfinite(pktLocalProbeExtentsAndAmbiance[pi][3]))
                    ? std::fmod(std::max(0.0f, pktLocalProbeExtentsAndAmbiance[pi][3]), 50.0f)
                    : (hasBoundCube ? defaultProbeAmb : 0.0f);
                const std::array<float, 4> mipFlags = {
                    radValid ? static_cast<float>(radEffMips - 1u) : 0.0f,
                    irrValid ? 1.0f : 0.0f,
                    radValid ? 1.0f : 0.0f,
                    probeAmb};
                if (pi < 4u)
                {
                    computedMultiProbeMipAndFlags[pi] = mipFlags;
                }
                auto& dstMeta = gpuProbeMeta[pi];
                if (pi < pktLocalProbeCount)
                {
                    std::memcpy(dstMeta.posAndRadius, pktLocalProbePosAndRadius[pi].data(), sizeof(dstMeta.posAndRadius));
                    std::memcpy(dstMeta.extentsAndAmbiance, pktLocalProbeExtentsAndAmbiance[pi].data(), sizeof(dstMeta.extentsAndAmbiance));
                    std::memcpy(dstMeta.invQuat, pktLocalProbeInvQuat[pi].data(), sizeof(dstMeta.invQuat));
                }
                std::memcpy(dstMeta.mipAndFlags, mipFlags.data(), sizeof(dstMeta.mipAndFlags));
                if (hasBoundCube)
                {
                    activeMultiProbeCubeCount = pi + 1u;
                }
            }

            if (radJobCount > 0u || irrJobCount > 0u)
            {
                std::array<D3D12_RESOURCE_BARRIER, 34u> preBars{};
                UINT preBarCount = 0u;
                auto pushUniqueBar = [&](ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept {
                    for (UINT bi = 0u; bi < preBarCount; ++bi)
                    {
                        if (preBars[bi].Transition.pResource == res) return;
                    }
                    if (preBarCount < preBars.size())
                    {
                        auto& b = preBars[preBarCount++];
                        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        b.Transition = {res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
                    }
                };
                if (radJobCount > 0u)
                {
                    pushUniqueBar(
                        ngMp.multiProbeRadCubeArrayD3D12,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_COPY_DEST);
                    for (U32 ji = 0u; ji < radJobCount; ++ji)
                    {
                        pushUniqueBar(
                            radJobs[ji].srcRes,
                            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COPY_SOURCE);
                    }
                }
                if (irrJobCount > 0u)
                {
                    pushUniqueBar(
                        ngMp.multiProbeIrrCubeArrayD3D12,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_COPY_DEST);
                    for (U32 ji = 0u; ji < irrJobCount; ++ji)
                    {
                        pushUniqueBar(
                            irrJobs[ji].srcRes,
                            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_COPY_SOURCE);
                    }
                }
                cmdList->ResourceBarrier(preBarCount, preBars.data());
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += preBarCount;

                for (U32 ji = 0u; ji < radJobCount; ++ji)
                {
                    const auto& job = radJobs[ji];
                    for (U32 face = 0u; face < 6u; ++face)
                    {
                        for (U32 m = 0u; m < job.copyMips; ++m)
                        {
                            D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                            srcLoc.pResource = job.srcRes;
                            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                            srcLoc.SubresourceIndex = face * job.srcMips + m;

                            D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                            dstLoc.pResource = ngMp.multiProbeRadCubeArrayD3D12;
                            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                            dstLoc.SubresourceIndex = (job.slotIdx * 6u + face) * ngMp.multiProbeRadArrayMips + m;
                            cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
                        }
                    }
                }
                for (U32 ji = 0u; ji < irrJobCount; ++ji)
                {
                    const auto& job = irrJobs[ji];
                    for (U32 face = 0u; face < 6u; ++face)
                    {
                        for (U32 m = 0u; m < job.copyMips; ++m)
                        {
                            D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                            srcLoc.pResource = job.srcRes;
                            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                            srcLoc.SubresourceIndex = face * job.srcMips + m;

                            D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                            dstLoc.pResource = ngMp.multiProbeIrrCubeArrayD3D12;
                            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                            dstLoc.SubresourceIndex = (job.slotIdx * 6u + face) * ngMp.multiProbeIrrArrayMips + m;
                            cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
                        }
                    }
                }

                for (UINT bi = 0u; bi < preBarCount; ++bi)
                {
                    std::swap(preBars[bi].Transition.StateBefore, preBars[bi].Transition.StateAfter);
                }
                cmdList->ResourceBarrier(preBarCount, preBars.data());
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += preBarCount;
            }

            std::memcpy(ngMp.multiProbeMetaMapped[slot], gpuProbeMeta.data(), sizeof(gpuProbeMeta));
            if (ngMp.lastBoundMultiProbeMetaRes != ngMp.multiProbeMetaUpload[slot] ||
                ngMp.lastBoundMultiProbeMetaHeap != st.directPresentSrvMasterHeap)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC metaSrv = {};
                metaSrv.Format = DXGI_FORMAT_UNKNOWN;
                metaSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                metaSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                metaSrv.Buffer.FirstElement = 0u;
                metaSrv.Buffer.NumElements = kDirectNativeMaxLocalProbeCubes;
                metaSrv.Buffer.StructureByteStride = sizeof(FiredodoGpuLocalProbeMeta);
                D3D12_CPU_DESCRIPTOR_HANDLE hMeta =
                    st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                hMeta.ptr += static_cast<SIZE_T>(kDirectNativeMultiProbeMetaSrvSlot) *
                    static_cast<SIZE_T>(st.directPresentSrvDescriptorSize);
                st.directPresentDevice->CreateShaderResourceView(ngMp.multiProbeMetaUpload[slot], &metaSrv, hMeta);
                markMasterSrvDescriptorDirtyLocked(kDirectNativeMultiProbeMetaSrvSlot);
                ngMp.lastBoundMultiProbeMetaRes = ngMp.multiProbeMetaUpload[slot];
                ngMp.lastBoundMultiProbeMetaHeap = st.directPresentSrvMasterHeap;
            }
        }
        masterSrvCacheState().hasInitializedNullMultiProbeSrvs = true;
        ngMp.wave2bMultiProbeCountLastFrame.store(
            activeMultiProbeCubeCount, std::memory_order_relaxed);
    }
    const ProbeFade::Picture shownProbe = showProbeSoftlyLocked(st, cmdList, slot, frameProbe, perf);

    clampedPunctualLightCount =
        static_cast<U32>(std::min<std::size_t>(pktPunctualLights.size(), kFiredodoMaxPunctualLights));
    const U32 clampedTerrainRegionCount =
        static_cast<U32>(std::min<std::size_t>(pktTerrainRegions.size(), kFiredodoMaxTerrainRegions));
    const bool effectiveBloomWant =
        !pktNoPost &&
        !pktDisplayPolicy.noPost &&
        ((pktDisplayPolicy.bloomEnabled && pktDisplayPolicy.bloomIntensity > 1e-4f) ||
         (pktBloomEnabled && pktBloomIntensity > 1e-4f));
    const bool wantGtaoThisFrame =
        !zeroGlStartupOrDisconnected &&
        st.directPresentWorldStarted &&
        !pktNoPost &&
        !pktDisplayPolicy.noPost &&
        pktGtaoEnabled &&
        pktSsaoEffect > 1e-4f &&
        st.directPresentDepthD3D12 != nullptr;
    gtaoTargetsReadyThisFrame =
        wantGtaoThisFrame && ensureDirectNativeWaveCGtaoTargetsLocked(st, renderW, renderH);
    {
        auto& ngWaveCInit = nextGenState();
        ngWaveCInit.wave3cGtaoActiveLastFrame.store(0u, std::memory_order_relaxed);
        ngWaveCInit.wave3cGtaoEffectLastFrame.store(
            gtaoTargetsReadyThisFrame ? std::clamp(pktSsaoEffect, 0.0f, 1.0f) : 0.0f,
            std::memory_order_relaxed);
        ngWaveCInit.wave3cDebugAlphaDrawsLastFrame.store(0u, std::memory_order_relaxed);
        ngWaveCInit.wave3cUiDepthResolvedLastFrame.store(0u, std::memory_order_relaxed);
        ngWaveCInit.wave3cUiDepthClearedBeforeHudLastFrame.store(0u, std::memory_order_relaxed);
        ngWaveCInit.wave3cRiggedOutlineDrawsLastFrame.store(0u, std::memory_order_relaxed);
        ngWaveCInit.wave3cHudOutlineDrawsLastFrame.store(0u, std::memory_order_relaxed);
    }

    const U64 curWaveBFrameForEvict = activeViewerFrameCount64();
    auto resolveAndTouchWaveBWorldTexSlotUnderLock = [&](U32 rawSlot, U32 fallbackSlot) noexcept -> U32 {
        if (rawSlot == 0u || rawSlot >= kDirectNativeSrvHeapDescriptors) return fallbackSlot;
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(rawSlot);
        if (wi < kDirectNativeWorldTexSlotCount)
        {
            if (st.directPresentWorldTexD3D12[wi] == nullptr ||
                (!st.directPresentWorldTexResourceInSrvState[wi] && !wasWorldTexUploadRecorded(wi)))
            {
                return fallbackSlot;
            }
            if (st.directPresentWorldTexLastUsedFrame[wi] != curWaveBFrameForEvict)
            {
                st.directPresentWorldTexLastUsedFrame[wi] = curWaveBFrameForEvict;
                st.directPresentWorldTexLru[wi] = ++st.directPresentWorldTexLruClock;
            }
            noteWorldTexUploadReferencedForAsyncSync(wi);
            return rawSlot;
        }
        return (rawSlot < kDirectNativeWorldTexBaseSlot && rawSlot != 4u && rawSlot != 5u)
            ? rawSlot
            : fallbackSlot;
    };

    const auto parseWave8EnvTriState = [](const char* envName) noexcept -> int {
        const char* env = std::getenv(envName);
        if (env && env[0] != '\0')
        {
            if (_stricmp(env, "enabled") == 0 ||
                _stricmp(env, "1") == 0 ||
                _stricmp(env, "true") == 0 ||
                _stricmp(env, "on") == 0)
            {
                return 1;
            }
            if (_stricmp(env, "disabled") == 0 ||
                _stricmp(env, "stock") == 0 ||
                _stricmp(env, "0") == 0 ||
                _stricmp(env, "false") == 0 ||
                _stricmp(env, "off") == 0)
            {
                return 0;
            }
        }
        return -1;
    };
    static const int sWaterCausticsEnvOverride = parseWave8EnvTriState("FIREDODO_D3D12_WATER_CAUSTICS_AB");
    const S32 shadowDetailMode = std::clamp(pktSettings.renderShadowDetail, 0, 2);
    csmShadowDetailEnabled =
        (shadowDetailMode >= 1) &&
        (st.directPresentShadowDepthD3D12 != nullptr && st.directPresentShadowPso != nullptr);
    const bool wantScreenShadowThisFrame =
        !zeroGlStartupOrDisconnected &&
        st.directPresentWorldStarted &&
        csmShadowDetailEnabled &&
        st.directPresentDepthD3D12 != nullptr &&
        st.directPresentShadowDepthD3D12 != nullptr;
    screenShadowTargetsReadyThisFrame =
        wantScreenShadowThisFrame && ensureDirectNativeScreenShadowTargetsLocked(st, renderW, renderH);
    screenShadowPassReadyThisFrame = false;
    screenShadowPrevDxrTexThisFrame = nullptr;
    screenShadowCurLinDepthTexThisFrame = nullptr;
    screenShadowPrevLinDepthValidThisFrame = false;
    screenShadowIsCurrentFrameDxrThisFrame = false;
    nextGenState().r85ScreenShadowActiveLastFrame.store(0u, std::memory_order_relaxed);
    nextGenState().r85ScreenShadowDxrFusedLastFrame.store(0u, std::memory_order_relaxed);
    activeProjectorShadowCount = 0u;
    if (!zeroGlStartupOrDisconnected &&
        shadowDetailMode >= 2 &&
        pktProjectorShadowCount > 0u &&
        st.directPresentShadowPso != nullptr &&
        ensureProjectorShadowTargetsLocked(st.directPresentDevice, st, nextGenState()))
    {
        activeProjectorShadowCount = std::min<U32>(
            pktProjectorShadowCount, kDirectNativeProjectorShadowSlotCount);
    }
    const float clampedCausticsIntensity = std::clamp(pktSettings.renderWaterCausticsIntensity, 0.0f, 2.5f);
    const bool waterCausticsActive =
        (sWaterCausticsEnvOverride == 0) ? false : pktSettings.renderWaterCaustics;
    static const int sWaterSunGlintEnvOverride = parseWave8EnvTriState("FIREDODO_D3D12_WATER_SUN_GLINT_AB");
    const bool waterSunGlintActive = (sWaterSunGlintEnvOverride >= 0)
        ? (sWaterSunGlintEnvOverride != 0)
        : pktSettings.renderWaterSunGlint;
    const float clampedSunGlintIntensity = std::clamp(pktSettings.renderWaterSunGlintIntensity, 0.0f, 2.5f);
    const float clampedMoonGlintIntensity = std::clamp(pktSettings.renderWaterMoonGlintIntensity, 0.0f, 2.5f);
    static const int sClusteredLightsEnvOverride = parseWave8EnvTriState("FIREDODO_D3D12_CLUSTERED_LIGHTS_AB");
    static const int sSpecularAaEnvOverride = parseWave8EnvTriState("FIREDODO_D3D12_SPECULAR_AA_AB");
    const bool clusteredLightsAbEnabled = (sClusteredLightsEnvOverride >= 0)
        ? (sClusteredLightsEnvOverride != 0)
        : pktSettings.renderClusteredForwardLights;
    const bool specularAaAbEnabled = (sSpecularAaEnvOverride >= 0)
        ? (sSpecularAaEnvOverride != 0)
        : pktSettings.renderSpecularAa;
    reverseMainDepthPrepass = nativeMainReverseZTrialEnabled();
    frameCamNearZ = 0.1f;
    frameCamFarZ = 1024.0f;
    {
        const float zs = pktProjMatrix[10];
        const float zo = pktProjMatrix[11];
        if (std::isfinite(zs) && std::isfinite(zo) && std::fabs(zo) > 1e-6f)
        {
            if (reverseMainDepthPrepass)
            {
                const float denomNear = 1.0f + zs;
                if (std::fabs(denomNear) > 1e-6f) frameCamNearZ = std::fabs(zo / denomNear);
                if (std::fabs(zs) > 1e-8f) frameCamFarZ = std::fabs(zo / zs);
            }
            else
            {
                if (std::fabs(zs) > 1e-6f) frameCamNearZ = std::fabs(zo / zs);
                const float denomFar = 1.0f + zs;
                if (std::fabs(denomFar) > 1e-8f) frameCamFarZ = std::fabs(zo / denomFar);
            }
        }
        frameCamNearZ = std::clamp(frameCamNearZ, 0.01f, 64.0f);
        frameCamFarZ = std::max(frameCamFarZ, frameCamNearZ + 1.0f);
    }
    nextGenState().wave3cSpecularAaActiveLastFrame.store(
        specularAaAbEnabled ? 1u : 0u, std::memory_order_relaxed);
    perf.specularAaActive = specularAaAbEnabled;

    if (ensureDirectNativeUploadBuffer(
            st.directPresentDevice,
            sizeof(D3D12NativeFrameConstantsCPU),
            st.directPresentFrameCbvUpload[slot],
            st.directPresentFrameCbvUploadCapBytes[slot],
            &st.directPresentFrameCbvMapped[slot]))
    {
        D3D12NativeFrameConstantsCPU frameCb{};
        frameCb.shadowViewProj = activeShadowViewProj;
        frameCb.csmSplits = st.csmSplits;
        frameCb.shadowParams = {
            csmShadowDetailEnabled ? 1.0f : 0.0f,
            1.0f / static_cast<float>(activeShadowDim),
            // R79 (B4): True physical direct-sun shadow visibility [0..1] (no 22-38% sun leak in umbra;
            // indirect lighting comes from EEP ambient, IBL, reflection probes, and SSGI).
            1.0f,
            static_cast<float>(activeProjectorShadowCount)};
        const U32 activeProbes = std::min<U32>(pktLocalProbeCount, 8u);
        float minProbeCamDistSq = 0.0f;
        float maxProbeCamDistSq = 0.0f;
        if (activeProbes > 0u)
        {
            float minProbeDist = 1e9f;
            float maxProbeDist = 0.0f;
            for (U32 pi = 0u; pi < activeProbes; ++pi)
            {
                frameCb.localProbePosAndRadius[pi] = pktLocalProbePosAndRadius[pi];
                frameCb.localProbeExtentsAndAmbiance[pi] = pktLocalProbeExtentsAndAmbiance[pi];
                frameCb.localProbeInvQuat[pi] = pktLocalProbeInvQuat[pi];
                const float px = pktLocalProbePosAndRadius[pi][0];
                const float py = pktLocalProbePosAndRadius[pi][1];
                const float pz = pktLocalProbePosAndRadius[pi][2];
                const float pRad = std::max(pktLocalProbePosAndRadius[pi][3], 0.25f);
                const float ex = std::max(pktLocalProbeExtentsAndAmbiance[pi][0], 0.25f);
                const float ey = std::max(pktLocalProbeExtentsAndAmbiance[pi][1], 0.25f);
                const float ez = std::max(pktLocalProbeExtentsAndAmbiance[pi][2], 0.25f);
                const bool isBox = (pktLocalProbeExtentsAndAmbiance[pi][3] >= 50.0f);
                const float rInf = isBox
                    ? (1.25f * std::sqrt(ex * ex + ey * ey + ez * ez) + 0.25f)
                    : (1.25f * pRad + 0.25f);
                const float dCenter = std::sqrt(px * px + py * py + pz * pz);
                minProbeDist = std::min(minProbeDist, std::max(0.0f, dCenter - rInf));
                maxProbeDist = std::max(maxProbeDist, dCenter + rInf);
            }
            minProbeCamDistSq = minProbeDist * minProbeDist;
            maxProbeCamDistSq = maxProbeDist * maxProbeDist;
        }
        frameCb.localProbeCountAndParams = {
            static_cast<float>(activeProbes),
            minProbeCamDistSq,
            maxProbeCamDistSq,
            pktWaterHeight};
        frameCb.eepSunColorAndIntensity = pktEepSunColor;
        frameCb.eepAmbientColorAndProbeAmb = pktEepAmbientColor;
        frameCb.eepSkyZenithAndMoon = pktEepZenithMoon;
        frameCb.eepSkyHorizonAndHaze = pktEepHorizonHaze;
        frameCb.eepCloudColorAndDensity = pktEepCloudColor;
        frameCb.eepWaterFogColorAndDensity = pktEepWaterFogColor;
        const auto& pbrLight = pktPbrSkyLighting;
        if (auto* profile = firedodo_display_environment::current;
            profile && !frameCubeSnapshotFlag && profile->viewerFrame == pktPbrSkyLightingFrame && pktPbrSkyLightingReady)
        {
            ++profile->constantPacks;
        }
        frameCb.pbrSelectedLightAndClassicMode = {
            pbrLight.sunlight[0],
            pbrLight.sunlight[1],
            pbrLight.sunlight[2],
            pktPbrSkyLightingReady ? pbrLight.classicMode : -1.0f};
        frameCb.pbrAmbientAndCloudShadow = {
            pbrLight.ambient[0], pbrLight.ambient[1], pbrLight.ambient[2], pbrLight.cloudShadow};
        frameCb.pbrBlueDensityAndHazeDensity = {
            pbrLight.blueDensity[0], pbrLight.blueDensity[1], pbrLight.blueDensity[2], pbrLight.hazeDensity};
        frameCb.pbrScalesAndDensity = {
            pbrLight.skySunlightScale, pbrLight.skyAmbientScale, pbrLight.densityMultiplier, pbrLight.maxY};
        frameCb.pbrSelectedWorldLightAndLightnormY = {
            pbrLight.lightDirection[0], pbrLight.lightDirection[1], pbrLight.lightDirection[2], pbrLight.lightNorm[1]};
        const firedodo_weather::WeatherDaylight& daylight = *pktWeatherDaylight;
        frameCb.weatherDaylight = {
            daylight.onWhite[0], daylight.onWhite[1], daylight.onWhite[2], daylight.closed};
        frameCb.weatherDaylightShares = {
            daylight.fromSky,
            daylight.disc,
            firedodo_weather::linearSunLeft(daylight, pbrLight.classicMode > 0.5f),
            daylight.ground};
        const float waterShare = firedodo_weather::waterColourShare(daylight);
        for (std::size_t c = 0u; c < 3u && waterShare < 1.0f; ++c)
        {
            using namespace firedodo_weather::daylight_detail;
            frameCb.eepWaterFogColorAndDensity[c] = toSrgb(toLinear(pktEepWaterFogColor[c]) * waterShare);
        }
        const bool hasValidRadProbe = shownProbe.radiance.resource != nullptr;
        const bool hasValidIrrProbe = shownProbe.irradiance.resource != nullptr;
        const bool primaryIsAutoProbe = hasValidRadProbe && ((shownProbe.key >> 63u) != 0u);
        if (frameProbe)
        {
            frameCb.reflectionProbePosRadius = {
                shownProbe.origin[0] - pktCamOrigin[0],
                shownProbe.origin[1] - pktCamOrigin[1],
                shownProbe.origin[2] - pktCamOrigin[2],
                shownProbe.radius};
        }
        frameCb.reflectionProbeParams = {
            hasValidRadProbe ? static_cast<float>(shownProbe.radiance.srv.TextureCube.MipLevels - 1u) : 0.0f,
            hasValidIrrProbe ? 1.0f : 0.0f,
            hasValidRadProbe ? (primaryIsAutoProbe ? 2.0f : 1.0f) : 0.0f,
            std::isfinite(pktEepAmbientColor[3]) ? std::max(0.0f, pktEepAmbientColor[3]) : 0.0f};

        // Wave B (Etapp 3) frame constant block fields (offsets 640..1296):
        frameCb.csmViewProj = st.csmViewProj;
        frameCb.mainViewProj = pktViewProjMatrix;
        frameCb.mainInvViewProj = pktInvViewProjMatrix;
        frameCb.planarMirrorViewProj = pktPlanarMirrorVp;
        {
            const float mnx = std::isfinite(pktPlanarMirrorPlane[0]) ? pktPlanarMirrorPlane[0] : 0.0f;
            const float mny = std::isfinite(pktPlanarMirrorPlane[1]) ? pktPlanarMirrorPlane[1] : 0.0f;
            const float mnz = std::isfinite(pktPlanarMirrorPlane[2]) ? pktPlanarMirrorPlane[2] : 1.0f;
            const float mdWorld = std::isfinite(pktPlanarMirrorPlane[3]) ? pktPlanarMirrorPlane[3] : 0.0f;
            const float camOx = std::isfinite(pktCamOrigin[0]) ? pktCamOrigin[0] : 0.0f;
            const float camOy = std::isfinite(pktCamOrigin[1]) ? pktCamOrigin[1] : 0.0f;
            const float camOz = std::isfinite(pktCamOrigin[2]) ? pktCamOrigin[2] : 0.0f;
            // dot(N, P_world) + dWorld == dot(N, P_camRel + CamOrigin) + dWorld == dot(N, P_camRel) + dCamRel
            const float mdCamRel = mdWorld + mnx * camOx + mny * camOy + mnz * camOz;
            frameCb.planarMirrorPlaneAndActive = {mnx, mny, mnz, mdCamRel};
        }
        frameCb.planarMirrorParams = {
            planarMirrorTargetsReadyThisFrame ? 1.0f : 0.0f,
            static_cast<float>(kDirectNativePlanarMirrorSrvSlot),
            std::isfinite(pktPlanarMirrorIntensity) ? std::clamp(pktPlanarMirrorIntensity, 0.0f, 4.0f) : 1.0f,
            pktCamInsideWaterExcl ? 1.0f : 0.0f};

        U32 safeCloudSlot = 0u;
        U32 safeSunSlot = 0u;
        U32 safeMoonSlot = 0u;
        if (pktCloudNoiseSlot != 0u || pktSunSlot != 0u || pktMoonSlot != 0u)
        {
            WorldTexRegistryLockGuard regLock(st);
            safeCloudSlot = resolveAndTouchWaveBWorldTexSlotUnderLock(pktCloudNoiseSlot, 0u);
            safeSunSlot = resolveAndTouchWaveBWorldTexSlotUnderLock(pktSunSlot, 0u);
            safeMoonSlot = resolveAndTouchWaveBWorldTexSlotUnderLock(pktMoonSlot, 0u);
        }

        const U32 clampedRegionWaterCount = std::min<U32>(
            static_cast<U32>(pktRegionWaterEntries.size()),
            kFiredodoMaxWaterRegions);
        U32 activeWaterRegionCount = 0u;
        U32 waterDiscontinuityCount = 0u;
        float primaryRegionWaterZ = pktWaterHeight;
        bool hasPrimaryRegionWaterZ = false;
        for (U32 rwi = 0u; rwi < clampedRegionWaterCount; ++rwi)
        {
            const auto& rwe = pktRegionWaterEntries[rwi];
            if (rwe.waterLevelAndFlags[2] > 0.5f)
            {
                ++activeWaterRegionCount;
                const float h = rwe.waterLevelAndFlags[0];
                if (!hasPrimaryRegionWaterZ)
                {
                    primaryRegionWaterZ = h;
                    hasPrimaryRegionWaterZ = true;
                }
                else if (std::fabs(h - primaryRegionWaterZ) > 0.01f)
                {
                    ++waterDiscontinuityCount;
                }
            }
        }
        st.lastActiveWaterRegions = activeWaterRegionCount;
        sFas19Telemetry.activeWaterRegionsLastFrame.store(
            activeWaterRegionCount, std::memory_order_relaxed);
        sFas19Telemetry.waterRegionDiscontinuitiesResolvedLastFrame.store(
            waterDiscontinuityCount, std::memory_order_relaxed);

        const bool anySceneWaterExclFlag =
            !pktWaterExclDraws.empty() && nextGenState().waterExclusionPso != nullptr;
        U32 waveBFlags = csmShadowDetailEnabled ? kWaveBFlagCsmArray4Active : 0u;
        if (activeProjectorShadowCount > 0u)
        {
            waveBFlags |= kWaveCFlagProjectorShadowsActive;
        }
        if (waterCausticsActive)
        {
            waveBFlags |= kWaveCFlagWaterCausticsActive;
        }
        // Unset (default) or enabled/native-refraction lets RenderWaterPBRFresnel drive Schlick Fresnel live;
        // stock/disabled/0/false/off forces stock Fresnel off for A/B comparison; force-fallback tests fallback path.
        enum class WaterFresnelAB { LiveSetting, ForceStock, ForceFallback };
        static const auto waterFresnelAB = []() {
            const char* mode = std::getenv("FIREDODO_D3D12_WATER_FRESNEL_AB");
            if (!mode || mode[0] == '\0')
                return WaterFresnelAB::LiveSetting;
            if (_stricmp(mode, "force-fallback") == 0)
                return WaterFresnelAB::ForceFallback;
            if (_stricmp(mode, "stock") == 0 ||
                _stricmp(mode, "disabled") == 0 ||
                _stricmp(mode, "0") == 0 ||
                _stricmp(mode, "false") == 0 ||
                _stricmp(mode, "off") == 0)
                return WaterFresnelAB::ForceStock;
            return WaterFresnelAB::LiveSetting;
        }();
        if (activeWaterRegionCount > 0u)
        {
            waveBFlags |= kFas19FlagRegionWaterTableActive;
        }
        if (waterTargetsReadyThisFrame)
        {
            if (waterFresnelAB != WaterFresnelAB::ForceFallback)
                waveBFlags |= kWaveBFlagWaterRefractionSsrActive;
            if (anySceneWaterExclFlag)
            {
                waveBFlags |= kWaveBFlagWaterExclusionActive;
            }
        }
        if (pktCamInsideWaterExcl)
        {
            waveBFlags |= kWaveBFlagCameraInWaterExclusion;
        }
        if (planarMirrorTargetsReadyThisFrame)
        {
            waveBFlags |= kWaveBFlagPlanarMirrorActive;
        }
        if (safeCloudSlot != 0u || safeSunSlot != 0u || safeMoonSlot != 0u)
        {
            waveBFlags |= kWaveBFlagEepSkyTexturesActive;
        }
        if (gtaoTargetsReadyThisFrame)
        {
            waveBFlags |= kWaveCFlagGtaoActive;
        }
        if (screenShadowTargetsReadyThisFrame)
        {
            waveBFlags |= kWaveDFlagScreenShadowMaskActive;
        }
        {
            auto& ngVfCheck = nextGenState();
            const auto weatherFogSnap = firedodo_weather::readGlobalWeatherSnapshot();
            const bool volFogAnyActiveForForward =
                (pktSettings.renderVolumetricFog && pktSettings.renderVolumetricFogDensity > 1e-3f) ||
                weatherFogSnap.hasAnyVolFogFeature();
            // Unified CSVolumetricFogComposite fogs opaque, PBR alpha, shoreline, and water-plane rays in one pass
            // so semi-transparent PBR alpha overlays over opaque PBR geometry never punch unfogged through fog
            // and water never gets double-fogged. Keep kWaveDFlagVolFogFroxelActive only if composite PSO is absent.
            const bool useForwardWaterFroxelFallback = (ngVfCheck.volFogCompositePso == nullptr);
            if (hdrWorldColor && !zeroGlStartupOrDisconnected && !frameCubeSnapshotFlag &&
                volFogAnyActiveForForward &&
                useForwardWaterFroxelFallback &&
                ngVfCheck.volFogFroxelIntegratedD3D12 != nullptr &&
                ngVfCheck.volFogFroxelIntegratedValid &&
                !worldTeleportedThisFrame)
            {
                waveBFlags |= kWaveDFlagVolFogFroxelActive;
            }
            // Wildfire R154 (PT Steg 2 — ReSTIR DI): Suppress unshadowed raster punctual lights on
            // opaque/masked primary surfaces ONLY when DXR is confirmed active on the GPU so there
            // is never a black/unlit frame on startup or VRAM budget fallback.
            ngVfCheck.lastFramePunctualLightCount = clampedPunctualLightCount;
            ngVfCheck.lastFramePunctualLightSlotChangedMask = activePktSlot
                ? activePktSlot->punctualLightSlotChangedMask
                : st.punctualLightSlotChangedMask;
            ngVfCheck.lastFrameCamNearZ = frameCamNearZ;
            ngVfCheck.lastFrameCamFarZ = frameCamFarZ;
            const bool restirEmissiveWantedThisFrame =
                pktSettings.renderDxrEmissiveLights &&
                (pktSettings.renderDxrEmissiveLightStrength > 0.01f) &&
                firedodoQueryDirectNativeDxrEmissiveLightsEnabled();
            const bool restirDiOpaqueActiveThisFrame =
                hdrWorldColor &&
                !zeroGlStartupOrDisconnected &&
                !frameCubeSnapshotFlag &&
                st.directPresentWorldStarted &&
                (st.directPresentDepthD3D12 != nullptr) &&
                (ngVfCheck.directPresentThinGBufferD3D12 != nullptr) &&
                (ngVfCheck.directPresentPrimaryAlbedoD3D12 != nullptr) &&
                (ngVfCheck.directPresentVelocityD3D12 != nullptr) &&
                (ngVfCheck.targetsWidth == renderW) &&
                (ngVfCheck.targetsHeight == renderH) &&
                ((clampedPunctualLightCount > 0u) || restirEmissiveWantedThisFrame) &&
                pktSettings.renderDirectXRaytracing &&
                pktSettings.renderDxrRestirDi &&
                firedodoQueryDirectNativeDxrRestirDiEnabled() &&
                (firedodoGetActiveDxrQualityTier() >= 2u) &&
                !firedodoIsNativeRtxBudgetSuppressed() &&
                firedodoIsDxrRestirDiReadyForFrame(renderW, renderH) &&
                FiredodoRenderBridge::getInstance().isDXREnabled() &&
                FiredodoRenderBridge::getInstance().isDXRActive();
            ngVfCheck.restirDiOpaqueHandledThisFrame = restirDiOpaqueActiveThisFrame;
            if (restirDiOpaqueActiveThisFrame)
            {
                waveBFlags |= kWaveDFlagRestirDiOpaqueActive;
            }
            const bool dxrReflectionsActiveThisFrame =
                hdrWorldColor &&
                !zeroGlStartupOrDisconnected &&
                !frameCubeSnapshotFlag &&
                pktSettings.renderDirectXRaytracing &&
                firedodoQueryDirectNativeDxrReflectionsEnabled() &&
                !firedodoIsNativeRtxBudgetSuppressed() &&
                FiredodoRenderBridge::getInstance().isDXREnabled() &&
                FiredodoRenderBridge::getInstance().isDXRActive();
            if (dxrReflectionsActiveThisFrame)
            {
                waveBFlags |= kWaveDFlagDxrReflectionsActive;
            }
        }
        if (!pktSettings.renderSpecularOcclusion)
        {
            waveBFlags |= kWaveCFlagDisableSpecularOcclusion;
        }
        if (pktDebugAlphaActive)
        {
            waveBFlags |= kWaveCFlagDebugAlphaActive;
        }
        const auto& eep = pktEepSkyParams;
        const bool eepReady = pktEepSkyParamsReady;
        const bool camUnderwaterActive = eepReady && (eep.cameraUnderwater != 0u);
        if (waterFresnelAB != WaterFresnelAB::ForceStock && !camUnderwaterActive)
        {
            if (pktSettings.renderWaterPbrFresnel)
                waveBFlags |= kWaveBFlagWaterSchlickFresnel;
        }
        const bool customSunTexActive =
            eepReady ? ((eep.hasCustomSunTex != 0u) && (safeSunSlot != 0u)) : (safeSunSlot != 0u);
        const bool customMoonTexActive =
            eepReady ? ((eep.hasCustomMoonTex != 0u) && (safeMoonSlot != 0u)) : (safeMoonSlot != 0u);
        if (camUnderwaterActive)
        {
            waveBFlags |= kWaveCFlagCameraUnderwater;
        }
        if (customSunTexActive)
        {
            waveBFlags |= kWaveCFlagCustomSunTexActive;
        }
        if (specularAaAbEnabled)
        {
            waveBFlags |= kWaveCFlagSpecularAaActive;
        }
        if (rtxReplaceShadowsActive)
        {
            waveBFlags |= kWaveCFlagRtxReplaceShadowsActive;
        }
        const auto weatherCbSnap = firedodo_weather::readGlobalWeatherSnapshot();
        const bool weatherClearOnly =
            weatherCbSnap.active &&
            (weatherCbSnap.targetPreset == firedodo_weather::WeatherPresetId::Clear) &&
            !weatherCbSnap.coastalFrontActive;
        (void)weatherClearOnly;
        float effectiveCloudShadowStrength = std::clamp(pktSettings.renderCloudShadowStrength, 0.0f, 1.0f);
        // V6 & V8: Respect the user's Cloud Shadows checkbox and strength slider (never force <0.45 up to 0.65
        // or force cloud shadows back on when unchecked), and do not hard-cut cloud shadows during a smooth
        // transition to Clear (let cloudBlendWeight * cloudCoverage fade them out naturally).
        const bool activeWeatherWantsCloudShadows =
            pktSettings.renderCloudShadows &&
            weatherCbSnap.active &&
            weatherCbSnap.cloudBlendWeight > 0.02f && weatherCbSnap.cloudCoverage > 0.10f;
        const bool enhEepWantsCloudShadows =
            weatherCbSnap.enhancedEepActive && weatherCbSnap.enhancedEepStrength > 1e-3f;
        const bool weatherWantsCloudShadows = activeWeatherWantsCloudShadows || enhEepWantsCloudShadows;
        if (enhEepWantsCloudShadows && !pktSettings.renderCloudShadows)
        {
            // V20: Start smoothly from 0 at enhancedEepStrength -> 0 instead of jumping to 19%.
            effectiveCloudShadowStrength = std::clamp(weatherCbSnap.enhancedEepStrength * 0.38f, 0.0f, 0.48f);
        }
        const float clampedCloudShadowStrength = effectiveCloudShadowStrength;
        const float clampedSssSkinIntensity = pktSettings.skinScatterStrength();
        const float clampedSssFoliageIntensity = pktSettings.leafScatterStrength();
        if ((pktSettings.renderCloudShadows || weatherWantsCloudShadows) && clampedCloudShadowStrength > 1e-3f)
        {
            waveBFlags |= kWaveCFlagCloudShadowsActive;
        }
        if (clampedSssSkinIntensity > 1e-3f || clampedSssFoliageIntensity > 1e-3f)
        {
            waveBFlags |= kWaveCFlagSssActive;
        }
        if (pktSettings.renderLitParticles)
        {
            waveBFlags |= kWaveCFlagLitParticlesActive;
        }
        if (pktSettings.renderSoftParticles)
        {
            waveBFlags |= kWaveDFlagSoftParticlesActive;
        }
        if (weatherCbSnap.hasSurfaceWeather())
        {
            waveBFlags |= kWaveDFlagWeatherSurfaceActive;
        }
        const auto& ngWeatherFlags = nextGenState();
        const bool cloudMapReadyForCb =
            weatherCbSnap.hasCloudMap() && ngWeatherFlags.weatherCloudMapValid &&
            (ngWeatherFlags.weatherCloudMapD3D12 != nullptr);
        if (cloudMapReadyForCb)
        {
            waveBFlags |= kWaveDFlagWeatherCloudMapActive;
        }
        const bool volCloudsActiveForCb =
            weatherCbSnap.hasVolumetricClouds() &&
            !zeroGlStartupOrDisconnected &&
            !frameCubeSnapshotFlag;
        if (volCloudsActiveForCb)
        {
            waveBFlags |= kWaveDFlagWeatherVolCloudsActive;
        }
        const float waterGeoWaveAmpCb =
            (weatherCbSnap.active || weatherCbSnap.enhancedEepActive)
                ? std::clamp(weatherCbSnap.waterGeoWaveScale, 0.0f, 1.5f)
                : 0.0f;
        const bool denseWaterActiveForCb =
            pktSeaSurface->moves &&
            (waterGeoWaveAmpCb > 1e-3f) &&
            ((weatherCbSnap.active || weatherCbSnap.enhancedEepActive) && weatherCbSnap.waterWaveStrength > 1e-3f);
        if (denseWaterActiveForCb)
        {
            waveBFlags |= kWaveDFlagWaterDenseWavesActive;
        }
        sFas18Telemetry.eepUnderwaterActiveLastFrame.store(camUnderwaterActive ? 1u : 0u, std::memory_order_relaxed);
        sFas18Telemetry.eepCustomSunTexActiveLastFrame.store(customSunTexActive ? 1u : 0u, std::memory_order_relaxed);

        frameCb.punctualAndWaveBCounts = {
            clampedPunctualLightCount,
            clampedTerrainRegionCount,
            activeMultiProbeCubeCount,
            waveBFlags};
        frameCb.eepSkyTexSlots = {
            safeCloudSlot,
            customSunTexActive ? safeSunSlot : 0u,
            customMoonTexActive ? safeMoonSlot : 0u,
            effectiveBloomWant ? 1u : 0u};
        frameCb.eepCloudScrollAndScale = {
            eepReady
                ? (std::isfinite(eep.cloudScrollXY[0]) ? eep.cloudScrollXY[0] : 0.0f)
                : (std::isfinite(pktCloudScrollXY[0]) ? pktCloudScrollXY[0] : 0.0f),
            eepReady
                ? (std::isfinite(eep.cloudScrollXY[1]) ? eep.cloudScrollXY[1] : 0.0f)
                : (std::isfinite(pktCloudScrollXY[1]) ? pktCloudScrollXY[1] : 0.0f),
            eepReady
                ? (std::isfinite(eep.cloudScale) ? std::max(0.001f, eep.cloudScale) : 0.42f)
                : (std::isfinite(pktCloudScaleCoverageDensity[0]) ? std::max(0.01f, pktCloudScaleCoverageDensity[0]) : 1.0f),
            eepReady
                ? (std::isfinite(eep.cloudShadow) ? std::clamp(eep.cloudShadow, 0.0f, 1.0f) : 0.27f)
                : (std::isfinite(pktCloudScaleCoverageDensity[1]) ? std::clamp(pktCloudScaleCoverageDensity[1], 0.0f, 1.0f) : 0.42f)};
        frameCb.eepMoonDirAndPhase = {
            std::isfinite(pktMoonDirection[0]) ? pktMoonDirection[0] : 0.0f,
            std::isfinite(pktMoonDirection[1]) ? pktMoonDirection[1] : -0.45f,
            std::isfinite(pktMoonDirection[2]) ? pktMoonDirection[2] : 0.89f,
            std::isfinite(pktMoonPhaseAndBrightness[0]) ? std::clamp(pktMoonPhaseAndBrightness[0], 0.0f, 1.0f) : 0.5f};
        const bool isSunUpEffective = eepReady ? (eep.isSunUp != 0u) : (pktSunDir[2] > 0.0f);
        const float rawStarBrightness = eepReady
            ? (std::isfinite(eep.starBrightness) ? std::max(0.0f, eep.starBrightness) : 0.0f)
            : (std::isfinite(pktStarBrightnessAndTime[0]) ? std::max(0.0f, pktStarBrightnessAndTime[0]) : 1.0f);
        const float gatedStarBrightness = isSunUpEffective ? 0.0f : rawStarBrightness;
        frameCb.eepStarAndCelestialParams = {
            gatedStarBrightness,
            0.055f,
            0.048f,
            std::isfinite(pktMoonPhaseAndBrightness[1])
                ? std::max(0.0f, pktMoonPhaseAndBrightness[1])
                : (eepReady ? 0.5f : 1.0f)};
        frameCb.eepSunBasisUpAndScale = pktSunBillboardUpAndScale;
        frameCb.eepMoonBasisUpAndScale = {
            pktMoonBillboardUpAndScale[0],
            pktMoonBillboardUpAndScale[1],
            pktMoonBillboardUpAndScale[2],
            eepReady
                ? (std::isfinite(eep.cloudVariance) ? std::max(0.0f, eep.cloudVariance) : 0.0f)
                : (std::isfinite(pktCloudScaleCoverageDensity[3]) ? pktCloudScaleCoverageDensity[3] : 0.25f)};
        frameCb.multiProbeMipAndFlags = computedMultiProbeMipAndFlags;
        frameCb.gtaoAndDebugAlphaParams = {
            gtaoTargetsReadyThisFrame ? 1.0f : 0.0f,
            gtaoTargetsReadyThisFrame ? std::clamp(pktSsaoEffect, 0.0f, 1.0f) : 0.0f,
            1.0f / static_cast<float>(std::max<U32>(1u, renderW)),
            1.0f / static_cast<float>(std::max<U32>(1u, renderH))};
        frameCb.waterCausticsAndShadowDetailParams = {
            waterCausticsActive ? clampedCausticsIntensity : 0.0f,
            static_cast<float>(shadowDetailMode),
            static_cast<float>(activeProjectorShadowCount),
            1.0f / static_cast<float>(kDirectNativeProjectorShadowMapDim)};
        frameCb.clusteredAndSpecularAaParams = {
            std::clamp(frameCamNearZ, 0.05f, 16.0f),
            std::max(frameCamFarZ, 512.0f),
            0.25f,
            0.18f};
        frameCb.rtxShadowParams = {
            rtxShadowPenumbra,
            rtxShadowClarity,
            static_cast<float>(rtxCascade0Rad),
            rtxReplaceShadowsActive ? 1.0f : 0.0f};
        frameCb.waveDVisualParams = {
            clampedCloudShadowStrength,
            clampedSssSkinIntensity,
            clampedSssFoliageIntensity,
            static_cast<float>(pktFrameIndex & 0xFFFFu)};
        const float hairAnisoStrength = pktSettings.hairAnisoStrength();
        const float glassRefractionStrength =
            (pktSettings.renderGlassRefraction &&
             waterTargetsReadyThisFrame &&
             !zeroGlStartupOrDisconnected &&
             nextGenState().waterPreAlphaHdrD3D12 != nullptr)
                ? 1.0f
                : 0.0f;
        const float skinSheenStrength = pktSettings.skinPeachFuzzStrength();
        const float furFluffStrength = pktSettings.furFluffStrength();
        frameCb.skinLookParams = {pktSettings.skinGlossStrength(), hairAnisoStrength, glassRefractionStrength, skinSheenStrength};
        frameCb.skinDetailParams = {
            pktSettings.skinEarTransmissionStrength(),
            pktSettings.renderUseSss ? std::clamp(pktSettings.skinScatterStrength(), 0.0f, 1.5f) : 0.0f,
            furFluffStrength,
            pktSettings.eyeGlossStrength()};

        const U32 regionWaterFlagBits = (activeWaterRegionCount > 0u)
            ? (kFas19WaterFlagRegionWaterTableValid |
               ((activeWaterRegionCount & 0xFFu) << kFas19WaterRegionCountShift))
            : 0u;
        if (eepReady)
        {
            auto finiteOr = [](float v, float defVal) noexcept -> float {
                return std::isfinite(v) ? v : defVal;
            };
            frameCb.eepCloudColorAndDensity = {
                finiteOr(eep.cloudColor[0], st.eepCloudColorAndDensity[0]),
                finiteOr(eep.cloudColor[1], st.eepCloudColorAndDensity[1]),
                finiteOr(eep.cloudColor[2], st.eepCloudColorAndDensity[2]),
                std::max(0.0f, finiteOr(eep.cloudPosDensity1[2], st.eepCloudColorAndDensity[3]))};
            frameCb.eepRawBlueHorizonAndHazeHorizon = {
                finiteOr(eep.blueHorizon[0], 0.25f),
                finiteOr(eep.blueHorizon[1], 0.25f),
                finiteOr(eep.blueHorizon[2], 0.32f),
                finiteOr(eep.hazeHorizon, 0.19f)};
            frameCb.eepRawBlueDensityAndHazeDensity = {
                finiteOr(eep.blueDensity[0], 0.12f),
                finiteOr(eep.blueDensity[1], 0.22f),
                finiteOr(eep.blueDensity[2], 0.38f),
                finiteOr(eep.hazeDensity, 0.70f)};
            frameCb.eepRawSunlightAndDensityMult = {
                finiteOr(eep.sunlightColor[0], 0.74f),
                finiteOr(eep.sunlightColor[1], 0.60f),
                finiteOr(eep.sunlightColor[2], 0.48f),
                std::max(1e-6f, finiteOr(eep.densityMultiplier, 0.00018f))};
            frameCb.eepRawMoonlightAndDistMult = {
                finiteOr(eep.moonlightColor[0], 0.12f),
                finiteOr(eep.moonlightColor[1], 0.14f),
                finiteOr(eep.moonlightColor[2], 0.20f),
                std::max(0.0f, finiteOr(eep.distanceMultiplier, 0.8f))};
            frameCb.eepRawAmbientAndMaxY = {
                finiteOr(eep.totalAmbient[0], 0.25f),
                finiteOr(eep.totalAmbient[1], 0.25f),
                finiteOr(eep.totalAmbient[2], 0.25f),
                std::max(1.0f, finiteOr(eep.maxY, 1605.0f))};
            frameCb.eepGlowAndSunMoonFactor = {
                finiteOr(eep.glow[0], 5.0f),
                finiteOr(eep.glow[1], 0.001f),
                finiteOr(eep.glow[2], -0.48f),
                std::max(0.0f, finiteOr(eep.sunMoonGlowFactor, 1.0f))};
            frameCb.eepCloudPosDensity1 = {
                finiteOr(eep.cloudPosDensity1[0], 0.5f),
                finiteOr(eep.cloudPosDensity1[1], 0.5f),
                std::max(0.0f, finiteOr(eep.cloudPosDensity1[2], 1.0f)),
                std::clamp(finiteOr(eep.cloudShadow, 0.27f), 0.0f, 1.0f)};
            frameCb.eepCloudPosDensity2 = {
                finiteOr(eep.cloudPosDensity2[0], 0.5f),
                finiteOr(eep.cloudPosDensity2[1], 0.5f),
                std::max(0.0f, finiteOr(eep.cloudPosDensity2[2], 0.125f)),
                std::max(0.0f, finiteOr(eep.cloudVariance, 0.0f))};
            frameCb.eepRawCloudColorAndStarGated = {
                finiteOr(eep.cloudColor[0], 0.41f),
                finiteOr(eep.cloudColor[1], 0.41f),
                finiteOr(eep.cloudColor[2], 0.41f),
                gatedStarBrightness};
            frameCb.eepWaterFogColorAndDensityRaw = {
                std::max(0.0f, finiteOr(eep.waterFogColorLinear[0], 0.04f)) * waterShare,
                std::max(0.0f, finiteOr(eep.waterFogColorLinear[1], 0.22f)) * waterShare,
                std::max(0.0f, finiteOr(eep.waterFogColorLinear[2], 0.34f)) * waterShare,
                std::max(0.0f, finiteOr(eep.waterFogDensity, 0.25f))};
            frameCb.eepUnderwaterFogParams = {
                std::max(0.0f, finiteOr(eep.waterFogDensityAbove, 0.25f)),
                std::max(0.0f, finiteOr(eep.underWaterFogMod, 0.25f)),
                finiteOr(eep.waterFogKS, 1.0f),
                std::max(0.0f, finiteOr(eep.waterDepthDarkeningE0, 0.0f))};
            U32 skyWaterFlags = kFas18SkyWaterFlagParamsValid | regionWaterFlagBits;
            if (eep.isMoonUp != 0u) skyWaterFlags |= kFas18SkyWaterFlagIsMoonUp;
            if (customMoonTexActive) skyWaterFlags |= kFas18SkyWaterFlagHasCustomMoonTex;
            if (st.cameraInsideWaterExclusion) skyWaterFlags |= kFas18SkyWaterFlagCamInWaterExclusion;
            frameCb.eepCelestialAndWaterFlags = {
                eep.isSunUp ? 1u : 0u,
                customSunTexActive ? 1u : 0u,
                camUnderwaterActive ? 1u : 0u,
                skyWaterFlags};
            frameCb.eepWaterWaveDirs = eep.waterWaveDirs;
            frameCb.eepWaterNormalAndFresnel = eep.waterNormalAndFresnel;
            frameCb.eepWaterRefractAndBlur = eep.waterRefractAndBlur;
        }
        else
        {
            frameCb.eepCelestialAndWaterFlags = {
                isSunUpEffective ? 1u : 0u,
                customSunTexActive ? 1u : 0u,
                0u,
                regionWaterFlagBits};
        }

        // Weather Phase 1b / 2 / 9C Step 1: pack wave strength, cloud shadow override, rain ripples, and wind.
        {
            const float waterWaveStr =
                weatherCbSnap.hasEnhancedWater()
                    ? std::clamp(weatherCbSnap.waterWaveStrength, 0.0f, 1.5f)
                    : 0.0f;
            const float cloudShadowOv = weatherCbSnap.active
                ? std::clamp(weatherCbSnap.cloudCoverage * weatherCbSnap.cloudBlendWeight, 0.0f, 1.0f)
                : 0.0f;
            const float rainRipples = weatherCbSnap.active
                ? std::clamp(weatherCbSnap.rainIntensity, 0.0f, 1.0f)
                : 0.0f;
            const float weatherFlagsF = static_cast<float>(
                (weatherCbSnap.active ? 1u : 0u) |
                (weatherCbSnap.enhancedEepActive ? 2u : 0u) |
                (weatherCbSnap.coastalFrontActive ? 4u : 0u) |
                (weatherCbSnap.hasWaterWakes() ? 8u : 0u));
            frameCb.weatherWaterAndWaveParams = {
                waterWaveStr,
                cloudShadowOv,
                rainRipples,
                weatherCbSnap.weatherTimeSec};
            frameCb.weatherWindAndFrontParams = {
                weatherCbSnap.windXY[0],
                weatherCbSnap.windXY[1],
                weatherCbSnap.enhancedEepActive ? std::clamp(weatherCbSnap.enhancedEepStrength, 0.0f, 1.5f) : 0.0f,
                weatherFlagsF};

            // Weather Phase 3: PBR surface wetness, snow cover, surface rain ripples, roof shelter bounds & coastal wake.
            const auto& ngWeather = nextGenState();
            const bool shelterActiveForSurface =
                weatherCbSnap.active &&
                weatherCbSnap.shelterOcclusionEnabled &&
                ngWeather.weatherShelterValid &&
                ngWeather.weatherShelterDepthD3D12 != nullptr;
            const bool skyOpennessKnown =
                (weatherCbSnap.active || weatherCbSnap.enhancedEepActive) && weatherCbSnap.shelterOcclusionEnabled &&
                ngWeather.weatherShelterValid && ngWeather.weatherSkyOpennessValid;
            const float surfFlagsF = static_cast<float>(
                (shelterActiveForSurface ? 1u : 0u) |
                (skyOpennessKnown ? 8u : 0u) |
                (weatherCbSnap.coastalFrontActive ? 2u : 0u) |
                (weatherCbSnap.avatarWeatherEnabled ? 4u : 0u));
            frameCb.weatherSurfaceParams = {
                weatherCbSnap.active ? std::clamp(weatherCbSnap.wetness, 0.0f, 1.0f) : 0.0f,
                weatherCbSnap.active ? std::clamp(weatherCbSnap.snowCover, 0.0f, 1.0f) : 0.0f,
                rainRipples,
                surfFlagsF};
            frameCb.weatherShelterBounds = {
                ngWeather.weatherShelterAnchorWorld[0],
                ngWeather.weatherShelterAnchorWorld[1],
                ngWeather.weatherShelterAnchorWorld[2] + 96.0f,
                (shelterActiveForSurface || skyOpennessKnown) ? 192.0f : 0.0f};
            const float frontHalfW = std::clamp(weatherCbSnap.coastalFrontHalfWidth, 4.0f, 1000.0f);
            frameCb.weatherFrontGeo = {
                weatherCbSnap.coastalFrontOriginXY[0],
                weatherCbSnap.coastalFrontOriginXY[1],
                weatherCbSnap.coastalFrontDirXY[0],
                weatherCbSnap.coastalFrontDirXY[1]};
            frameCb.weatherFrontTiming = {
                weatherCbSnap.coastalFrontPosAlongDir,
                frontHalfW,
                std::max(frontHalfW * 2.4f, 90.0f),
                ngWeather.weatherSnowTrailValid ? ngWeather.weatherSnowTrailRefZ : 0.0f};

            // Weather Phase 4: 2D Cloud Map (SRV 8253u), Volumetric 3D Clouds, Storm Lightning
            const float cloudMapWeight = weatherCbSnap.active
                ? (weatherClearOnly
                    ? std::clamp(weatherCbSnap.cloudCoverage * weatherCbSnap.cloudBlendWeight, 0.0f, 1.0f)
                    : std::clamp(std::max(weatherCbSnap.cloudCoverage * weatherCbSnap.cloudBlendWeight, eepReady ? eep.cloudShadow : 0.0f), 0.0f, 1.0f))
                : std::clamp(eepReady ? eep.cloudShadow : 0.0f, 0.0f, 1.0f);
            frameCb.weatherCloudMapParams = {
                ngWeather.weatherCloudMapOriginXY[0],
                ngWeather.weatherCloudMapOriginXY[1],
                cloudMapReadyForCb ? (1.0f / 2048.0f) : 0.0f,
                cloudMapReadyForCb ? cloudMapWeight : 0.0f};
            const float volCloudBlend = volCloudsActiveForCb
                ? (weatherCbSnap.active
                    ? std::clamp(
                        weatherCbSnap.cloudBlendWeight * 0.95f + (weatherCbSnap.coastalFrontActive ? 0.85f : 0.0f),
                        weatherClearOnly ? 0.0f : 0.25f,
                        1.0f)
                    : std::clamp(weatherCbSnap.enhancedEepStrength * 0.85f, 0.0f, 1.0f))
                : 0.0f;
            frameCb.weatherVolCloudAndLightningParams = {
                volCloudBlend,
                weatherCbSnap.active ? std::clamp(weatherCbSnap.lightningFlashIntensity, 0.0f, 1.0f) : 0.0f,
                weatherCbSnap.lightningDirXY[0],
                weatherCbSnap.lightningDirXY[1]};

            // The grids that the waves move. Where the maps of the land lie is filled in when they are uploaded.
            frameCb.waterDenseGridParams = {
                pktSeaSurface->anchor[0],
                pktSeaSurface->anchor[1],
                pktSeaSurface->moves ? kSeaGridHalfM : 0.0f,
                denseWaterActiveForCb ? waterGeoWaveAmpCb : 0.0f};
            const bool seaInWeather = weatherCbSnap.active || weatherCbSnap.enhancedEepActive;
            const firedodo_weather::RegionSeaState& sea = weatherCbSnap.sea;
            frameCb.waterTerrainHeightParams = {
                0.0f, 0.0f, 0.0f, seaInWeather ? std::clamp(weatherCbSnap.waterShoreFoamStrength, 0.0f, 1.5f) : 0.0f};
            firedodoCopyWaterAvatarNoFoam(pktLocalProbeSceneRegion, frameCb.waterAvatarNoFoam);
            // The sea of this weather. What the waves are when they have been drawn (their spread, their direction and
            // where the foam is) is filled in after the ocean pass, together with waterGlintAndFftParams.z = 1.
            frameCb.waterSeaShape = {
                seaInWeather ? sea.heightM : 0.0f, firedodo_weather::kSeaTroughScale, sea.leanM, 1.0f};
            frameCb.waterSeaLook = {
                std::isfinite(weatherCbSnap.waterWavePhaseTimeSec) ? weatherCbSnap.waterWavePhaseTimeSec : 0.0f,
                seaInWeather ? sea.foamShare : 0.0f,
                0.0f,
                seaInWeather ? sea.spray : 0.0f};
            frameCb.waterGlintAndFftParams = {
                clampedSunGlintIntensity,
                clampedMoonGlintIntensity,
                0.0f,
                waterSunGlintActive ? 1.0f : 0.0f};
            frameCb.waterSeaDirAndFoamShift = {weatherCbSnap.seaDirXY[0], weatherCbSnap.seaDirXY[1], 0.0f, 0.0f};
            // Weather Phase 5: Flowing Rain (3-zone walls/windows/slopes/flat) & Deep Snow Trails (SRV 8199u)
            const bool flowRainOn = weatherCbSnap.active && weatherCbSnap.flowingRainEnabled &&
                (weatherCbSnap.flowingRainStrength > 1e-3f);
            const bool glassRainOn = flowRainOn && weatherCbSnap.windowRainDropsEnabled;
            const bool snowPomOn = weatherCbSnap.hasSnowTrails();
            const bool snowTrailReady = snowPomOn && ngWeather.weatherSnowTrailValid &&
                (ngWeather.weatherSnowTrailSpanM > 1.0f);
            const bool terrainLiftOn = snowPomOn && weatherCbSnap.terrainSnowLiftEnabled;
            const U32 phase5Flags =
                (snowTrailReady ? 1u : 0u) |
                (snowPomOn ? 2u : 0u) |
                (flowRainOn ? 4u : 0u) |
                (glassRainOn ? 8u : 0u) |
                (terrainLiftOn ? 16u : 0u);
            frameCb.weatherSnowTrailParams = {
                snowTrailReady ? ngWeather.weatherSnowTrailOriginXY[0] : 0.0f,
                snowTrailReady ? ngWeather.weatherSnowTrailOriginXY[1] : 0.0f,
                snowTrailReady ? (1.0f / ngWeather.weatherSnowTrailSpanM) : 0.0f,
                snowPomOn ? std::clamp(weatherCbSnap.snowDepthCm * 0.01f, 0.0f, 0.30f) : 0.0f};
            frameCb.weatherFlowRainParams = {
                flowRainOn ? std::clamp(weatherCbSnap.flowingRainStrength, 0.0f, 1.5f) : 0.0f,
                glassRainOn ? std::clamp(weatherCbSnap.flowingRainStrength, 0.0f, 1.5f) : 0.0f,
                snowTrailReady ? std::clamp(static_cast<float>(ngWeather.weatherSnowTrailFrameCount) * 0.25f, 0.25f, 1.0f) : 0.0f,
                static_cast<float>(phase5Flags)};
            frameCb.waterRegionWaveUvOffset = computeRegionWaveUvOffsets(pktLocalProbeSceneRegion);
            // Weather Phase 6: Physical Temperature, Hoarfrost, Window Frost, Frozen Puddles & Shore Rim Ice
            // V14: Decouple window frost (bit 2) from Window Raindrops / Flowing Rain so sub-zero frost
            // appears on exterior glass whenever Thermal Surface FX is active.
            const bool thermalSurfOn = weatherCbSnap.active && weatherCbSnap.thermalSurfaceFxEnabled;
            const U32 thermalFlags = thermalSurfOn
                ? ((weatherCbSnap.frostCover > 1e-3f ? 1u : 0u) |
                   (weatherCbSnap.frostCover > 1e-3f ? 2u : 0u) |
                   (weatherCbSnap.iceFreeze > 1e-3f ? 4u : 0u) |
                   ((weatherCbSnap.iceFreeze > 0.20f && weatherCbSnap.temperatureC <= -3.5f) ? 8u : 0u))
                : 0u;
            frameCb.weatherTempParams = {
                weatherCbSnap.active ? std::clamp(weatherCbSnap.temperatureC, -25.0f, 45.0f) : 16.0f,
                thermalSurfOn ? std::clamp(weatherCbSnap.frostCover, 0.0f, 1.0f) : 0.0f,
                thermalSurfOn ? std::clamp(weatherCbSnap.iceFreeze, 0.0f, 1.0f) : 0.0f,
                static_cast<float>(thermalFlags)};
            frameCb.weatherThermalExtraParams = {
                weatherCbSnap.active ? std::clamp(weatherCbSnap.snowPowderFactor, 0.0f, 1.0f) : 0.5f,
                weatherCbSnap.active ? std::clamp(weatherCbSnap.heatHazeIntensity, 0.0f, 1.5f) : 0.0f,
                weatherCbSnap.active ? std::clamp(weatherCbSnap.heatSteamIntensity, 0.0f, 1.0f) : 0.0f,
                weatherCbSnap.active ? std::clamp(weatherCbSnap.diamondDustIntensity, 0.0f, 1.0f) : 0.0f};
            const auto regWeatherOff = computeRegionModOffsetXY(pktLocalProbeSceneRegion, 2048u);
            frameCb.weatherRegionOriginXY = {regWeatherOff[0], regWeatherOff[1], 0.0f, 0.0f};
        }
        {
            // Propagate active DLSS/FSR3/TAA negative MipLODBias as a SampleGrad UV-gradient scale
            // (D3D12 SampleGrad ignores SamplerState.MipLODBias) via unused mipFeedbackParams[1].
            const float activeBias = nextGenState().activeDlssMipBias.load(std::memory_order_relaxed);
            const float gradScale = (std::isfinite(activeBias) && activeBias < -1e-4f)
                ? std::clamp(std::exp2(std::clamp(activeBias, -3.0f, 0.0f)), 0.125f, 1.0f)
                : 1.0f;
            U32 gradScaleBits = 0u;
            std::memcpy(&gradScaleBits, &gradScale, sizeof(U32));
            frameCb.mipFeedbackParams[1] = gradScaleBits;
        }

        if (st.directPresentFrameCbvMapped[slot])
        {
            std::memcpy(st.directPresentFrameCbvMapped[slot], &frameCb, sizeof(frameCb));
        }
    }

    // The frame-slot fence retired this region before any shader-visible writes.
    // Keep the CPU master mutable; submitted frames retain their own snapshots.
    {
        ID3D12Resource* curRadRes = shownProbe.radiance.resource;
        const U64 curRadGen = shownProbe.radiance.generation;
        if (!masterSrvCacheState().hasInitializedNullLocalProbeSrvs ||
            curRadRes != masterSrvCacheState().lastBoundLocalProbeRadRes ||
            curRadGen != masterSrvCacheState().lastBoundLocalProbeRadGen)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC probeSrv{};
            probeSrv.Format = DXGI_FORMAT_R11G11B10_FLOAT;
            probeSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            probeSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            probeSrv.TextureCube.MipLevels = 1u;
            if (curRadRes) probeSrv = shownProbe.radiance.srv;
            D3D12_CPU_DESCRIPTOR_HANDLE masterProbeSrv =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterProbeSrv.ptr +=
                static_cast<SIZE_T>(kDirectNativeLocalProbeSrvSlot) * st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(curRadRes, &probeSrv, masterProbeSrv);
            markMasterSrvDescriptorDirtyLocked(kDirectNativeLocalProbeSrvSlot);
            masterSrvCacheState().lastBoundLocalProbeRadRes = curRadRes;
            masterSrvCacheState().lastBoundLocalProbeRadGen = curRadGen;
        }

        ID3D12Resource* curIrrRes = shownProbe.irradiance.resource;
        const U64 curIrrGen = shownProbe.irradiance.generation;
        if (!masterSrvCacheState().hasInitializedNullLocalProbeSrvs ||
            curIrrRes != masterSrvCacheState().lastBoundLocalProbeIrrRes ||
            curIrrGen != masterSrvCacheState().lastBoundLocalProbeIrrGen)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC irrProbeSrv{};
            irrProbeSrv.Format = DXGI_FORMAT_R11G11B10_FLOAT;
            irrProbeSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            irrProbeSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            irrProbeSrv.TextureCube.MipLevels = 1u;
            if (curIrrRes) irrProbeSrv = shownProbe.irradiance.srv;
            D3D12_CPU_DESCRIPTOR_HANDLE masterIrrProbeSrv =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterIrrProbeSrv.ptr +=
                static_cast<SIZE_T>(kDirectNativeLocalProbeIrradianceSrvSlot) * st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(curIrrRes, &irrProbeSrv, masterIrrProbeSrv);
            markMasterSrvDescriptorDirtyLocked(kDirectNativeLocalProbeIrradianceSrvSlot);
            masterSrvCacheState().lastBoundLocalProbeIrrRes = curIrrRes;
            masterSrvCacheState().lastBoundLocalProbeIrrGen = curIrrGen;
        }
        masterSrvCacheState().hasInitializedNullLocalProbeSrvs = true;
    }

    // Wave 1A + Round 112 (Punkt 3C): Initialize null Texture2DArray SRVs at 8210/8211 once,
    // lazily allocate & grow the 4096x4096x{1..4} Avatar Impostor Atlas arrays (128 MiB/slice
    // + 3 MiB 512x512 bake scratch surfaces) when crowd impostors are active,
    // and fence-reclaim them on region teleport or >= 180 idle non-crowd frames.
    {
        static ID3D12Resource* sLastNullInitImpostorMasterHeap = nullptr;
        // Loading markers have zero bake epoch and store avLocalId in atlasSlot; never count them.
        bool usesAtlas = false;
        U32 maxActiveSlot = 0u;
        for (const auto& job : pktImpostorJobs)
        {
            if (job.atlasSlot < kFiredodoAvatarImpostorMaxSlots)
            {
                usesAtlas = true;
                if (job.atlasSlot > maxActiveSlot)
                {
                    maxActiveSlot = job.atlasSlot;
                }
            }
        }
        for (const auto& bb : pktImpostorBillboards)
        {
            if (bb.bakeEpoch != 0u && bb.atlasSlot < kFiredodoAvatarImpostorMaxSlots)
            {
                usesAtlas = true;
                if (bb.atlasSlot > maxActiveSlot)
                {
                    maxActiveSlot = bb.atlasSlot;
                }
            }
        }
        if (usesAtlas &&
            !zeroGlStartupOrDisconnected && st.directPresentWorldStarted)
        {
            const U32 requiredSlices = firedodoComputeRequiredImpostorAtlasSlices(maxActiveSlot);
            sLastImpostorActiveFrameSerial = st.directPresentFrameSerial;
            (void)ensureDirectNativeImpostorAtlasResourcesLocked(st, requiredSlices, cmdList);
            sLastNullInitImpostorMasterHeap = reinterpret_cast<ID3D12Resource*>(st.directPresentSrvMasterHeap);
        }
        else
        {
            auto& ngImp = nextGenState();
            const bool hasImpostorGpuResources =
                ngImp.impostorAlbedoAtlasD3D12 != nullptr ||
                ngImp.impostorNormalAtlasD3D12 != nullptr ||
                ngImp.impostorBakeScratchAlbedoD3D12 != nullptr ||
                ngImp.impostorBakeScratchNormalD3D12 != nullptr ||
                ngImp.impostorBakeDepthD3D12 != nullptr ||
                ngImp.impostorBakeRtvHeap != nullptr ||
                ngImp.impostorBakeDsvHeap != nullptr;
            const bool shouldReclaimIdleImpostorAtlases =
                hasImpostorGpuResources &&
                (!st.directPresentWorldStarted ||
                 zeroGlStartupOrDisconnected ||
                 worldTeleportedThisFrame ||
                 st.directPresentFrameSerial >= sLastImpostorActiveFrameSerial + 180u);
            if (shouldReclaimIdleImpostorAtlases ||
                sLastNullInitImpostorMasterHeap !=
                    reinterpret_cast<ID3D12Resource*>(st.directPresentSrvMasterHeap))
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC nullArrSrv = {};
                nullArrSrv.Format = kFiredodoAvatarImpostorAlbedoSrvFormat;
                nullArrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                nullArrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                nullArrSrv.Texture2DArray.MostDetailedMip = 0u;
                nullArrSrv.Texture2DArray.MipLevels = 1u;
                nullArrSrv.Texture2DArray.FirstArraySlice = 0u;
                nullArrSrv.Texture2DArray.ArraySize = kFiredodoAvatarImpostorAtlasSlices;

                D3D12_CPU_DESCRIPTOR_HANDLE hAlb =
                    st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                hAlb.ptr += static_cast<SIZE_T>(kDirectNativeImpostorAlbedoAtlasSrvSlot) *
                            st.directPresentSrvDescriptorSize;
                st.directPresentDevice->CreateShaderResourceView(nullptr, &nullArrSrv, hAlb);
                markMasterSrvDescriptorDirtyLocked(kDirectNativeImpostorAlbedoAtlasSrvSlot);

                nullArrSrv.Format = kFiredodoAvatarImpostorNormalFormat;
                D3D12_CPU_DESCRIPTOR_HANDLE hNrm =
                    st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                hNrm.ptr += static_cast<SIZE_T>(kDirectNativeImpostorNormalAtlasSrvSlot) *
                            st.directPresentSrvDescriptorSize;
                st.directPresentDevice->CreateShaderResourceView(nullptr, &nullArrSrv, hNrm);
                markMasterSrvDescriptorDirtyLocked(kDirectNativeImpostorNormalAtlasSrvSlot);

                ngImp.impostorAtlasSrvsBound = false;
                sLastNullInitImpostorMasterHeap = reinterpret_cast<ID3D12Resource*>(st.directPresentSrvMasterHeap);

                if (shouldReclaimIdleImpostorAtlases)
                {
                    const U64 retireImpFence = st.directPresentFenceValue + 1u;
                    auto retireImpObj = [&](IUnknown* obj, U64 estBytes) noexcept {
                        if (!obj) return;
                        try
                        {
                            st.deferredReleaseQueue.push_back({obj, retireImpFence, estBytes, 0u});
                            sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(
                                1u, std::memory_order_relaxed);
                        }
                        catch (...)
                        {
                            if (!firedodoDeferReleaseD3D12ObjectOnNativeFence(obj, estBytes))
                            {
                                obj->Release();
                            }
                        }
                    };
                    const U32 allocSlices = (ngImp.impostorAtlasAllocatedSlices > 0u)
                        ? ngImp.impostorAtlasAllocatedSlices
                        : 1u;
                    const U64 atlasBytes =
                        static_cast<U64>(kFiredodoAvatarImpostorAtlasWidth) *
                        kFiredodoAvatarImpostorAtlasHeight *
                        static_cast<U64>(allocSlices) * 4u;
                    constexpr U64 kScratchBytes =
                        static_cast<U64>(kFiredodoAvatarImpostorTileWidth) *
                        kFiredodoAvatarImpostorTileHeight * 4u;
                    retireImpObj(ngImp.impostorBakeDsvHeap, 0u);
                    ngImp.impostorBakeDsvHeap = nullptr;
                    retireImpObj(ngImp.impostorBakeRtvHeap, 0u);
                    ngImp.impostorBakeRtvHeap = nullptr;
                    ngImp.impostorBakeRtvStride = 0u;
                    retireImpObj(ngImp.impostorBakeDepthD3D12, kScratchBytes);
                    ngImp.impostorBakeDepthD3D12 = nullptr;
                    retireImpObj(ngImp.impostorBakeScratchNormalD3D12, kScratchBytes);
                    ngImp.impostorBakeScratchNormalD3D12 = nullptr;
                    retireImpObj(ngImp.impostorBakeScratchAlbedoD3D12, kScratchBytes);
                    ngImp.impostorBakeScratchAlbedoD3D12 = nullptr;
                    if (ngImp.impostorAtlasIsTiled)
                    {
                        const U32 mappedCount = std::min<U32>(
                            ngImp.impostorAtlasAllocatedSlices, kFiredodoAvatarImpostorAtlasSlices);
                        if (st.directPresentQueue != nullptr)
                        {
                            for (U32 s = 0u; s < mappedCount; ++s)
                            {
                                if (ngImp.impostorNormalSliceHeaps[s] && ngImp.impostorNormalAtlasD3D12)
                                {
                                    firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                        st.directPresentQueue, ngImp.impostorNormalAtlasD3D12,
                                        s, ngImp.impostorAtlasNormalLayout);
                                }
                                if (ngImp.impostorAlbedoSliceHeaps[s] && ngImp.impostorAlbedoAtlasD3D12)
                                {
                                    firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                        st.directPresentQueue, ngImp.impostorAlbedoAtlasD3D12,
                                        s, ngImp.impostorAtlasAlbedoLayout);
                                }
                            }
                        }
                        retireImpObj(ngImp.impostorNormalAtlasD3D12, 0u);
                        ngImp.impostorNormalAtlasD3D12 = nullptr;
                        retireImpObj(ngImp.impostorAlbedoAtlasD3D12, 0u);
                        ngImp.impostorAlbedoAtlasD3D12 = nullptr;
                        for (U32 s = 0u; s < kFiredodoAvatarImpostorAtlasSlices; ++s)
                        {
                            if (ngImp.impostorNormalSliceHeaps[s])
                            {
                                retireImpObj(ngImp.impostorNormalSliceHeaps[s],
                                             ngImp.impostorAtlasNormalLayout.sliceHeapBytes);
                                ngImp.impostorNormalSliceHeaps[s] = nullptr;
                            }
                            if (ngImp.impostorAlbedoSliceHeaps[s])
                            {
                                retireImpObj(ngImp.impostorAlbedoSliceHeaps[s],
                                             ngImp.impostorAtlasAlbedoLayout.sliceHeapBytes);
                                ngImp.impostorAlbedoSliceHeaps[s] = nullptr;
                            }
                        }
                        ngImp.impostorAtlasAlbedoLayout = {};
                        ngImp.impostorAtlasNormalLayout = {};
                        ngImp.impostorAtlasIsTiled = false;
                        firedodo_d3d12_tiled_impostor_atlas::sTiledImpostorAtlasTelemetry.tiledActive.store(
                            0u, std::memory_order_relaxed);
                    }
                    else
                    {
                        retireImpObj(ngImp.impostorNormalAtlasD3D12, atlasBytes);
                        ngImp.impostorNormalAtlasD3D12 = nullptr;
                        retireImpObj(ngImp.impostorAlbedoAtlasD3D12, atlasBytes);
                        ngImp.impostorAlbedoAtlasD3D12 = nullptr;
                    }
                    ngImp.impostorAtlasAllocatedSlices = 0u;
                    ngImp.impostorAtlasGrowFailBackoffUntilFrame = 0u;
                    ngImp.impostorAtlasInSrvState = false;
                    resetAllImpostorSlotEpochs();
                }
            }
        }
    }

    pbrRoleUvPairCount = pbrRoleUvTrialEnabled()
        ? publishDirectNativePbrRoleUvLocked(st, slot, &pktScenePbrRolePairs) : 0u;
    srvFrameDescriptorBase = slot * kDirectNativeSrvHeapDescriptors;
    frameSrvCpu =
        st.directPresentSrvHeap->GetCPUDescriptorHandleForHeapStart();
    frameSrvCpu.ptr += static_cast<SIZE_T>(srvFrameDescriptorBase) * st.directPresentSrvDescriptorSize;
    (void)syncMasterSrvHeapToFrameSlotLocked(
        st.directPresentDevice,
        st.directPresentSrvMasterHeap,
        st.directPresentSrvHeap,
        st.directPresentSrvDescriptorSize,
        slot);

    // Wave B & Fas 19: Upload per-frame Punctual Lights (8212u), Terrain Region Materials (8213u),
    // and Per-Region Water LUT (8228u) into this frame slot's shader-visible descriptor region.
    {
        auto& ngUpload = nextGenState();
        const U32 allocPunctualElems = std::max<U32>(1u, clampedPunctualLightCount);
        if (ensureWave2BMappedUploadBufferLocked(
                st.directPresentDevice,
                st,
                ngUpload.punctualLightsUpload[slot],
                ngUpload.punctualLightsMapped[slot],
                ngUpload.punctualLightsCapBytes[slot],
                allocPunctualElems * static_cast<U32>(sizeof(FiredodoGpuPunctualLight))) &&
            ngUpload.punctualLightsUpload[slot] &&
            ngUpload.punctualLightsMapped[slot])
        {
            auto* dstLights = static_cast<FiredodoGpuPunctualLight*>(ngUpload.punctualLightsMapped[slot]);
            ngUpload.volFogProjCookieSlots = {0u, 0u, 0u, 0u};
            U32 volFogCookieCount = 0u;
            if (clampedPunctualLightCount == 0u)
            {
                dstLights[0] = FiredodoGpuPunctualLight{};
            }
            else
            {
                WorldTexRegistryLockGuard regLock(st);
                for (U32 li = 0u; li < clampedPunctualLightCount; ++li)
                {
                    FiredodoGpuPunctualLight L = pktPunctualLights[li];
                    const U32 rawProjCode = (std::isfinite(L.projParams[3]) && L.projParams[3] >= 0.0f)
                        ? static_cast<U32>(L.projParams[3] + 0.5f)
                        : 0u;
                    U32 finalProjCode = (rawProjCode & 0xFF00u) |
                        ((activeProjectorShadowCount > 0u) ? (rawProjCode & 6u) : 0u);
                    if ((rawProjCode & 1u) != 0u)
                    {
                        // Wildfire R159: Always preserve projector bit 0 for valid SL spotlights so the
                        // rectangular projector frustum evaluates cleanly (using smooth cone fallback while
                        // the 2D cookie texture streams in, then switching seamlessly to safeCookieSlot).
                        finalProjCode |= 1u;
                        const float rawCookie = L.projParams[0];
                        const U32 cookieSlot = (std::isfinite(rawCookie) && rawCookie >= 0.0f)
                            ? static_cast<U32>(rawCookie + 0.5f)
                            : 0u;
                        const U32 safeCookieSlot =
                            resolveAndTouchWaveBWorldTexSlotUnderLock(cookieSlot, 0u);
                        if (safeCookieSlot == 0u)
                        {
                            L.projParams[0] = 0.0f;
                        }
                        else
                        {
                            L.projParams[0] = static_cast<float>(safeCookieSlot);
                            // R89 (B9): Capture up to 4 distinct validated projector cookie SRV slots for VolFog.
                            if (safeCookieSlot > 2u && li < 64u && volFogCookieCount < 4u)
                            {
                                bool seen = false;
                                for (U32 ci = 0u; ci < volFogCookieCount; ++ci)
                                {
                                    if (ngUpload.volFogProjCookieSlots[ci] == safeCookieSlot)
                                    {
                                        seen = true;
                                        break;
                                    }
                                }
                                if (!seen)
                                {
                                    ngUpload.volFogProjCookieSlots[volFogCookieCount++] = safeCookieSlot;
                                }
                            }
                        }
                    }
                    L.projParams[3] = static_cast<float>(finalProjCode);
                    dstLights[li] = L;
                }
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC lightBufSrv = {};
            lightBufSrv.Format = DXGI_FORMAT_UNKNOWN;
            lightBufSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            lightBufSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            lightBufSrv.Buffer.FirstElement = 0u;
            lightBufSrv.Buffer.NumElements = allocPunctualElems;
            lightBufSrv.Buffer.StructureByteStride = sizeof(FiredodoGpuPunctualLight);
            lightBufSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            D3D12_CPU_DESCRIPTOR_HANDLE hLightSrv = frameSrvCpu;
            hLightSrv.ptr += static_cast<SIZE_T>(kDirectNativePunctualLightsSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                ngUpload.punctualLightsUpload[slot], &lightBufSrv, hLightSrv);
        }
        ngUpload.wave2bPunctualLightCountLastFrame.store(
            clampedPunctualLightCount, std::memory_order_relaxed);

        bool clusteredReadyThisFrame = false;
        if (clusteredLightsAbEnabled &&
            clampedPunctualLightCount > 0u &&
            ngUpload.punctualLightsUpload[slot] &&
            st.directPresentFrameCbvMapped[slot] &&
            ensureDirectNativeClusterBuildReadyLocked(st.directPresentDevice, ngUpload, slot))
        {
            const bool useAsyncClusterCompute =
                asyncComputeEnabledThisFrame &&
                ngUpload.clusterDataState[slot] == D3D12_RESOURCE_STATE_COMMON &&
                ngUpload.clusterStatsState[slot] == D3D12_RESOURCE_STATE_COMMON &&
                beginDirectNativeSceneComputePreGfxListLocked(st, slot);
            ID3D12GraphicsCommandList* const clusterRecList =
                useAsyncClusterCompute ? ngUpload.sceneComputeCmdList : cmdList;

            D3D12_RESOURCE_BARRIER preBars[3] = {};
            UINT preBarCount = 0u;
            if (ngUpload.clusterDataState[slot] != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
            {
                preBars[preBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preBars[preBarCount].Transition.pResource = ngUpload.clusterGridDefault[slot];
                preBars[preBarCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preBars[preBarCount].Transition.StateBefore = ngUpload.clusterDataState[slot];
                preBars[preBarCount].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                ++preBarCount;

                preBars[preBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preBars[preBarCount].Transition.pResource = ngUpload.clusterIndexDefault[slot];
                preBars[preBarCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preBars[preBarCount].Transition.StateBefore = ngUpload.clusterDataState[slot];
                preBars[preBarCount].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                ++preBarCount;
            }
            if (ngUpload.clusterStatsState[slot] != D3D12_RESOURCE_STATE_COPY_DEST)
            {
                preBars[preBarCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preBars[preBarCount].Transition.pResource = ngUpload.clusterStatsDefault[slot];
                preBars[preBarCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preBars[preBarCount].Transition.StateBefore = ngUpload.clusterStatsState[slot];
                preBars[preBarCount].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                ++preBarCount;
            }
            if (preBarCount > 0u)
            {
                clusterRecList->ResourceBarrier(preBarCount, preBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += preBarCount;
            }
            ngUpload.clusterDataState[slot] = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            ngUpload.clusterStatsState[slot] = D3D12_RESOURCE_STATE_COPY_DEST;

            clusterRecList->CopyBufferRegion(
                ngUpload.clusterStatsDefault[slot], 0ull,
                ngUpload.clusterStatsZeroUpload, 0ull, 16ull);

            D3D12_RESOURCE_BARRIER statsToUav{};
            statsToUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            statsToUav.Transition.pResource = ngUpload.clusterStatsDefault[slot];
            statsToUav.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            statsToUav.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            statsToUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            clusterRecList->ResourceBarrier(1u, &statsToUav);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            ngUpload.clusterStatsState[slot] = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

            clusterRecList->SetComputeRootSignature(ngUpload.clusterBuildRootSig);
            clusterRecList->SetPipelineState(ngUpload.clusterBuildPso);
            ++perf.psoSwitchCount;

            FiredodoClusterBuildCbCPU cb{};
            cb.viewRow0[0] = pktViewMatrix[0];
            cb.viewRow0[1] = pktViewMatrix[1];
            cb.viewRow0[2] = pktViewMatrix[2];
            cb.viewRow1[0] = pktViewMatrix[4];
            cb.viewRow1[1] = pktViewMatrix[5];
            cb.viewRow1[2] = pktViewMatrix[6];
            cb.viewRow2[0] = pktViewMatrix[8];
            cb.viewRow2[1] = pktViewMatrix[9];
            cb.viewRow2[2] = pktViewMatrix[10];
            cb.projScaleX = std::max(1e-4f, std::fabs(pktProjMatrix[0]));
            cb.projScaleY = std::max(1e-4f, std::fabs(pktProjMatrix[5]));
            cb.projOffsetX = std::isfinite(pktProjMatrix[2]) ? pktProjMatrix[2] : 0.0f;
            cb.projOffsetY = std::isfinite(pktProjMatrix[6]) ? pktProjMatrix[6] : 0.0f;
            cb.nearZ = std::clamp(frameCamNearZ, 0.05f, 16.0f);
            cb.farZ = std::max(frameCamFarZ, 512.0f);
            cb.lightCount = clampedPunctualLightCount;

            clusterRecList->SetComputeRoot32BitConstants(0u, sizeof(cb) / 4u, &cb, 0u);
            clusterRecList->SetComputeRootShaderResourceView(
                1u, ngUpload.punctualLightsUpload[slot]->GetGPUVirtualAddress());
            const D3D12_GPU_DESCRIPTOR_HANDLE clusterUavGpu = unifiedSvGpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedClusterBase, 0u);
            clusterRecList->SetComputeRootDescriptorTable(2u, clusterUavGpu);

            if (!useAsyncClusterCompute && st.directPresentTimestampQueryHeap)
            {
                cmdList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 6u);
                noteDirectNativeTimestampMask(st, slot, 1u << 6u);
            }
            clusterRecList->Dispatch(2u, 2u, 24u);
            if (!useAsyncClusterCompute && st.directPresentTimestampQueryHeap)
            {
                cmdList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 7u);
                noteDirectNativeTimestampMask(st, slot, 1u << 7u);
            }

            constexpr D3D12_RESOURCE_STATES kClusterSrvState =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            D3D12_RESOURCE_BARRIER postBars[3] = {};
            postBars[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postBars[0].Transition.pResource = ngUpload.clusterGridDefault[slot];
            postBars[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            postBars[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            postBars[0].Transition.StateAfter =
                useAsyncClusterCompute ? D3D12_RESOURCE_STATE_COMMON : kClusterSrvState;

            postBars[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postBars[1].Transition.pResource = ngUpload.clusterIndexDefault[slot];
            postBars[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            postBars[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            postBars[1].Transition.StateAfter =
                useAsyncClusterCompute ? D3D12_RESOURCE_STATE_COMMON : kClusterSrvState;

            postBars[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postBars[2].Transition.pResource = ngUpload.clusterStatsDefault[slot];
            postBars[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            postBars[2].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            postBars[2].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            clusterRecList->ResourceBarrier(3u, postBars);
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += 3u;
            ngUpload.clusterDataState[slot] =
                useAsyncClusterCompute ? D3D12_RESOURCE_STATE_COMMON : kClusterSrvState;
            ngUpload.clusterStatsState[slot] = D3D12_RESOURCE_STATE_COPY_SOURCE;

            clusterRecList->CopyBufferRegion(
                ngUpload.clusterStatsReadback[slot], 0ull,
                ngUpload.clusterStatsDefault[slot], 0ull, 16ull);
            if (useAsyncClusterCompute)
            {
                D3D12_RESOURCE_BARRIER statsToCommon{};
                statsToCommon.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                statsToCommon.Transition.pResource = ngUpload.clusterStatsDefault[slot];
                statsToCommon.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                statsToCommon.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                statsToCommon.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                clusterRecList->ResourceBarrier(1u, &statsToCommon);
                ++perf.resourceBarrierCalls;
                ++perf.resourceTransitionsCount;
                ngUpload.clusterStatsState[slot] = D3D12_RESOURCE_STATE_COMMON;
            }
            ngUpload.clusterStatsSlotFenceValues[slot] = st.directPresentFenceValue + 1u;

            auto makeClusterSrv = [](U32 numElements, U32 stride) noexcept -> D3D12_SHADER_RESOURCE_VIEW_DESC {
                D3D12_SHADER_RESOURCE_VIEW_DESC s{};
                s.Format = DXGI_FORMAT_UNKNOWN;
                s.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                s.Buffer.FirstElement = 0u;
                s.Buffer.NumElements = numElements;
                s.Buffer.StructureByteStride = stride;
                s.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
                return s;
            };
            const auto gridSrv = makeClusterSrv(kDirectNativeClusterTotalCount, 8u);
            const auto idxSrv = makeClusterSrv(kDirectNativeClusterMaxLightIndices, 4u);

            D3D12_CPU_DESCRIPTOR_HANDLE hGridSrv = frameSrvCpu;
            hGridSrv.ptr += static_cast<SIZE_T>(kDirectNativeClusterLightGridSrvSlot) *
                            st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                ngUpload.clusterGridDefault[slot], &gridSrv, hGridSrv);

            D3D12_CPU_DESCRIPTOR_HANDLE hIdxSrv = frameSrvCpu;
            hIdxSrv.ptr += static_cast<SIZE_T>(kDirectNativeClusterLightIndexSrvSlot) *
                           st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                ngUpload.clusterIndexDefault[slot], &idxSrv, hIdxSrv);

            static_cast<D3D12NativeFrameConstantsCPU*>(
                st.directPresentFrameCbvMapped[slot])->punctualAndWaveBCounts[3] |=
                kWaveCFlagClusteredLightsActive;
            clusteredReadyThisFrame = true;
            asyncClusterThisFrame = useAsyncClusterCompute;
        }
        ngUpload.wave3cClusteredActiveLastFrame.store(
            clusteredReadyThisFrame ? 1u : 0u, std::memory_order_relaxed);
        perf.clusteredLightsActive = clusteredReadyThisFrame;

        const U32 allocTerrainElems = std::max<U32>(1u, clampedTerrainRegionCount);
        if (ensureWave2BMappedUploadBufferLocked(
                st.directPresentDevice,
                st,
                ngUpload.terrainRegionsUpload[slot],
                ngUpload.terrainRegionsMapped[slot],
                ngUpload.terrainRegionsCapBytes[slot],
                allocTerrainElems * static_cast<U32>(sizeof(FiredodoGpuTerrainRegionMaterial))) &&
            ngUpload.terrainRegionsUpload[slot] &&
            ngUpload.terrainRegionsMapped[slot])
        {
            auto* dstRegions = static_cast<FiredodoGpuTerrainRegionMaterial*>(ngUpload.terrainRegionsMapped[slot]);
            if (clampedTerrainRegionCount == 0u)
            {
                dstRegions[0] = FiredodoGpuTerrainRegionMaterial{};
            }
            else
            {
                WorldTexRegistryLockGuard regLock(st);
                for (U32 ri = 0u; ri < clampedTerrainRegionCount; ++ri)
                {
                    FiredodoGpuTerrainRegionMaterial regMat = pktTerrainRegions[ri];
                    for (U32 li = 0u; li < 4u; ++li)
                    {
                        regMat.albedoSrvSlots[li] =
                            resolveAndTouchWaveBWorldTexSlotUnderLock(regMat.albedoSrvSlots[li], 2u);
                        const U32 safeNrm =
                            resolveAndTouchWaveBWorldTexSlotUnderLock(regMat.normalSrvSlots[li], 0u);
                        regMat.normalSrvSlots[li] = (safeNrm != 0u) ? safeNrm : 3u;
                        if (safeNrm == 0u) regMat.layerFlags[li] &= ~kFiredodoTerrainLayerFlagHasNormal;
                        const U32 safeOrm =
                            resolveAndTouchWaveBWorldTexSlotUnderLock(regMat.ormSrvSlots[li], 0u);
                        regMat.ormSrvSlots[li] = (safeOrm != 0u) ? safeOrm : 2u;
                        if (safeOrm == 0u) regMat.layerFlags[li] &= ~kFiredodoTerrainLayerFlagHasOrm;
                    }
                    dstRegions[ri] = regMat;
                }
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC terrBufSrv = {};
            terrBufSrv.Format = DXGI_FORMAT_UNKNOWN;
            terrBufSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            terrBufSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            terrBufSrv.Buffer.FirstElement = 0u;
            terrBufSrv.Buffer.NumElements = allocTerrainElems;
            terrBufSrv.Buffer.StructureByteStride = sizeof(FiredodoGpuTerrainRegionMaterial);
            terrBufSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            D3D12_CPU_DESCRIPTOR_HANDLE hTerrSrv = frameSrvCpu;
            hTerrSrv.ptr += static_cast<SIZE_T>(kDirectNativeTerrainRegionsSrvSlot) *
                            st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                ngUpload.terrainRegionsUpload[slot], &terrBufSrv, hTerrSrv);
        }
        ngUpload.wave2bTerrainRegionCountLastFrame.store(
            clampedTerrainRegionCount, std::memory_order_relaxed);

        // Fas 19 (Problem A): Upload Per-Region Water LUT to slot 8228u
        const U32 clampedWaterRegions = std::min<U32>(
            static_cast<U32>(pktRegionWaterEntries.size()),
            kFiredodoMaxWaterRegions);
        const U32 allocWaterRegionElems = std::max<U32>(1u, clampedWaterRegions);
        if (ensureWave2BMappedUploadBufferLocked(
                st.directPresentDevice,
                st,
                st.directPresentRegionWaterUpload[slot],
                st.directPresentRegionWaterMapped[slot],
                st.directPresentRegionWaterUploadCapBytes[slot],
                allocWaterRegionElems * static_cast<U32>(sizeof(FiredodoGpuRegionWaterEntry))) &&
            st.directPresentRegionWaterUpload[slot] &&
            st.directPresentRegionWaterMapped[slot])
        {
            auto* dstWaterRegs =
                static_cast<FiredodoGpuRegionWaterEntry*>(st.directPresentRegionWaterMapped[slot]);
            const float camOriginZ = std::isfinite(pktCamOrigin[2]) ? pktCamOrigin[2] : 0.0f;
            if (clampedWaterRegions == 0u)
            {
                dstWaterRegs[0] = FiredodoGpuRegionWaterEntry{};
            }
            else
            {
                for (U32 rwi = 0u; rwi < clampedWaterRegions; ++rwi)
                {
                    FiredodoGpuRegionWaterEntry rwe = pktRegionWaterEntries[rwi];
                    rwe.waterLevelAndFlags[1] = rwe.waterLevelAndFlags[0] - camOriginZ;
                    rwe.waterLevelAndFlags[3] =
                        (!pktCamInsideWaterExcl && camOriginZ < rwe.waterLevelAndFlags[0])
                            ? 1.0f
                            : 0.0f;
                    dstWaterRegs[rwi] = rwe;
                }
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC regWaterBufSrv = {};
            regWaterBufSrv.Format = DXGI_FORMAT_UNKNOWN;
            regWaterBufSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            regWaterBufSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            regWaterBufSrv.Buffer.FirstElement = 0u;
            regWaterBufSrv.Buffer.NumElements = allocWaterRegionElems;
            regWaterBufSrv.Buffer.StructureByteStride = sizeof(FiredodoGpuRegionWaterEntry);
            regWaterBufSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            D3D12_CPU_DESCRIPTOR_HANDLE hRegWaterSrv = frameSrvCpu;
            hRegWaterSrv.ptr += static_cast<SIZE_T>(kDirectNativeRegionWaterTableSrvSlot) *
                                st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                st.directPresentRegionWaterUpload[slot], &regWaterBufSrv, hRegWaterSrv);
        }
    }

    cmdList->SetGraphicsRootSignature(st.directPresentRootSig);
    pbrEmissiveRgb = pbrEmissiveRgbTrialEnabled();
    capturedIblReady = pbrCapturedIblTrialEnabled() && sPbrBrdfLut.resident() != nullptr;
    lastPbrEmissiveRgb = {};
    if (pbrEmissiveRgb)
    {
        cmdList->SetGraphicsRoot32BitConstants(8u, 4u, lastPbrEmissiveRgb.data(), 0u);
    }
    if (st.directPresentFrameCbvUpload[slot])
    {
        cmdList->SetGraphicsRootConstantBufferView(
            3u,
            st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
    }


    defaultWhiteSrv = srvGpuHandle(0u);
    cmdList->SetGraphicsRootDescriptorTable(4u, defaultWhiteSrv);
    cmdList->SetGraphicsRootDescriptorTable(5u, defaultWhiteSrv);
    cmdList->SetGraphicsRootDescriptorTable(6u, defaultWhiteSrv);
    cmdList->SetGraphicsRootDescriptorTable(7u, srvGpuHandle(kDirectNativeLocalProbeSrvSlot));
    perf.rootDescTableCalls += 4u;

    st.lastFrame3DDrawCalls = 0u;

    // Both primary cubes live in this root table. The frame copy above must
    // have retired both dirty bits before recording their shader-visible binding.
    boundWatchedPrimaryProbe = false;
    if (auto* proof = sLocalProbePublicationProof;
        proof && !proof->submissionFence && proof->publishedGeneration && frameProbe &&
        frameProbe->region == proof->requestRegion &&
        frameProbe->radiance.valid() && frameProbe->irradiance.valid() &&
        frameProbe->radiance.resource() == proof->publishedRadiance &&
        frameProbe->irradiance.resource() == proof->publishedIrradiance &&
        proof->publishedRadiance != proof->publishedIrradiance &&
        masterSrvCacheState().lastBoundLocalProbeRadRes == proof->publishedRadiance &&
        masterSrvCacheState().lastBoundLocalProbeIrrRes == proof->publishedIrradiance &&
        masterSrvCacheState().lastBoundLocalProbeRadGen == proof->publishedGeneration &&
        masterSrvCacheState().lastBoundLocalProbeIrrGen == proof->publishedGeneration)
    {
        const auto slotIsCurrent = [this](U32 index) {
            return !sSrvSlotNeedsFullSync[slot] &&
                (sSrvSlotDirtyWords[slot][index >> 6u] & (U64{1} << (index & 63u))) == 0u;
        };
        const auto& rad = frameProbe->radiance;
        const auto& irr = frameProbe->irradiance;
        const auto radDesc = rad.resource()->GetDesc();
        const auto irrDesc = irr.resource()->GetDesc();
        if (slotIsCurrent(kDirectNativeLocalProbeSrvSlot) &&
            slotIsCurrent(kDirectNativeLocalProbeIrradianceSrvSlot) &&
            radDesc.DepthOrArraySize == 6u && irrDesc.DepthOrArraySize == 6u &&
            rad.srv().TextureCube.MipLevels == radDesc.MipLevels &&
            irr.srv().TextureCube.MipLevels == irrDesc.MipLevels)
        {
            boundWatchedPrimaryProbe = true;
            proof->boundRadianceKey = rad.info().identity.defaultProbe;
            proof->boundRadianceGeneration = rad.info().generation;
            proof->boundIrradianceKey = irr.info().identity.defaultProbe;
            proof->boundIrradianceGeneration = irr.info().generation;
            proof->radianceSlot = kDirectNativeLocalProbeSrvSlot;
            proof->irradianceSlot = kDirectNativeLocalProbeIrradianceSrvSlot;
            proof->radianceMips = radDesc.MipLevels;
            proof->irradianceMips = irrDesc.MipLevels;
        }
    }
    st.lastFrameShadowDrawCalls = 0u;
    st.lastFrameUiDrawCalls = 0u;
    st.lastFrameMoveHandleTriangles = 0u;
    st.lastFrameRotateHandleTriangles = 0u;
    st.lastFrameScaleHandleTriangles = 0u;

    fallbackVerts.clear();
    fallbackIndices.clear();
    fallbackDraws.clear();
    activeVertsPtr = &pktSceneVerts;
    activeIndicesPtr = &pktSceneIndices;
    activeDrawsPtr = &pktSceneDraws;
    static const D3D12SceneTextureKeyPacket defaultTextureKeyPacket{};
    activeTextureKeyPacket = &pktSceneTexPacket;
    const auto& activeDraws = pktSceneDraws;

    if (activeDraws.empty() && !pktPickableObjs.empty())
    {
        fallbackVerts = pktSceneVerts;
        fallbackIndices = pktSceneIndices;
        for (const auto& obj : pktPickableObjs)
        {
            bool alreadyHasMesh = false;
            for (const auto& d : fallbackDraws)
            {
                if (d.drawId == obj.drawId && obj.drawId != 0u)
                {
                    alreadyHasMesh = true;
                    break;
                }
            }
            if (!alreadyHasMesh)
            {
                appendProceduralBoxMeshForPickable(obj, fallbackVerts, fallbackIndices, fallbackDraws);
            }
        }
        activeVertsPtr = &fallbackVerts;
        activeIndicesPtr = &fallbackIndices;
        activeDrawsPtr = &fallbackDraws;
        activeTextureKeyPacket = &defaultTextureKeyPacket;
    }

    const auto& activeVertsRef = *activeVertsPtr;
    const auto& activeIndicesRef = *activeIndicesPtr;
    const auto& activeDrawsRef = *activeDrawsPtr;
    usingPrimarySceneDraws = (activeDrawsPtr == &pktSceneDraws);
    recordedWorldMediaRevision = 0u;
    curWorldTexSnapEpoch = sFrameWorldTexSnapEpoch;
    frameWorldMediaKeySnap = 0u;
    frameWorldMediaSlotSnap = 0u;
    frameWorldMediaRevSnap = 0u;

    frameSetupCpu.finish();
    vertexUploadCpuStorage.emplace(cpuProbe, CpuPhase::VertexUpload);
    tVbUpload0 = std::chrono::steady_clock::now();
    NativeSceneCpuPhaseScope bufferMaintenanceCpu(cpuProbe, CpuPhase::DynamicBufferMaintenance);
    dynamicBuffersReady = false;
    dynamicVbv = {};
    dynamicIbv = {};
    const bool wantDynamicSceneGeom = !activeVertsRef.empty() && !activeIndicesRef.empty() &&
        (!activeDrawsRef.empty() || pktSelectionFaceOverlay.indexCount != 0u);
    const U32 reqDynVbBytes = wantDynamicSceneGeom
        ? static_cast<U32>(activeVertsRef.size() * sizeof(D3D12NativeSceneVertex))
        : 0u;
    const U32 reqDynIbBytes = wantDynamicSceneGeom
        ? static_cast<U32>(activeIndicesRef.size() * sizeof(U32))
        : 0u;

    // Paket J: 600-frame low-demand hysteresis auto-shrink (> 64 MB cap && req < cap / 4 -> >= 16 MB)
    // + 600-frame zero-demand retire, keeping a >= 24 MB system-RAM warm floor so mid-club dynamic
    // bursts never thrash CreateCommittedResource (eliminates 40-64 ms DynamicVertexEnsure/IndexEnsure stalls).
    {
        constexpr U32 kShrinkCapThresholdBytes = 64u * 1024u * 1024u;
        constexpr U32 kIdleCapThresholdBytes = 24u * 1024u * 1024u;
        constexpr U32 kShrinkMaxTargetBytes = 32u * 1024u * 1024u;
        constexpr U32 kLowDemandTargetBytes = 16u * 1024u * 1024u;
        constexpr U32 kLowDemandShrinkFrames = 600u;
        constexpr U32 kDynUploadIdleRetireFrames = 600u;

        for (U32 si = 0u; si < 3u; ++si)
        {
            const U32 slotVbCap = st.directPresentVertexUploadCapBytes[si];
            if (st.directPresentVertexUpload[si] &&
                slotVbCap > kShrinkCapThresholdBytes &&
                static_cast<U64>(reqDynVbBytes) * 4ull < static_cast<U64>(slotVbCap))
            {
                ++st.vertexUploadLowDemandFrames[si];
            }
            else
            {
                st.vertexUploadLowDemandFrames[si] = 0u;
            }

            const U32 slotIbCap = st.directPresentIndexUploadCapBytes[si];
            if (st.directPresentIndexUpload[si] &&
                slotIbCap > kShrinkCapThresholdBytes &&
                static_cast<U64>(reqDynIbBytes) * 4ull < static_cast<U64>(slotIbCap))
            {
                ++st.indexUploadLowDemandFrames[si];
            }
            else
            {
                st.indexUploadLowDemandFrames[si] = 0u;
            }
        }

        const U32 curVbCap = st.directPresentVertexUploadCapBytes[slot];
        if (st.directPresentVertexUpload[slot] &&
            curVbCap > kIdleCapThresholdBytes &&
            static_cast<U64>(reqDynVbBytes) * 4ull < static_cast<U64>(curVbCap))
        {
            ++sWorldDynVbIdleFrames[slot];
        }
        else
        {
            sWorldDynVbIdleFrames[slot] = 0u;
        }
        if (reqDynVbBytes == 0u &&
            st.directPresentVertexUpload[slot] &&
            st.vertexUploadLowDemandFrames[slot] >= kLowDemandShrinkFrames &&
            sWorldDynVbIdleFrames[slot] < kDynUploadIdleRetireFrames)
        {
            NativeSceneCpuPhaseScope ensureCpu(cpuProbe, CpuPhase::DynamicVertexEnsure);
            if (ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    kLowDemandTargetBytes,
                    st.directPresentVertexUpload[slot],
                    st.directPresentVertexUploadCapBytes[slot],
                    &st.directPresentVertexMapped[slot],
                    true,
                    cpuProbe))
            {
                st.vertexUploadLowDemandFrames[slot] = 0u;
            }
        }
        else if (reqDynVbBytes == 0u &&
                 st.directPresentVertexUpload[slot] &&
                 sWorldDynVbIdleFrames[slot] >= kDynUploadIdleRetireFrames)
        {
            bool retiredVb = false;
            try
            {
                st.deferredReleaseQueue.push_back(
                    {st.directPresentVertexUpload[slot],
                     st.directPresentFenceValue + 1u,
                     static_cast<U64>(st.directPresentVertexUploadCapBytes[slot])});
                retiredVb = true;
            }
            catch (...)
            {
            }
            if (retiredVb)
            {
                if (st.directPresentVertexMapped[slot])
                {
                    st.directPresentVertexUpload[slot]->Unmap(0u, nullptr);
                    st.directPresentVertexMapped[slot] = nullptr;
                }
                st.directPresentVertexUpload[slot] = nullptr;
                st.directPresentVertexUploadCapBytes[slot] = 0u;
                sWorldDynVbIdleFrames[slot] = 0u;
                st.vertexUploadLowDemandFrames[slot] = 0u;
            }
        }

        const U32 curIbCap = st.directPresentIndexUploadCapBytes[slot];
        if (st.directPresentIndexUpload[slot] &&
            curIbCap > kIdleCapThresholdBytes &&
            static_cast<U64>(reqDynIbBytes) * 4ull < static_cast<U64>(curIbCap))
        {
            ++sWorldDynIbIdleFrames[slot];
        }
        else
        {
            sWorldDynIbIdleFrames[slot] = 0u;
        }
        if (reqDynIbBytes == 0u &&
            st.directPresentIndexUpload[slot] &&
            st.indexUploadLowDemandFrames[slot] >= kLowDemandShrinkFrames &&
            sWorldDynIbIdleFrames[slot] < kDynUploadIdleRetireFrames)
        {
            NativeSceneCpuPhaseScope ensureCpu(cpuProbe, CpuPhase::DynamicIndexEnsure);
            if (ensureDirectNativeUploadBuffer(
                    st.directPresentDevice,
                    kLowDemandTargetBytes,
                    st.directPresentIndexUpload[slot],
                    st.directPresentIndexUploadCapBytes[slot],
                    &st.directPresentIndexMapped[slot],
                    true,
                    cpuProbe))
            {
                st.indexUploadLowDemandFrames[slot] = 0u;
            }
        }
        else if (reqDynIbBytes == 0u &&
                 st.directPresentIndexUpload[slot] &&
                 sWorldDynIbIdleFrames[slot] >= kDynUploadIdleRetireFrames)
        {
            bool retiredIb = false;
            try
            {
                st.deferredReleaseQueue.push_back(
                    {st.directPresentIndexUpload[slot],
                     st.directPresentFenceValue + 1u,
                     static_cast<U64>(st.directPresentIndexUploadCapBytes[slot])});
                retiredIb = true;
            }
            catch (...)
            {
            }
            if (retiredIb)
            {
                if (st.directPresentIndexMapped[slot])
                {
                    st.directPresentIndexUpload[slot]->Unmap(0u, nullptr);
                    st.directPresentIndexMapped[slot] = nullptr;
                }
                st.directPresentIndexUpload[slot] = nullptr;
                st.directPresentIndexUploadCapBytes[slot] = 0u;
                sWorldDynIbIdleFrames[slot] = 0u;
                st.indexUploadLowDemandFrames[slot] = 0u;
            }
        }

        (void)kShrinkMaxTargetBytes;
    }
    bufferMaintenanceCpu.finish();

    if (wantDynamicSceneGeom)
    {
        constexpr U32 kMaxShrinkTargetBytes = 32u * 1024u * 1024u;
        constexpr U32 kMinLiveShrinkTargetBytes = 16u * 1024u * 1024u;
        constexpr U32 kLiveShrinkDwellFrames = 600u;
        const U32 vbBytes = reqDynVbBytes;
        const U32 ibBytes = reqDynIbBytes;
        const bool lowDemandVbShrink =
            (st.vertexUploadLowDemandFrames[slot] >= kLiveShrinkDwellFrames) && (vbBytes <= kMaxShrinkTargetBytes);
        const bool lowDemandIbShrink =
            (st.indexUploadLowDemandFrames[slot] >= kLiveShrinkDwellFrames) && (ibBytes <= kMaxShrinkTargetBytes);
        const bool allowVbShrink = lowDemandVbShrink || (sWorldDynVbIdleFrames[slot] >= kLiveShrinkDwellFrames);
        const bool allowIbShrink = lowDemandIbShrink || (sWorldDynIbIdleFrames[slot] >= kLiveShrinkDwellFrames);
        const U32 alignedVb = (std::max<U32>(vbBytes, 65536u) + 65535u) & ~65535u;
        const U32 alignedIb = (std::max<U32>(ibBytes, 65536u) + 65535u) & ~65535u;
        const U32 allocVbBytes = allowVbShrink
            ? std::max<U32>(
                  alignedVb,
                  std::min<U32>(
                      kMaxShrinkTargetBytes,
                      std::max<U32>(
                          static_cast<U32>(std::min<U64>(kMaxShrinkTargetBytes, static_cast<U64>(alignedVb) * 2ull)),
                          kMinLiveShrinkTargetBytes)))
            : vbBytes;
        const U32 allocIbBytes = allowIbShrink
            ? std::max<U32>(
                  alignedIb,
                  std::min<U32>(
                      kMaxShrinkTargetBytes,
                      std::max<U32>(
                          static_cast<U32>(std::min<U64>(kMaxShrinkTargetBytes, static_cast<U64>(alignedIb) * 2ull)),
                          kMinLiveShrinkTargetBytes)))
            : ibBytes;
        NativeSceneCpuPhaseScope ensureVbCpu(cpuProbe, CpuPhase::DynamicVertexEnsure);
        const bool vertexUploadReady = ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                allocVbBytes,
                st.directPresentVertexUpload[slot],
                st.directPresentVertexUploadCapBytes[slot],
                &st.directPresentVertexMapped[slot],
                allowVbShrink,
                cpuProbe);
        ensureVbCpu.finish();
        bool indexUploadReady = false;
        if (vertexUploadReady)
        {
            NativeSceneCpuPhaseScope ensureIbCpu(cpuProbe, CpuPhase::DynamicIndexEnsure);
            indexUploadReady = ensureDirectNativeUploadBuffer(
                st.directPresentDevice,
                allocIbBytes,
                st.directPresentIndexUpload[slot],
                st.directPresentIndexUploadCapBytes[slot],
                &st.directPresentIndexMapped[slot],
                allowIbShrink,
                cpuProbe);
        }
        if (indexUploadReady)
        {
            if (allowVbShrink)
            {
                sWorldDynVbIdleFrames[slot] = 0u;
                st.vertexUploadLowDemandFrames[slot] = 0u;
            }
            if (allowIbShrink)
            {
                sWorldDynIbIdleFrames[slot] = 0u;
                st.indexUploadLowDemandFrames[slot] = 0u;
            }
            constexpr U32 kMinParallelUploadBytes = 128u * 1024u;
            constexpr U32 kParallelUploadChunkBytes = 256u * 1024u;
            if (st.directPresentVertexMapped[slot])
            {
                NativeSceneCpuPhaseScope copyCpu(cpuProbe, CpuPhase::DynamicVertexCopy);
                if (vbBytes >= kMinParallelUploadBytes && vbBytes > kParallelUploadChunkBytes)
                {
                    auto* dstBytes = static_cast<U8*>(st.directPresentVertexMapped[slot]);
                    const auto* srcBytes = reinterpret_cast<const U8*>(activeVertsRef.data());
                    const std::size_t numChunks =
                        (static_cast<std::size_t>(vbBytes) + kParallelUploadChunkBytes - 1u) / kParallelUploadChunkBytes;
                    FiredodoD3D12MultiCorePool::instance().parallelFor(
                        numChunks, [&](std::size_t ci) noexcept {
                            const std::size_t off = ci * kParallelUploadChunkBytes;
                            const std::size_t len = std::min<std::size_t>(
                                kParallelUploadChunkBytes, static_cast<std::size_t>(vbBytes) - off);
                            std::memcpy(dstBytes + off, srcBytes + off, len);
                        }, cpuProbe);
                }
                else
                {
                    std::memcpy(st.directPresentVertexMapped[slot], activeVertsRef.data(), vbBytes);
                }
            }
            if (st.directPresentIndexMapped[slot])
            {
                NativeSceneCpuPhaseScope copyCpu(cpuProbe, CpuPhase::DynamicIndexCopy);
                if (ibBytes >= kMinParallelUploadBytes && ibBytes > kParallelUploadChunkBytes)
                {
                    auto* dstBytes = static_cast<U8*>(st.directPresentIndexMapped[slot]);
                    const auto* srcBytes = reinterpret_cast<const U8*>(activeIndicesRef.data());
                    const std::size_t numChunks =
                        (static_cast<std::size_t>(ibBytes) + kParallelUploadChunkBytes - 1u) / kParallelUploadChunkBytes;
                    FiredodoD3D12MultiCorePool::instance().parallelFor(
                        numChunks, [&](std::size_t ci) noexcept {
                            const std::size_t off = ci * kParallelUploadChunkBytes;
                            const std::size_t len = std::min<std::size_t>(
                                kParallelUploadChunkBytes, static_cast<std::size_t>(ibBytes) - off);
                            std::memcpy(dstBytes + off, srcBytes + off, len);
                        }, cpuProbe);
                }
                else
                {
                    std::memcpy(st.directPresentIndexMapped[slot], activeIndicesRef.data(), ibBytes);
                }
            }

            dynamicVbv.BufferLocation = st.directPresentVertexUpload[slot]->GetGPUVirtualAddress();
            dynamicVbv.SizeInBytes = vbBytes;
            dynamicVbv.StrideInBytes = sizeof(D3D12NativeSceneVertex);

            dynamicIbv.BufferLocation = st.directPresentIndexUpload[slot]->GetGPUVirtualAddress();
            dynamicIbv.SizeInBytes = ibBytes;
            dynamicIbv.Format = DXGI_FORMAT_R32_UINT;
            dynamicBuffersReady = true;
            perf.dynamicBytesUploaded += static_cast<U64>(vbBytes) + ibBytes;
        }
    }

    // Static arena copies use frame-local views until the post-Execute commit.
    staticArenaBatchStorage.emplace(); auto& staticArenaBatch = *staticArenaBatchStorage;
    NativeSceneCpuPhaseScope staticPrepareCpu(cpuProbe, CpuPhase::StaticArenaPrepare);
    if (!staticArenaBatch.prepare(st, activePktSlot, slot, !activeDrawsRef.empty() || !pktImpostorDraws.empty(), cpuProbe)) return false;
    staticPrepareCpu.finish();
    NativeSceneCpuPhaseScope staticRecordCpu(cpuProbe, CpuPhase::StaticArenaRecord);
    staticArenaBatch.record(cmdList, perf);
    staticRecordCpu.finish();
    staticBuffersReady = staticArenaBatch.active;
    staticVbv = staticArenaBatch.vbv;
    staticIbv = staticArenaBatch.ibv;

    return true;
    }
} // namespace firedodo_d3d12_cutover
