// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pass_opaque_and_indirect.cpp
 * @brief DirectNativePresentRecorder draw-list preparation, sort, prepass, HiZ, GTAO, sky, and opaque/indirect passes (M3f).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_present_recorder_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_internal.h"
#include "firedodo_d3d12_static_instancing_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_render_graph_internal.h"
#include "firedodo_weather_director.h"

namespace firedodo_d3d12_cutover
{
    namespace
    {
        struct RenderFrameMirrorReceiverPortalState
        {
            bool valid = false;
            bool hasVisibleReceiver = false;
            float ndcRect[4] = {-1.0f, 1.0f, -1.0f, 1.0f}; // minX, maxX, minY, maxY
        };
        RenderFrameMirrorReceiverPortalState sRenderFrameMirrorReceiverPortal{};
    } // namespace

    bool firedodoGetRenderFrameMirrorReceiverPortal(bool& outHasVisibleReceiver, float outNdcRect[4]) noexcept
    {
        outHasVisibleReceiver = sRenderFrameMirrorReceiverPortal.hasVisibleReceiver;
        if (outNdcRect)
        {
            outNdcRect[0] = sRenderFrameMirrorReceiverPortal.ndcRect[0];
            outNdcRect[1] = sRenderFrameMirrorReceiverPortal.ndcRect[1];
            outNdcRect[2] = sRenderFrameMirrorReceiverPortal.ndcRect[2];
            outNdcRect[3] = sRenderFrameMirrorReceiverPortal.ndcRect[3];
        }
        return sRenderFrameMirrorReceiverPortal.valid;
    }

    void DirectNativePresentRecorder::applyRoleUpgradeBitsetOnMainThread(const WorldSlotBitset& upgradeBits) noexcept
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
        bool anyBit = false;
        for (U64 w : upgradeBits)
        {
            if (w != 0u) { anyBit = true; break; }
        }
        if (!anyBit) return;
        WorldTexRegistryLockGuard regLock(st);
        for (std::size_t wordIdx = 0u; wordIdx < kWorldBitWords; ++wordIdx)
        {
            U64 w = upgradeBits[wordIdx];
            while (w != 0u)
            {
                unsigned long bit = 0ul;
                _BitScanForward64(&bit, w);
                w &= (w - 1ull);
                const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    const bool bindableNow = requireWorldTextureFullChannelsLocked(st, wi);
                    slotNeedsFullChannelsUpgradeBits[wi >> 6u] &= ~(U64{1} << (wi & 63u));
                    if (!bindableNow)
                    {
                        const U64 slotMask = (U64{1} << (wi & 63u));
                        if ((slotNonBc5BindableBits[wi >> 6u] & slotMask) != 0u)
                        {
                            slotNonBc5BindableBits[wi >> 6u] &= ~slotMask;
                            ++sWorldTexRoleUpgradeEpoch;
                        }
                    }
                }
            }
        }
    }

    bool DirectNativePresentRecorder::opaqueStateOrder(const OpaqueSortEntry& a, const OpaqueSortEntry& b) noexcept
    {
        if (a.sortKey != b.sortKey) return a.sortKey < b.sortKey;
        return (a.drawId != b.drawId) ? (a.drawId < b.drawId) : (a.di < b.di);
    }

    void DirectNativePresentRecorder::prepareSceneDrawListsAndSort()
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
    tDrawPrep0 = std::chrono::steady_clock::now();

    sceneBuffersReady = (dynamicBuffersReady || staticBuffersReady || gpuSkinnedBuffersReady);

    // Pre-snapshot lock-free world texture readiness & full-channels bitsets on main thread.
    // Wave D Track 3 + Wave M Track M1: Cache residency bitsets across clean frames, patch O(uploads)
    // when only texture uploads occurred on the same packet, skip non-drawn occupied slots early,
    // and cache per-slot role lookups lock-free between sWorldTexRolesMutationEpoch changes.
    struct CachedWorldTexResidencySnapshot
    {
        bool valid = false;
        U64 residencyEpoch = 0u;
        U64 snapEpoch = 0u;
        U32 worldTexCommitSerial = 0u;
        U64 worldGpuBudgetEvictionsTotal = 0u;
        U32 residentWorldTexGpuCount = 0u;
        U64 uploadedWorldTexturesCount = 0u;
        U32 packetExpectedCount = 0u;
        U32 packetConflictCount = 0u;
        U64 packetDigestSum = 0u;
        U64 packetDigestXor = 0u;
        U64 mediaKey = 0u;
        U32 mediaSlot = 0u;
        U32 mediaStagedRev = 0u;
        U32 mediaSubmittedRev = 0u;
        bool hasWorldMediaSlots = false;
        WorldSlotBitset slotPacketValidBits{};
        WorldSlotBitset slotExtentReadyBits{};
        WorldSlotBitset slotNonBc5BindableBits{};
        WorldSlotBitset slotNeedsFullChannelsUpgradeBits{};
    };
    static CachedWorldTexResidencySnapshot sCachedWorldTexResSnap{};

    slotPacketValidBits = {};
    slotExtentReadyBits = {};
    slotNonBc5BindableBits = {};
    slotNeedsFullChannelsUpgradeBits = {};
    anyBayerDitherActiveThisFrame = false;
    const auto tSnap0 = std::chrono::steady_clock::now();
    frameSnapHit = false;
    frameSnapPatch = false;
    frameSnapMiss = false;
    frameSnapScanned = 0u;
    frameSnapMatched = 0u;
    if (sceneBuffersReady || !pktImpostorJobs.empty())
    {
        WorldTexRegistryLockGuard regLock(st);
        frameWorldMediaKeySnap = st.worldMedia.key;
        frameWorldMediaSlotSnap = st.worldMedia.slot;
        frameWorldMediaRevSnap = st.worldMedia.stagedRevision;
        const U64 curResidencyEpoch = sWorldTexResidencyMutationEpoch.load(std::memory_order_acquire);
        const U32 curWorldTexCommitSerial = st.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
        const bool packetAndMediaMatch =
            recordCacheOptEnabled() &&
            sCachedWorldTexResSnap.valid &&
            activeTextureKeyPacket->expectedSlotCount > 0u &&
            sCachedWorldTexResSnap.packetExpectedCount == activeTextureKeyPacket->expectedSlotCount &&
            sCachedWorldTexResSnap.packetConflictCount == activeTextureKeyPacket->conflictSlotCount &&
            sCachedWorldTexResSnap.packetDigestSum == activeTextureKeyPacket->digestSum &&
            sCachedWorldTexResSnap.packetDigestXor == activeTextureKeyPacket->digestXor &&
            sCachedWorldTexResSnap.mediaKey == st.worldMedia.key &&
            sCachedWorldTexResSnap.mediaSlot == st.worldMedia.slot &&
            sCachedWorldTexResSnap.mediaStagedRev == st.worldMedia.stagedRevision &&
            sCachedWorldTexResSnap.mediaSubmittedRev == st.worldMedia.submittedRevision &&
            sCachedWorldTexResSnap.hasWorldMediaSlots == st.hasWorldMediaSlots &&
            sCachedWorldTexResSnap.snapEpoch != 0u;
        const bool baseWorldTexSnapMatches =
            packetAndMediaMatch &&
            sCachedWorldTexResSnap.residencyEpoch == curResidencyEpoch &&
            sCachedWorldTexResSnap.worldTexCommitSerial == curWorldTexCommitSerial &&
            sCachedWorldTexResSnap.worldGpuBudgetEvictionsTotal == st.worldGpuBudgetEvictionsTotal &&
            sCachedWorldTexResSnap.residentWorldTexGpuCount == st.residentWorldTexGpuCount &&
            sCachedWorldTexResSnap.uploadedWorldTexturesCount == st.uploadedWorldTexturesCount;
        std::array<U32, kMaxWorldTexDirtyResidencySlots> dirtySlots{};
        U32 dirtyCount = 0u;
        bool dirtyOverflow = false;
        bool canPatchWorldTexSnap = false;
        if (!baseWorldTexSnapMatches && packetAndMediaMatch)
        {
            drainWorldTexDirtyResidencySlots(dirtySlots, dirtyCount, dirtyOverflow);
            canPatchWorldTexSnap = !dirtyOverflow;
        }

        auto refreshRoleCacheEpoch = [&]() noexcept {
            const U64 curRolesMutEpoch = sWorldTexRolesMutationEpoch.load(std::memory_order_acquire);
            if (sWorldTexRoleCacheEpoch == 0u || sWorldTexRoleCacheMutationEpoch != curRolesMutEpoch)
            {
                if (++sWorldTexRoleCacheEpoch == 0u)
                {
                    sWorldTexRoleCacheStamp.fill(0u);
                    sWorldTexRoleCacheEpoch = 1u;
                }
                sWorldTexRoleCacheMutationEpoch = curRolesMutEpoch;
            }
        };

        if (baseWorldTexSnapMatches && recordedWorldTexUploadCount == 0u)
        {
            frameSnapHit = true;
            curWorldTexSnapEpoch = sCachedWorldTexResSnap.snapEpoch;
            slotPacketValidBits = sCachedWorldTexResSnap.slotPacketValidBits;
            slotExtentReadyBits = sCachedWorldTexResSnap.slotExtentReadyBits;
            slotNonBc5BindableBits = sCachedWorldTexResSnap.slotNonBc5BindableBits;
            slotNeedsFullChannelsUpgradeBits = sCachedWorldTexResSnap.slotNeedsFullChannelsUpgradeBits;
        }
        else if ((baseWorldTexSnapMatches && recordedWorldTexUploadCount > 0u) || canPatchWorldTexSnap)
        {
            frameSnapPatch = true;
            curWorldTexSnapEpoch = sCachedWorldTexResSnap.snapEpoch;
            slotPacketValidBits = sCachedWorldTexResSnap.slotPacketValidBits;
            slotExtentReadyBits = sCachedWorldTexResSnap.slotExtentReadyBits;
            slotNonBc5BindableBits = sCachedWorldTexResSnap.slotNonBc5BindableBits;
            slotNeedsFullChannelsUpgradeBits = sCachedWorldTexResSnap.slotNeedsFullChannelsUpgradeBits;
            refreshRoleCacheEpoch();
            std::unique_lock<std::mutex> rolesLock(sWorldTexRolesMutex, std::defer_lock);
            bool rolesMapEmptyCached = false;
            bool rolesMapEmptyKnown = false;
            auto evalAndApplySlot = [&](U32 wi) noexcept {
                if (wi >= kDirectNativeWorldTexSlotCount) return;
                ++frameSnapScanned;
                clearWorldSlotBit(slotPacketValidBits, wi);
                clearWorldSlotBit(slotExtentReadyBits, wi);
                clearWorldSlotBit(slotNonBc5BindableBits, wi);
                clearWorldSlotBit(slotNeedsFullChannelsUpgradeBits, wi);
                sFrameWorldTexKeySnap[wi] = 0u;
                sFrameWorldTexResSnap[wi] = 0u;
                sFrameWorldTexSnapStamp[wi] = 0u;
                const U64 expectedKey = activeTextureKeyPacket->expectedKeys[wi];
                if (expectedKey == 0u) return;
                const U64 key = st.directPresentWorldTexKey[wi];
                if (key != expectedKey) return;
                if ((activeTextureKeyPacket->conflicts[wi >> 6u] & (U64{1u} << (wi & 63u))) != 0u) return;
                if (st.hasWorldMediaSlots && st.worldMediaSlots[wi] && !worldMediaOwnsSlot(st, wi)) return;
                ++frameSnapMatched;
                sFrameWorldTexKeySnap[wi] = key;
                sFrameWorldTexResSnap[wi] =
                    reinterpret_cast<std::uintptr_t>(st.directPresentWorldTexD3D12[wi]);
                sFrameWorldTexSnapStamp[wi] = curWorldTexSnapEpoch;
                setWorldSlotBit(slotPacketValidBits, wi);
                if (st.directPresentWorldTexSubmittedExtent[wi] != 0u || wasWorldTexUploadRecorded(wi))
                {
                    setWorldSlotBit(slotExtentReadyBits, wi);
                }
                const bool gpuBc5 =
                    st.directPresentWorldTexD3D12[wi] &&
                    testWorldSlotBit(sWorldTexGpuIsBc5Bits, wi);
                const bool stagedBc5 =
                    st.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM;
                if (!gpuBc5 && !stagedBc5)
                {
                    setWorldSlotBit(slotNonBc5BindableBits, wi);
                }
                bool isFullChannelsRole = false;
                if (sWorldTexRoleCacheStamp[wi] == sWorldTexRoleCacheEpoch &&
                    sWorldTexRoleCacheKey[wi] == key)
                {
                    isFullChannelsRole = testWorldSlotBit(sWorldTexRoleCacheFullChannelsBits, wi);
                }
                else
                {
                    if (!rolesLock.owns_lock())
                    {
                        rolesLock.lock();
                    }
                    if (!rolesMapEmptyKnown)
                    {
                        rolesMapEmptyCached = sWorldTexRoles.empty();
                        rolesMapEmptyKnown = true;
                    }
                    if (!rolesMapEmptyCached)
                    {
                        const auto itRole = sWorldTexRoles.find(key);
                        isFullChannelsRole =
                            (itRole != sWorldTexRoles.end() && itRole->second.role == WorldTexRole::FullChannelsRequired);
                    }
                    sWorldTexRoleCacheKey[wi] = key;
                    sWorldTexRoleCacheStamp[wi] = sWorldTexRoleCacheEpoch;
                    if (isFullChannelsRole)
                    {
                        setWorldSlotBit(sWorldTexRoleCacheFullChannelsBits, wi);
                    }
                    else
                    {
                        clearWorldSlotBit(sWorldTexRoleCacheFullChannelsBits, wi);
                    }
                }
                if (!isFullChannelsRole)
                {
                    setWorldSlotBit(slotNeedsFullChannelsUpgradeBits, wi);
                }
            };
            for (U32 di = 0u; di < dirtyCount; ++di)
            {
                evalAndApplySlot(dirtySlots[di]);
            }
            for (U32 ui = 0u; ui < recordedWorldTexUploadCount; ++ui)
            {
                const U32 uSlot = recordedWorldTexUploads[ui].slot;
                evalAndApplySlot(uSlot);
                recordWorldTexDirtyResidencySlot(uSlot);
            }
            sCachedWorldTexResSnap.valid = true;
            sCachedWorldTexResSnap.residencyEpoch = curResidencyEpoch;
            sCachedWorldTexResSnap.snapEpoch = curWorldTexSnapEpoch;
            sCachedWorldTexResSnap.worldTexCommitSerial = curWorldTexCommitSerial;
            sCachedWorldTexResSnap.worldGpuBudgetEvictionsTotal = st.worldGpuBudgetEvictionsTotal;
            sCachedWorldTexResSnap.residentWorldTexGpuCount = st.residentWorldTexGpuCount;
            sCachedWorldTexResSnap.uploadedWorldTexturesCount = st.uploadedWorldTexturesCount;
            sCachedWorldTexResSnap.slotPacketValidBits = slotPacketValidBits;
            sCachedWorldTexResSnap.slotExtentReadyBits = slotExtentReadyBits;
            sCachedWorldTexResSnap.slotNonBc5BindableBits = slotNonBc5BindableBits;
            sCachedWorldTexResSnap.slotNeedsFullChannelsUpgradeBits = slotNeedsFullChannelsUpgradeBits;
        }
        else
        {
            frameSnapMiss = true;
            clearWorldTexDirtyResidencySlots();
            if (++sFrameWorldTexSnapEpoch == 0u)
            {
                sFrameWorldTexSnapStamp.fill(0u);
                sFrameWorldTexSnapEpoch = 1u;
            }
            curWorldTexSnapEpoch = sFrameWorldTexSnapEpoch;

            if (activeTextureKeyPacket->expectedSlotCount > 0u)
            {
                refreshRoleCacheEpoch();
                std::unique_lock<std::mutex> rolesLock(sWorldTexRolesMutex, std::defer_lock);
                bool rolesMapEmptyCached = false;
                bool rolesMapEmptyKnown = false;
                auto evalSlotOnMiss = [&](U32 wi) noexcept {
                    ++frameSnapScanned;
                    const U64 expectedKey = activeTextureKeyPacket->expectedKeys[wi];
                    if (expectedKey == 0u) return;
                    const U64 key = st.directPresentWorldTexKey[wi];
                    if (key != expectedKey) return;
                    if ((activeTextureKeyPacket->conflicts[wi >> 6u] & (U64{1u} << (wi & 63u))) != 0u) return;
                    if (st.hasWorldMediaSlots && st.worldMediaSlots[wi] && !worldMediaOwnsSlot(st, wi)) return;
                    ++frameSnapMatched;
                    sFrameWorldTexKeySnap[wi] = key;
                    sFrameWorldTexResSnap[wi] =
                        reinterpret_cast<std::uintptr_t>(st.directPresentWorldTexD3D12[wi]);
                    sFrameWorldTexSnapStamp[wi] = curWorldTexSnapEpoch;
                    setWorldSlotBit(slotPacketValidBits, wi);
                    if (st.directPresentWorldTexSubmittedExtent[wi] != 0u || wasWorldTexUploadRecorded(wi))
                    {
                        setWorldSlotBit(slotExtentReadyBits, wi);
                    }
                    const bool gpuBc5 =
                        st.directPresentWorldTexD3D12[wi] &&
                        testWorldSlotBit(sWorldTexGpuIsBc5Bits, wi);
                    const bool stagedBc5 =
                        st.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM;
                    if (!gpuBc5 && !stagedBc5)
                    {
                        setWorldSlotBit(slotNonBc5BindableBits, wi);
                    }
                    bool isFullChannelsRole = false;
                    if (sWorldTexRoleCacheStamp[wi] == sWorldTexRoleCacheEpoch &&
                        sWorldTexRoleCacheKey[wi] == key)
                    {
                        isFullChannelsRole = testWorldSlotBit(sWorldTexRoleCacheFullChannelsBits, wi);
                    }
                    else
                    {
                        if (!rolesLock.owns_lock())
                        {
                            rolesLock.lock();
                        }
                        if (!rolesMapEmptyKnown)
                        {
                            rolesMapEmptyCached = sWorldTexRoles.empty();
                            rolesMapEmptyKnown = true;
                        }
                        if (!rolesMapEmptyCached)
                        {
                            const auto itRole = sWorldTexRoles.find(key);
                            isFullChannelsRole =
                                (itRole != sWorldTexRoles.end() && itRole->second.role == WorldTexRole::FullChannelsRequired);
                        }
                        sWorldTexRoleCacheKey[wi] = key;
                        sWorldTexRoleCacheStamp[wi] = sWorldTexRoleCacheEpoch;
                        if (isFullChannelsRole)
                        {
                            setWorldSlotBit(sWorldTexRoleCacheFullChannelsBits, wi);
                        }
                        else
                        {
                            clearWorldSlotBit(sWorldTexRoleCacheFullChannelsBits, wi);
                        }
                    }
                    if (!isFullChannelsRole)
                    {
                        setWorldSlotBit(slotNeedsFullChannelsUpgradeBits, wi);
                    }
                };
                if (activeTextureKeyPacket->activeSlotsComplete)
                {
                    for (U32 wi : activeTextureKeyPacket->activeSlots)
                    {
                        if (wi >= kDirectNativeWorldTexSlotCount) continue;
                        if ((st.occupiedWorldTexSlotBits[wi >> 6u] & (U64{1u} << (wi & 63u))) == 0u) continue;
                        evalSlotOnMiss(wi);
                    }
                }
                else
                {
                    for (std::size_t occWordIdx = 0u; occWordIdx < st.occupiedWorldTexSlotBits.size(); ++occWordIdx)
                    {
                        U64 occWord = st.occupiedWorldTexSlotBits[occWordIdx];
                        while (occWord != 0u)
                        {
                            unsigned long occBit = 0ul;
                            _BitScanForward64(&occBit, occWord);
                            occWord &= (occWord - 1ull);
                            const U32 wi = static_cast<U32>(occWordIdx * 64u + occBit);
                            if (wi >= kDirectNativeWorldTexSlotCount) continue;
                            evalSlotOnMiss(wi);
                        }
                    }
                }
            }
            if (recordedWorldTexUploadCount == 0u && activeTextureKeyPacket->expectedSlotCount > 0u)
            {
                sCachedWorldTexResSnap.valid = true;
                sCachedWorldTexResSnap.residencyEpoch = curResidencyEpoch;
                sCachedWorldTexResSnap.snapEpoch = curWorldTexSnapEpoch;
                sCachedWorldTexResSnap.worldTexCommitSerial = curWorldTexCommitSerial;
                sCachedWorldTexResSnap.worldGpuBudgetEvictionsTotal = st.worldGpuBudgetEvictionsTotal;
                sCachedWorldTexResSnap.residentWorldTexGpuCount = st.residentWorldTexGpuCount;
                sCachedWorldTexResSnap.uploadedWorldTexturesCount = st.uploadedWorldTexturesCount;
                sCachedWorldTexResSnap.packetExpectedCount = activeTextureKeyPacket->expectedSlotCount;
                sCachedWorldTexResSnap.packetConflictCount = activeTextureKeyPacket->conflictSlotCount;
                sCachedWorldTexResSnap.packetDigestSum = activeTextureKeyPacket->digestSum;
                sCachedWorldTexResSnap.packetDigestXor = activeTextureKeyPacket->digestXor;
                sCachedWorldTexResSnap.mediaKey = st.worldMedia.key;
                sCachedWorldTexResSnap.mediaSlot = st.worldMedia.slot;
                sCachedWorldTexResSnap.mediaStagedRev = st.worldMedia.stagedRevision;
                sCachedWorldTexResSnap.mediaSubmittedRev = st.worldMedia.submittedRevision;
                sCachedWorldTexResSnap.hasWorldMediaSlots = st.hasWorldMediaSlots;
                sCachedWorldTexResSnap.slotPacketValidBits = slotPacketValidBits;
                sCachedWorldTexResSnap.slotExtentReadyBits = slotExtentReadyBits;
                sCachedWorldTexResSnap.slotNonBc5BindableBits = slotNonBc5BindableBits;
                sCachedWorldTexResSnap.slotNeedsFullChannelsUpgradeBits = slotNeedsFullChannelsUpgradeBits;
            }
            else
            {
                sCachedWorldTexResSnap.valid = false;
            }
        }
    }
    else
    {
        if (++sFrameWorldTexSnapEpoch == 0u)
        {
            sFrameWorldTexSnapStamp.fill(0u);
            sFrameWorldTexSnapEpoch = 1u;
            sCachedWorldTexResSnap.valid = false;
        }
        curWorldTexSnapEpoch = sFrameWorldTexSnapEpoch;
    }
    frameSnapMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tSnap0).count();
    sP23CoreDiag.worldTexGetDescCallsLastFrame.store(0u, std::memory_order_relaxed);
    sP23CoreDiag.worldTexBc5BitsetActive.store(1u, std::memory_order_relaxed);

    sStaticOpaqueShadowDraws.clear();
    sDynamicOpaqueShadowDraws.clear();
    sStaticMaskedShadowDraws.clear();
    sDynamicMaskedShadowDraws.clear();
    for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
    {
        sStaticOpaqueShadowByCascade[ci].clear();
        sDynamicOpaqueShadowByCascade[ci].clear();
        sStaticMaskedShadowByCascade[ci].clear();
        sDynamicMaskedShadowByCascade[ci].clear();
    }
    sDrawCsmCascadeMask.clear();
    sDrawEffectiveDynamicShadow.clear();
    sDrawShadowMapsWithout.clear();
    sSortedOpaqueDraws.clear();
    sMirrorOnlyOpaqueDraws.clear();
    sWaterDrawIndices.clear();
    sWaterExclusionDrawIndices.clear();
    sSortedAlphaDraws.clear();
    sMirrorOnlyAlphaDraws.clear();
    sFurShellUpsampleDraws.clear();
    furFluffActiveThisFrame =
        pktSettings.renderFurFluffEnhancement && (pktSettings.furFluffStrength() > 1e-3f);
    furShellUpsampleStagedThisFrame = false;
    furFlaggedDrawsThisFrame = 0u;
    furSkipNoColThisFrame = 0u;
    furSkipGateThisFrame = 0u;
    furSkipFarThisFrame = 0u;
    fur3DCollapsedDrawsThisFrame = 0u;
    fur3DShellInstancesThisFrame = 0u;
    furAlphaDrawsThisFrame = 0u;
    furPpllDrawsThisFrame = 0u;

    opaqueDrawsAlreadySorted = false;
    anyTexMatrixDrawsThisFrame = false;

    foldOpaqueMapOrder =
        pbrOpaqueMapOrderEnabled() && st.directPresentWorldStarted && usingPrimarySceneDraws;
    foldAlphaGroupOrder = alphaGroupOrderTrialEnabled();
    rankedOpaqueDrawCount = 0u;
    rankedAlphaDrawCount = 0u;
    hasPrecomputedStaticOpaqueCsmHash = false;
    precomputedOpaqueStaticCount = {};
    precomputedStaticOpaqueSum = {};
    precomputedStaticOpaqueXor = {};
    hasPrecomputedDxrStaticDigest = false;
    precomputedDxrStaticMaterialDigest = 0u;
    precomputedDxrStaticCandCount = 0u;
    csmGpuDigest = {};
    csmIndEngine.resetFrameDispatchState();
    gpuCsmIndirectWant = firedodo_d3d12_csm_indirect::canWantGpuCsmIndirect(
        ng, zeroGlStartupOrDisconnected, csmShadowDetailEnabled,
        st.directPresentShadowDepthD3D12 != nullptr && st.directPresentShadowPso != nullptr,
        st.directPresentShadowAlphaMaskPso != nullptr, bindlessSceneTrialEnabled(),
        executeIndirectTrialEnabled(), staticCsmIndirectEnabled(), staticCsmIndirectProfilingEnabled());
    gpuCsmIndirectActiveThisFrame = false;

    const bool bindlessSceneReadyForW6 =
        !zeroGlStartupOrDisconnected &&
        bindlessSceneTrialEnabled() &&
        ng.bindlessHardwareSupported &&
        !ng.bindlessPipelineInitFailed &&
        ng.bindlessSamplerHeap != nullptr &&
        ng.bindlessSceneRootSig != nullptr &&
        ng.bindlessAlphaMaskZeroWritePso != nullptr &&
        ng.bindlessAlphaMaskDepthWritePso != nullptr &&
        ng.bindlessPrepassOpaquePso != nullptr &&
        ng.bindlessPrepassMaskPso != nullptr;
    hashedHairAlphaActiveThisFrame =
        bindlessSceneReadyForW6 &&
        firedodoEvaluateHashedHairAlphaActive(
            hashedHairAlphaTrialEnabled(),
            nativeTaaActiveThisFrame,
            dlssPreparedThisFrame ? pktSettings.renderDlssMode : 0u,
            dlssPreparedThisFrame && pktSettings.renderDlssRayReconstruction);
    furShellUpsampleActiveThisFrame =
        bindlessSceneReadyForW6 &&
        ng.bindlessPrepassFurShellPso != nullptr &&
        ng.bindlessLitFurShellZeroWritePso != nullptr &&
        ng.bindlessLitFurShellDepthWritePso != nullptr &&
        firedodo_d3d12_fur_shell_class::evaluateFurShellUpsampleActive(
            pktSettings.renderFurFluffEnhancement && (pktSettings.furFluffStrength() > 1e-3f),
            pktSettings.renderFurShellUpsample,
            nativeTaaActiveThisFrame,
            dlssPreparedThisFrame ? pktSettings.renderDlssMode : 0u,
            dlssPreparedThisFrame && pktSettings.renderDlssRayReconstruction);
    const bool wantGlobalWboit = wboitTrialEnabled();
    const bool wantRiggedAlphaWboit = !wantGlobalWboit && riggedAlphaWboitEnabled();
    const bool wboitTargetsReady =
        bindlessSceneReadyForW6 &&
        hdrWorldColor &&
        (wantGlobalWboit || wantRiggedAlphaWboit) &&
        ng.bindlessWboitPso != nullptr &&
        st.directPresentWorldHdrD3D12 != nullptr &&
        st.directPresentDepthD3D12 != nullptr &&
        ensureDirectNativeWboitReadyLocked(st, renderW, renderH, slot);
    wboitActiveThisFrame = wantGlobalWboit && wboitTargetsReady;
    riggedAlphaWboitActiveThisFrame = wantRiggedAlphaWboit && wboitTargetsReady;
    const bool wantExactRiggedOit =
        riggedAlphaWboitActiveThisFrame &&
        exactRiggedOitEnabled() &&
        ng.bindlessRiggedPpllPso != nullptr;
    exactRiggedOitActiveThisFrame =
        wantExactRiggedOit &&
        ensureDirectNativePpllOitReadyLocked(st, renderW, renderH, slot);
    if (auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]))
    {
        mappedCb->mipFeedbackParams[2] = exactRiggedOitActiveThisFrame
            ? (srvFrameDescriptorBase + kUnifiedPostPassesBase + kUnifiedPpllOitOffset)
            : 0u;
        mappedCb->mipFeedbackParams[3] = exactRiggedOitActiveThisFrame
            ? ng.ppllMaxNodes
            : 0u;
    }
    hasNonWboitAlphaDrawsThisFrame = false;

    if (sceneBuffersReady)
    {
        const std::size_t totalDraws = activeDrawsRef.size();
        const bool denseClubShadowScene = (totalDraws >= 1200u);
        const bool wantParallelDxrStaticDigest =
            staticBuffersReady &&
            usingPrimarySceneDraws &&
            st.staticArenaUploadedGen == pktStaticArenaGeneration &&
            st.directPresentWorldStarted &&
            FiredodoRenderBridge::getInstance().isDXREnabled();
        const double dxrCamOxD = std::isfinite(pktCamOrigin[0]) ? static_cast<double>(pktCamOrigin[0]) : 0.0;
        const double dxrCamOyD = std::isfinite(pktCamOrigin[1]) ? static_cast<double>(pktCamOrigin[1]) : 0.0;
        const double dxrCamOzD = std::isfinite(pktCamOrigin[2]) ? static_cast<double>(pktCamOrigin[2]) : 0.0;
        sStaticOpaqueShadowDraws.reserve(totalDraws);
        sDynamicOpaqueShadowDraws.reserve(totalDraws / 2u + 16u);
        sStaticMaskedShadowDraws.reserve(totalDraws / 4u + 16u);
        sDynamicMaskedShadowDraws.reserve(totalDraws / 8u + 16u);
        for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
        {
            sStaticOpaqueShadowByCascade[ci].reserve(totalDraws / 4u + 16u);
        }
        sDrawCsmCascadeMask.assign(totalDraws, 0u);
        U8* const csmCascadeMaskPtr = sDrawCsmCascadeMask.data();
        const bool csmShadowTargetsReady =
            csmShadowDetailEnabled &&
            st.directPresentShadowDepthD3D12 != nullptr &&
            st.directPresentShadowPso != nullptr;
        const bool projShadowTargetsReady =
            (activeProjectorShadowCount > 0u) &&
            nextGenState().projectorShadowDepthD3D12 != nullptr &&
            nextGenState().projectorShadowDsvHeap != nullptr &&
            st.directPresentShadowPso != nullptr;
        const bool shadowsActive = csmShadowTargetsReady || projShadowTargetsReady;
        if (shadowsActive)
        {
            sStaticCasterMotionTracker.prepareFrame(
                activeDrawsRef,
                pktCamOrigin,
                pktStaticArenaGeneration,
                sDrawEffectiveDynamicShadow,
                sDrawShadowMapsWithout);
        }
        else
        {
            sDrawEffectiveDynamicShadow.clear();
            sDrawShadowMapsWithout.clear();
        }
        const U8* const drawEffectiveDynamicPtr =
            !sDrawEffectiveDynamicShadow.empty() ? sDrawEffectiveDynamicShadow.data() : nullptr;
        const std::size_t drawEffectiveDynamicCount = sDrawEffectiveDynamicShadow.size();
        const U8* const drawShadowMapsWithoutPtr =
            !sDrawShadowMapsWithout.empty() ? sDrawShadowMapsWithout.data() : nullptr;
        const std::size_t drawShadowMapsWithoutCount = sDrawShadowMapsWithout.size();
        sSortedOpaqueDraws.reserve(totalDraws);
        sWaterDrawIndices.reserve(8u);
        sSortedAlphaDraws.reserve(totalDraws / 4u + 16u);
        const std::size_t staticMaxIdxCount = static_cast<std::size_t>(staticArenaBatch.plannedIndices);
        const std::size_t dynamicMaxIdxCount = activeIndicesRef.size();
        const std::size_t gpuRiggedMaxIdxCount = static_cast<std::size_t>(gpuSkinBatch.totalRiggedIndices);
        const std::size_t gpuSkinnedMaxVertCount = static_cast<std::size_t>(gpuSkinBatch.totalSkinnedOutVerts);
        const U64 curFrameForEvict = activeViewerFrameCount64();
        std::array<float, kDirectNativeCsmCascadeCount> csmProjScales{};
        if (csmShadowTargetsReady)
        {
            for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
            {
                const auto& cm = st.csmViewProj[ci];
                csmProjScales[ci] = std::sqrt(cm[0] * cm[0] + cm[1] * cm[1] + cm[2] * cm[2]);
            }
        }
        const auto& outerShadowViewProj = st.csmViewProj[3];
        const float shadowProjScale = csmShadowTargetsReady
            ? std::sqrt(
                  outerShadowViewProj[0] * outerShadowViewProj[0] +
                  outerShadowViewProj[1] * outerShadowViewProj[1] +
                  outerShadowViewProj[2] * outerShadowViewProj[2])
            : 0.0f;
        const float invShadowProjScale = (shadowProjScale > 1e-6f) ? (1.0f / shadowProjScale) : 0.0f;
        const auto& vp = pktViewProjMatrix;
        const float wRowNormSq = vp[12] * vp[12] + vp[13] * vp[13] + vp[14] * vp[14];
        const bool hasValidFrustumPlanes = (wRowNormSq > 0.25f && wRowNormSq < 4.0f);
        const float frAbsW[3] = {
            std::fabs(vp[12]),
            std::fabs(vp[13]),
            std::fabs(vp[14])};
        const float frAbsLeft[3] = {
            std::fabs(vp[12] + vp[0]),
            std::fabs(vp[13] + vp[1]),
            std::fabs(vp[14] + vp[2])};
        const float frAbsRight[3] = {
            std::fabs(vp[12] - vp[0]),
            std::fabs(vp[13] - vp[1]),
            std::fabs(vp[14] - vp[2])};
        const float frAbsBottom[3] = {
            std::fabs(vp[12] + vp[4]),
            std::fabs(vp[13] + vp[5]),
            std::fabs(vp[14] + vp[6])};
        const float frAbsTop[3] = {
            std::fabs(vp[12] - vp[4]),
            std::fabs(vp[13] - vp[5]),
            std::fabs(vp[14] - vp[6])};

        const auto& mirVpMat = pktPlanarMirrorVp;
        const float mirWRowNormSq =
            mirVpMat[12] * mirVpMat[12] + mirVpMat[13] * mirVpMat[13] + mirVpMat[14] * mirVpMat[14];
        const bool hasValidMirrorFrustumPlanes =
            planarMirrorTargetsReadyThisFrame && (mirWRowNormSq > 0.25f && mirWRowNormSq < 4.0f);
        const float mirFrAbsW[3] = {
            std::fabs(mirVpMat[12]),
            std::fabs(mirVpMat[13]),
            std::fabs(mirVpMat[14])};
        const float mirFrAbsLeft[3] = {
            std::fabs(mirVpMat[12] + mirVpMat[0]),
            std::fabs(mirVpMat[13] + mirVpMat[1]),
            std::fabs(mirVpMat[14] + mirVpMat[2])};
        const float mirFrAbsRight[3] = {
            std::fabs(mirVpMat[12] - mirVpMat[0]),
            std::fabs(mirVpMat[13] - mirVpMat[1]),
            std::fabs(mirVpMat[14] - mirVpMat[2])};
        const float mirFrAbsBottom[3] = {
            std::fabs(mirVpMat[12] + mirVpMat[4]),
            std::fabs(mirVpMat[13] + mirVpMat[5]),
            std::fabs(mirVpMat[14] + mirVpMat[6])};
        const float mirFrAbsTop[3] = {
            std::fabs(mirVpMat[12] - mirVpMat[4]),
            std::fabs(mirVpMat[13] - mirVpMat[5]),
            std::fabs(mirVpMat[14] - mirVpMat[6])};
        const float mirPlaneNx = std::isfinite(pktPlanarMirrorPlane[0]) ? pktPlanarMirrorPlane[0] : 0.0f;
        const float mirPlaneNy = std::isfinite(pktPlanarMirrorPlane[1]) ? pktPlanarMirrorPlane[1] : 0.0f;
        const float mirPlaneNz = std::isfinite(pktPlanarMirrorPlane[2]) ? pktPlanarMirrorPlane[2] : 1.0f;
        const float mirPlaneDWorld = std::isfinite(pktPlanarMirrorPlane[3]) ? pktPlanarMirrorPlane[3] : 0.0f;
        const float mirPlaneDCamRel =
            mirPlaneDWorld +
            mirPlaneNx * (std::isfinite(pktCamOrigin[0]) ? pktCamOrigin[0] : 0.0f) +
            mirPlaneNy * (std::isfinite(pktCamOrigin[1]) ? pktCamOrigin[1] : 0.0f) +
            mirPlaneNz * (std::isfinite(pktCamOrigin[2]) ? pktCamOrigin[2] : 0.0f);
        const bool hasValidMirrorPlane =
            planarMirrorTargetsReadyThisFrame &&
            ((mirPlaneNx * mirPlaneNx + mirPlaneNy * mirPlaneNy + mirPlaneNz * mirPlaneNz) > 0.25f);
        const float mirAbsN[3] = {
            std::fabs(mirPlaneNx),
            std::fabs(mirPlaneNy),
            std::fabs(mirPlaneNz)};

        struct ClassifyChunkOut
        {
            std::vector<U32> staticOpaqueShadow;
            std::vector<U32> dynamicOpaqueShadow;
            std::vector<U32> staticMaskedShadow;
            std::vector<U32> dynamicMaskedShadow;
            std::array<std::vector<U32>, kDirectNativeCsmCascadeCount> staticOpaqueShadowByCascade;
            std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> csmOpaqueStaticCount{};
            std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> staticOpaqueCastersSum{};
            std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> staticOpaqueCastersXor{};
            U64 dxrStaticDigestSum = 0u;
            U64 dxrStaticDigestXor = 0u;
            U64 dxrStaticCandCount = 0u;
            firedodo_d3d12_csm_indirect::CsmStaticCandidateDigest csmGpuDigest{};
            std::vector<OpaqueSortEntry> opaqueDraws;
            std::vector<OpaqueSortEntry> mirrorOnlyOpaqueDraws;
            std::vector<U32> waterDraws;
            std::vector<U32> waterExclusionDraws;
            std::vector<AlphaSortEntry> alphaDraws;
            std::vector<AlphaSortEntry> mirrorOnlyAlphaDraws;
            std::vector<DirectNativePresentTlsState::FurShellUpsampleEntry> furShellUpsampleDraws;
            WorldSlotBitset touchedSlots{};
            WorldSlotBitset roleUpgradeSlots{};
            U32 shadowCulledCount = 0u;
            U32 textureKeyRejectChecks = 0u;
            U32 furFlaggedDraws = 0u;
            U32 furSkipNoCol = 0u;
            U32 furSkipGate = 0u;
            U32 furSkipFar = 0u;
            std::size_t rankedOpaqueCount = 0u;
            std::size_t rankedAlphaCount = 0u;
            bool hasBayerDitherDraws = false;
            bool hasTexMatrixDraws = false;
            bool hasNonWboitAlphaDraws = false;

            void clear() noexcept
            {
                staticOpaqueShadow.clear();
                dynamicOpaqueShadow.clear();
                staticMaskedShadow.clear();
                dynamicMaskedShadow.clear();
                for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                {
                    staticOpaqueShadowByCascade[ci].clear();
                }
                csmOpaqueStaticCount.fill(0u);
                staticOpaqueCastersSum.fill(0u);
                staticOpaqueCastersXor.fill(0u);
                dxrStaticDigestSum = 0u;
                dxrStaticDigestXor = 0u;
                dxrStaticCandCount = 0u;
                csmGpuDigest.clear();
                opaqueDraws.clear();
                mirrorOnlyOpaqueDraws.clear();
                waterDraws.clear();
                waterExclusionDraws.clear();
                alphaDraws.clear();
                mirrorOnlyAlphaDraws.clear();
                furShellUpsampleDraws.clear();
                touchedSlots.fill(0u);
                roleUpgradeSlots.fill(0u);
                shadowCulledCount = 0u;
                textureKeyRejectChecks = 0u;
                furFlaggedDraws = 0u;
                furSkipNoCol = 0u;
                furSkipGate = 0u;
                furSkipFar = 0u;
                rankedOpaqueCount = 0u;
                rankedAlphaCount = 0u;
                hasBayerDitherDraws = false;
                hasTexMatrixDraws = false;
                hasNonWboitAlphaDraws = false;
            }
        };

        auto classifyDrawRange = [&](std::size_t dBeg, std::size_t dEnd, ClassifyChunkOut& out) noexcept {
            auto splitmix64Local = [](U64 x) noexcept -> U64 {
                x += 0x9E3779B97F4A7C15ull;
                x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
                x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
                return x ^ (x >> 31u);
            };
            auto mixHash64Local = [](U64 h, U64 v) noexcept -> U64 {
                h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
                return h;
            };
            auto fBits32Local = [](float fv) noexcept -> U32 {
                U32 b = 0u;
                std::memcpy(&b, &fv, sizeof(b));
                return (b == 0x80000000u) ? 0u : b;
            };
            auto resolveDxrSlotPureLocal = [&](U32 slotVal, U32 fallbackSlot, bool fullChannels) noexcept -> U32 {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotVal);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    if (!testWorldSlotBit(slotPacketValidBits, wi)) return fallbackSlot;
                    if ((!fullChannels || testWorldSlotBit(slotNonBc5BindableBits, wi)) &&
                        testWorldSlotBit(slotExtentReadyBits, wi))
                    {
                        return slotVal;
                    }
                    return fallbackSlot;
                }
                if (slotVal < kDirectNativeWorldTexBaseSlot && slotVal != 4u && slotVal != 5u)
                {
                    return slotVal;
                }
                return fallbackSlot;
            };
            auto computeDrawCsmCascadeMaskLocal = [&](const D3D12NativeMeshDrawItem& draw) noexcept -> U8 {
                const bool isRigged =
                    ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u) ||
                    (draw.riggedAvatarId != 0u) ||
                    draw.hasRiggedSortAnchor ||
                    ((draw.materialFlags & 128u) != 0u);
                // R79 (B1): Allow rigged avatars into C0+C1 even in dense clubs (small accessories filtered in C1).
                const U32 maxCascade = isRigged
                    ? 2u
                    : kDirectNativeCsmCascadeCount;
                if (!draw.useStaticArena && !draw.hasLocalCenter && !isRigged)
                {
                    return 0x0Fu;
                }
                const auto& wm = draw.worldMatrixCamRel;
                float mcx = wm[3];
                float mcy = wm[7];
                float mcz = wm[11];
                if (isRigged && !draw.hasLocalCenter && draw.hasRiggedSortAnchor)
                {
                    mcx = draw.riggedSortAnchorCamRel[0];
                    mcy = draw.riggedSortAnchorCamRel[1];
                    mcz = draw.riggedSortAnchorCamRel[2];
                }
                else if (draw.hasLocalCenter)
                {
                    const float vx = draw.localCenter[0];
                    const float vy = draw.localCenter[1];
                    const float vz = draw.localCenter[2];
                    mcx += vx * wm[0] + vy * wm[1] + vz * wm[2];
                    mcy += vx * wm[4] + vy * wm[5] + vz * wm[6];
                    mcz += vx * wm[8] + vy * wm[9] + vz * wm[10];
                }
                float hx = draw.worldHalfExtents[0];
                float hy = draw.worldHalfExtents[1];
                float hz = draw.worldHalfExtents[2];
                if (!draw.hasLocalCenter || (hx + hy + hz) <= 0.001f)
                {
                    const float sxSq = wm[0] * wm[0] + wm[4] * wm[4] + wm[8] * wm[8];
                    const float sySq = wm[1] * wm[1] + wm[5] * wm[5] + wm[9] * wm[9];
                    const float szSq = wm[2] * wm[2] + wm[6] * wm[6] + wm[10] * wm[10];
                    hx = std::max(hx, 0.5f * std::sqrt(sxSq));
                    hy = std::max(hy, 0.5f * std::sqrt(sySq));
                    hz = std::max(hz, 0.5f * std::sqrt(szSq));
                }
                const float maxAxisDimMeters = 2.0f * std::max({hx, hy, hz});
                static constexpr std::array<float, 4> kCascadeMinCasterDimNormal = {
                    0.08f, 0.20f, 0.50f, 1.00f};
                static constexpr std::array<float, 4> kCascadeMinCasterDimDenseClub = {
                    0.18f, 0.30f, 1.00f, 1.50f};
                const auto& minCasterDims =
                    denseClubShadowScene ? kCascadeMinCasterDimDenseClub : kCascadeMinCasterDimNormal;
                const float boundRad = std::sqrt(hx * hx + hy * hy + hz * hz) + 1.5f;
                U8 mask = 0u;
                for (U32 ci = 0u; ci < maxCascade; ++ci)
                {
                    if (maxAxisDimMeters < minCasterDims[ci])
                    {
                        continue;
                    }
                    const auto& cm = st.csmViewProj[ci];
                    const float clipX = cm[0] * mcx + cm[1] * mcy + cm[2] * mcz + cm[3];
                    const float clipY = cm[4] * mcx + cm[5] * mcy + cm[6] * mcz + cm[7];
                    const float maxClipNdc = 1.04f + boundRad * csmProjScales[ci];
                    if ((std::fabs(clipX) <= maxClipNdc) && (std::fabs(clipY) <= maxClipNdc))
                    {
                        mask |= static_cast<U8>(1u << ci);
                    }
                }
                return mask;
            };
            auto markSlotTouchedLocal = [&](U32 srvSlot) noexcept {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    if (testWorldSlotBit(slotPacketValidBits, wi))
                    {
                        setWorldSlotBit(out.touchedSlots, wi);
                    }
                    else
                    {
                        ++out.textureKeyRejectChecks;
                    }
                }
            };
            auto overlapsAnyActiveProjectorSphereLocal = [&](float tx, float ty, float tz, float hx, float hy, float hz) noexcept -> bool {
                if (!projShadowTargetsReady)
                {
                    return false;
                }
                const float drawRad = std::sqrt(hx * hx + hy * hy + hz * hz);
                const U32 projCount = std::min<U32>(activeProjectorShadowCount, kDirectNativeProjectorShadowSlotCount);
                for (U32 pi = 0u; pi < projCount; ++pi)
                {
                    const auto& sp = pktProjectorSpheres[pi];
                    const float rx = tx - sp[0];
                    const float ry = ty - sp[1];
                    const float rz = tz - sp[2];
                    const float maxReach = sp[3] + drawRad + 0.5f;
                    if ((rx * rx + ry * ry + rz * rz) <= (maxReach * maxReach))
                    {
                        return true;
                    }
                }
                return false;
            };
            auto isShadowCasterEligibleLocal = [&](const D3D12NativeMeshDrawItem& draw,
                                                   float tx,
                                                   float ty,
                                                   float tz,
                                                   float distSq,
                                                   bool isAlphaMaskShadow,
                                                   bool& outAllowCsm,
                                                   bool& outAllowProj) noexcept -> bool {
                outAllowCsm = false;
                outAllowProj = false;
                if (!shadowsActive || draw.isTerrain || (draw.materialFlags & kMatFlagUnlitFullbright) != 0u)
                {
                    return false;
                }
                const U32 texWi = firedodoWorldTexSrvSlotToPoolIdx(draw.textureSlot);
                if (texWi < kDirectNativeWorldTexSlotCount)
                {
                    if (!testWorldSlotBit(slotPacketValidBits, texWi))
                    {
                        ++out.textureKeyRejectChecks;
                        return false;
                    }
                }
                else if (draw.textureSlot >= kDirectNativeWorldTexBaseSlot)
                {
                    return false;
                }
                if (isAlphaMaskShadow)
                {
                    if (!st.directPresentShadowAlphaMaskPso)
                    {
                        return false;
                    }
                    if (texWi < kDirectNativeWorldTexSlotCount)
                    {
                        if (testWorldSlotBit(slotNeedsFullChannelsUpgradeBits, texWi))
                        {
                            setWorldSlotBit(out.roleUpgradeSlots, texWi);
                        }
                        if (!testWorldSlotBit(slotNonBc5BindableBits, texWi) ||
                            !testWorldSlotBit(slotExtentReadyBits, texWi))
                        {
                            return false;
                        }
                    }
                    else if (!firedodoIsBayerDitherActive(draw.ditherCoverage255) ||
                             draw.textureSlot >= kDirectNativeWorldTexBaseSlot)
                    {
                        return false;
                    }
                }
                if ((draw.materialFlags & kSceneRiggedNoShadowFlag) != 0u)
                {
                    ++out.shadowCulledCount;
                    return false;
                }
                const bool isRiggedShadowCaster =
                    ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u) ||
                    (draw.riggedAvatarId != 0u) ||
                    draw.hasRiggedSortAnchor ||
                    ((draw.materialFlags & 128u) != 0u);
                if (isRiggedShadowCaster)
                {
                    // R80 (C15): Expand non-dense rigged shadow caster reach (28m -> 36m, alpha-mask 12m -> 18m).
                    const float maxRiggedShadowDistSq = denseClubShadowScene
                        ? (isAlphaMaskShadow ? (9.0f * 9.0f) : (18.0f * 18.0f))
                        : ((isAlphaMaskShadow && ((draw.materialFlags & 128u) != 0u))
                               ? (18.0f * 18.0f)
                               : (36.0f * 36.0f));
                    if (tz > 140.0f || tz < -80.0f || distSq > maxRiggedShadowDistSq)
                    {
                        ++out.shadowCulledCount;
                        return false;
                    }
                }
                if (draw.useStaticArena || draw.hasLocalCenter || isRiggedShadowCaster)
                {
                    float hx = draw.worldHalfExtents[0];
                    float hy = draw.worldHalfExtents[1];
                    float hz = draw.worldHalfExtents[2];
                    if (!draw.hasLocalCenter || (hx + hy + hz) <= 0.001f)
                    {
                        const auto& m = draw.worldMatrixCamRel;
                        const float sxSq = m[0] * m[0] + m[4] * m[4] + m[8] * m[8];
                        const float sySq = m[1] * m[1] + m[5] * m[5] + m[9] * m[9];
                        const float szSq = m[2] * m[2] + m[6] * m[6] + m[10] * m[10];
                        hx = std::max(hx, 0.5f * std::sqrt(sxSq));
                        hy = std::max(hy, 0.5f * std::sqrt(sySq));
                        hz = std::max(hz, 0.5f * std::sqrt(szSq));
                    }
                    // R80 (C15): Raise megaprim shadow caster cap (288m -> 512m) so large roofs/decks cast shadows.
                    if ((hx > 192.0f && hy > 192.0f && hz > 96.0f) ||
                        std::max(hx, hy) > 256.0f)
                    {
                        ++out.shadowCulledCount;
                        return false;
                    }
                    const float maxHalf = std::max({hx, hy, hz});
                    if (maxHalf < (denseClubShadowScene ? 0.09f : 0.08f))
                    {
                        ++out.shadowCulledCount;
                        return false;
                    }
                    if (denseClubShadowScene && isRiggedShadowCaster && draw.hasLocalCenter && maxHalf < 0.11f)
                    {
                        ++out.shadowCulledCount;
                        return false;
                    }
                    bool allowCsm = csmShadowTargetsReady;
                    if (allowCsm)
                    {
                        if (draw.useStaticArena && !isRiggedShadowCaster)
                        {
                            const float clipZ =
                                outerShadowViewProj[8] * tx +
                                outerShadowViewProj[9] * ty +
                                outerShadowViewProj[10] * tz +
                                outerShadowViewProj[11];
                            if (clipZ < -0.15f || clipZ > 1.15f)
                            {
                                allowCsm = false;
                            }
                        }
                        else if (tz > 260.0f || tz < -220.0f || distSq > 265.0f * 265.0f)
                        {
                            allowCsm = false;
                        }
                        // R80 (C15): Raise flat alpha caster exclusion (4m -> 12m) so canopies/trees cast shadows.
                        if (allowCsm && isAlphaMaskShadow && (draw.materialFlags & 128u) == 0u &&
                            hz < 0.55f && std::min(hx, hy) > 12.0f && std::max(hx, hy) > hz * 8.0f)
                        {
                            allowCsm = false;
                        }
                        if (allowCsm)
                        {
                            const float clipX = outerShadowViewProj[0] * tx + outerShadowViewProj[1] * ty + outerShadowViewProj[2] * tz + outerShadowViewProj[3];
                            const float clipY = outerShadowViewProj[4] * tx + outerShadowViewProj[5] * ty + outerShadowViewProj[6] * tz + outerShadowViewProj[7];
                            const float absClipMax = std::max(std::fabs(clipX), std::fabs(clipY));
                            if (absClipMax > 1.15f)
                            {
                                const float minReqRad = (absClipMax - 1.15f) * invShadowProjScale - 3.5f;
                                if (minReqRad > 0.0f && (hx * hx + hy * hy + hz * hz) < (minReqRad * minReqRad))
                                {
                                    allowCsm = false;
                                }
                            }
                        }
                    }
                    const bool allowProj =
                        projShadowTargetsReady &&
                        overlapsAnyActiveProjectorSphereLocal(tx, ty, tz, hx, hy, hz);
                    if (!allowCsm && !allowProj)
                    {
                        ++out.shadowCulledCount;
                        return false;
                    }
                    outAllowCsm = allowCsm;
                    outAllowProj = allowProj;
                    return true;
                }
                outAllowCsm = csmShadowTargetsReady;
                outAllowProj = projShadowTargetsReady;
                return csmShadowTargetsReady || projShadowTargetsReady;
            };

            auto checkShadowSlotOkLocal = [&](U32 s) noexcept -> bool {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(s);
                if (wi < kDirectNativeWorldTexSlotCount) { if (!testWorldSlotBit(slotPacketValidBits, wi)) { ++out.textureKeyRejectChecks; return false; } return true; }
                return s < kDirectNativeWorldTexBaseSlot;
            };
            auto checkShadowMaskOkLocal = [&](U32 s, bool bayer) noexcept -> bool {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(s);
                if (wi < kDirectNativeWorldTexSlotCount) {
                    if (testWorldSlotBit(slotNeedsFullChannelsUpgradeBits, wi)) setWorldSlotBit(out.roleUpgradeSlots, wi);
                    return testWorldSlotBit(slotNonBc5BindableBits, wi) && testWorldSlotBit(slotExtentReadyBits, wi);
                }
                return bayer && s < kDirectNativeWorldTexBaseSlot;
            };
            auto classifyGpuCsmCandidateFastLocal = [&](
                const D3D12NativeMeshDrawItem& draw, std::size_t di, U32 di32,
                U8 drawArenaMode, bool isAlphaMask, bool camCulled,
                float inCx, float inCy, float inCz, float inDistSq, bool hasPreCenter) noexcept -> void
            {
                if (!shadowsActive || draw.isTerrain ||
                    (draw.materialFlags & (kMatFlagUnlitFullbright | kSceneRiggedNoShadowFlag)) != 0u)
                {
                    return;
                }
                const bool isSelfLocal = (draw.materialFlags & 128u) != 0u;
                const bool isRiggedLocal = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u) ||
                    (draw.riggedAvatarId != 0u) || draw.hasRiggedSortAnchor || isSelfLocal;
                const bool effDynLocal = draw.isDynamicShadowCaster || isSelfLocal ||
                    (drawEffectiveDynamicPtr != nullptr && di < drawEffectiveDynamicCount && drawEffectiveDynamicPtr[di] != 0u);
                const U8 preCascadeMask = csmShadowTargetsReady
                    ? firedodo_d3d12_csm_indirect::computeConservativeCsmCascadeMask(
                          draw.worldMatrixCamRel.data(), draw.localCenter.data(),
                          draw.worldHalfExtents.data(), draw.riggedSortAnchorCamRel,
                          draw.hasLocalCenter, draw.hasRiggedSortAnchor, draw.useStaticArena,
                          static_cast<U32>(drawArenaMode), isAlphaMask, effDynLocal,
                          isRiggedLocal, isSelfLocal,
                          st.csmViewProj, csmProjScales, denseClubShadowScene,
                          inCx, inCy, inCz, hasPreCenter)
                    : 0u;
                if (preCascadeMask == 0u && !projShadowTargetsReady)
                {
                    return;
                }
                auto checkProjOrCsm = [&](bool& allowCsm, bool& allowProj) noexcept -> bool {
                    float shCx = inCx, shCy = inCy, shCz = inCz, shDistSq = inDistSq;
                    if (!hasPreCenter) {
                        if (draw.hasRiggedSortAnchor) {
                            shCx = draw.riggedSortAnchorCamRel[0]; shCy = draw.riggedSortAnchorCamRel[1]; shCz = draw.riggedSortAnchorCamRel[2];
                        } else if (draw.hasLocalCenter) {
                            const auto& m = draw.worldMatrixCamRel;
                            shCx = m[0] * draw.localCenter[0] + m[1] * draw.localCenter[1] + m[2] * draw.localCenter[2] + m[3];
                            shCy = m[4] * draw.localCenter[0] + m[5] * draw.localCenter[1] + m[6] * draw.localCenter[2] + m[7];
                            shCz = m[8] * draw.localCenter[0] + m[9] * draw.localCenter[1] + m[10] * draw.localCenter[2] + m[11];
                        } else {
                            shCx = draw.worldMatrixCamRel[3]; shCy = draw.worldMatrixCamRel[7]; shCz = draw.worldMatrixCamRel[11];
                        }
                        shDistSq = shCx * shCx + shCy * shCy + shCz * shCz;
                    }
                    if (!draw.hasLocalCenter ||
                        (draw.worldHalfExtents[0] + draw.worldHalfExtents[1] + draw.worldHalfExtents[2]) <= 0.001f ||
                        overlapsAnyActiveProjectorSphereLocal(shCx, shCy, shCz, draw.worldHalfExtents[0], draw.worldHalfExtents[1], draw.worldHalfExtents[2]))
                    {
                        return isShadowCasterEligibleLocal(draw, shCx, shCy, shCz, shDistSq, isAlphaMask, allowCsm, allowProj);
                    }
                    allowProj = false;
                    allowCsm = csmShadowTargetsReady && preCascadeMask != 0u && checkShadowSlotOkLocal(draw.textureSlot) &&
                        (!isAlphaMask || (st.directPresentShadowAlphaMaskPso != nullptr &&
                            checkShadowMaskOkLocal(draw.textureSlot, firedodoIsBayerDitherActive(draw.ditherCoverage255))));
                    return allowCsm;
                };
                firedodo_d3d12_csm_indirect::classifyDrawFastForGpuCsm(
                    draw, di, di32, drawArenaMode, isAlphaMask, camCulled, shadowsActive,
                    projShadowTargetsReady, st.directPresentShadowAlphaMaskPso != nullptr,
                    kMatFlagUnlitFullbright | kSceneRiggedNoShadowFlag, kFiredodoGpuSkinnedArenaFlag,
                    kPbrAuthoredMask, drawEffectiveDynamicPtr, drawEffectiveDynamicCount,
                    csmCascadeMaskPtr, out, checkShadowSlotOkLocal, checkShadowMaskOkLocal,
                    firedodoIsBayerDitherActive, markSlotTouchedLocal, checkProjOrCsm,
                    preCascadeMask, csmShadowTargetsReady,
                    (drawShadowMapsWithoutPtr != nullptr && di < drawShadowMapsWithoutCount)
                        ? drawShadowMapsWithoutPtr[di] : U8{0u});
            };

            U32 lastTouchedSlot1 = 0xFFFFFFFFu;
            U32 lastTouchedSlot4 = 0xFFFFFFFFu;
            U32 lastTouchedSlot5 = 0xFFFFFFFFu;
            U32 lastTouchedSlot6 = 0xFFFFFFFFu;
            for (std::size_t di = dBeg; di < dEnd; ++di)
            {
                const auto& draw = activeDrawsRef[di];
                // R84 (DXR 6.1) + Wildfire R156 (PT Steg 5): Include static-arena terrain and
                // InvSrcAlpha static translucent glass/curtains in DXR static digest.
                const bool isDxrStaticBlendCand =
                    (draw.pipelineKind == 2u) &&
                    (draw.blendMode == 0u) &&
                    (draw.baseColor[3] >= 0.05f) &&
                    !draw.isTerrain;
                if (wantParallelDxrStaticDigest &&
                    draw.useStaticArena && (!draw.isTerrain || draw.dxrSliceVertexCount > 0u) &&
                    !draw.isWater && !draw.isWaterExclusion &&
                    !draw.isParticle && !draw.isHudAttachment &&
                    (draw.pipelineKind == 0u || draw.pipelineKind == 1u || isDxrStaticBlendCand) &&
                    draw.riggedAvatarId == 0u &&
                    firedodo_d3d12_avatar_proxy::shouldAdmitDitheredDrawToDxr(draw.ditherCoverage255))
                {
                    const U32 effBaseSlot = resolveDxrSlotPureLocal(draw.textureSlot, 2u, true);
                    const U32 effNormSlot = (draw.normalTextureSlot != 0u)
                        ? resolveDxrSlotPureLocal(draw.normalTextureSlot, 0u, false)
                        : 0u;
                    const U32 effOrmSlot = (draw.ormTextureSlot != 0u)
                        ? resolveDxrSlotPureLocal(draw.ormTextureSlot, 0u, true)
                        : 0u;
                    // Order-independent hash (exclude draw index di so unrelated alpha/particle
                    // draws shifting indices never invalidate sDxrStaticSnapCache!).
                    U64 dh = 0xCBF29CE484222325ull;
                    dh = mixHash64Local(dh, (static_cast<U64>(draw.firstIndex) << 32u) | static_cast<U32>(draw.baseVertex));
                    dh = mixHash64Local(dh, (static_cast<U64>(draw.indexCount) << 32u) | draw.dxrSliceVertexCount);
                    dh = mixHash64Local(dh, draw.dxrSliceRevision);
                    dh = mixHash64Local(dh, (static_cast<U64>(draw.materialFlags) << 32u) | draw.textureSlot);
                    dh = mixHash64Local(dh, (static_cast<U64>(draw.normalTextureSlot) << 32u) | draw.ormTextureSlot);
                    dh = mixHash64Local(
                        dh,
                        (static_cast<U64>(effBaseSlot) << 32u) |
                            ((effNormSlot & 0xFFFFu) << 16u) |
                            (effOrmSlot & 0xFFFFu));
                    dh = mixHash64Local(dh, (static_cast<U64>(fBits32Local(draw.baseColor[0])) << 32u) | fBits32Local(draw.baseColor[1]));
                    dh = mixHash64Local(dh, (static_cast<U64>(fBits32Local(draw.baseColor[2])) << 32u) | fBits32Local(draw.baseColor[3]));
                    dh = mixHash64Local(dh, (static_cast<U64>(fBits32Local(draw.pbrEmissiveRgb[0])) << 32u) | fBits32Local(draw.pbrEmissiveRgb[1]));
                    dh = mixHash64Local(dh, (static_cast<U64>(fBits32Local(draw.pbrEmissiveRgb[2])) << 32u) | fBits32Local(draw.pbrEmissiveRgb[3]));
                    dh = mixHash64Local(dh, (static_cast<U64>(fBits32Local(draw.materialParams[0])) << 32u) | fBits32Local(draw.materialParams[1]));
                    dh = mixHash64Local(dh, (static_cast<U64>(fBits32Local(draw.materialParams[2])) << 32u) | fBits32Local(draw.texCoordScaleBias[2]));
                    dh = mixHash64Local(dh, (static_cast<U64>(fBits32Local(draw.texCoordScaleBias[0])) << 32u) | fBits32Local(draw.texCoordScaleBias[1]));
                    // R82 (D6): Hash full 3x3 rotation, dynamic-caster flag, and fine world-position
                    // quantization so moving doors/vehicles/attachments invalidate the DXR snapshot immediately.
                    dh = mixHash64Local(dh, draw.staticWorldTransformHash ^ (draw.isDynamicShadowCaster ? 0xA5A5A5A5ULL : 0ULL));
                    auto qRot10Local = [](float fv) noexcept -> U64 {
                        return std::isfinite(fv) ? static_cast<U64>(static_cast<S64>(std::llround(static_cast<double>(fv) * 1024.0)) & 0xFFFFLL) : 0ULL;
                    };
                    const U64 rotPackA =
                        qRot10Local(draw.worldMatrixCamRel[0]) |
                        (qRot10Local(draw.worldMatrixCamRel[1]) << 16u) |
                        (qRot10Local(draw.worldMatrixCamRel[2]) << 32u) |
                        (qRot10Local(draw.worldMatrixCamRel[4]) << 48u);
                    const U64 rotPackB =
                        qRot10Local(draw.worldMatrixCamRel[5]) |
                        (qRot10Local(draw.worldMatrixCamRel[6]) << 16u) |
                        (qRot10Local(draw.worldMatrixCamRel[8]) << 32u) |
                        (qRot10Local(draw.worldMatrixCamRel[9]) << 48u);
                    dh = mixHash64Local(dh, rotPackA);
                    dh = mixHash64Local(dh, rotPackB ^ (qRot10Local(draw.worldMatrixCamRel[10]) << 17u));
                    const double wx = static_cast<double>(draw.worldMatrixCamRel[3]) + dxrCamOxD;
                    const double wy = static_cast<double>(draw.worldMatrixCamRel[7]) + dxrCamOyD;
                    const double wz = static_cast<double>(draw.worldMatrixCamRel[11]) + dxrCamOzD;
                    const double posQuantScale = draw.isDynamicShadowCaster ? 128.0 : 32.0;
                    const S64 qwx = std::isfinite(wx) ? static_cast<S64>(std::llround(wx * posQuantScale)) : 0;
                    const S64 qwy = std::isfinite(wy) ? static_cast<S64>(std::llround(wy * posQuantScale)) : 0;
                    const S64 qwz = std::isfinite(wz) ? static_cast<S64>(std::llround(wz * posQuantScale)) : 0;
                    dh = mixHash64Local(dh, static_cast<U64>(qwx));
                    dh = mixHash64Local(dh, static_cast<U64>(qwy) ^ (static_cast<U64>(qwz) << 16u));
                    const U64 finalItemH = splitmix64Local(dh);
                    out.dxrStaticDigestSum += finalItemH;
                    out.dxrStaticDigestXor ^= splitmix64Local(finalItemH ^ 0x9E3779B97F4A7C15ull);
                    ++out.dxrStaticCandCount;
                }
                if (draw.indexCount < 3u) continue;
                if (draw.hasTexMatrix2x3 && !firedodoIsIdentityTexMatrix2x3(draw.texMatrix2x3))
                {
                    out.hasTexMatrixDraws = true;
                }
                const bool isGpuSkinnedDraw = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                const U8 drawArenaMode = isGpuSkinnedDraw ? 2u : (draw.useStaticArena ? 1u : 0u);
                if (drawArenaMode == 2u)
                {
                    if (!gpuSkinnedBuffersReady ||
                        draw.baseVertex < 0 ||
                        static_cast<std::size_t>(draw.baseVertex) >= gpuSkinnedMaxVertCount ||
                        static_cast<std::size_t>(draw.firstIndex + draw.indexCount) > gpuRiggedMaxIdxCount)
                    {
                        continue;
                    }
                }
                else if (drawArenaMode == 1u)
                {
                    if (!staticBuffersReady || static_cast<std::size_t>(draw.firstIndex + draw.indexCount) > staticMaxIdxCount) continue;
                }
                else
                {
                    if (!dynamicBuffersReady || static_cast<std::size_t>(draw.firstIndex + draw.indexCount) > dynamicMaxIdxCount) continue;
                }
                const bool isWaterDraw = (draw.pipelineKind == 3u || draw.isWater);
                const bool hasPrecomputedCamCenter = (!draw.isTerrain && (draw.useStaticArena || draw.hasLocalCenter));
                float cx = 0.0f;
                float cy = 0.0f;
                float cz = 0.0f;
                float drawDistSq = 0.0f;
                bool cameraFrustumCulled = false;
                if (hasPrecomputedCamCenter)
                {
                    const auto& m = draw.worldMatrixCamRel;
                    cx = m[3];
                    cy = m[7];
                    cz = m[11];
                    if (draw.hasLocalCenter)
                    {
                        const float vx = draw.localCenter[0];
                        const float vy = draw.localCenter[1];
                        const float vz = draw.localCenter[2];
                        cx += vx * m[0] + vy * m[1] + vz * m[2];
                        cy += vx * m[4] + vy * m[5] + vz * m[6];
                        cz += vx * m[8] + vy * m[9] + vz * m[10];
                    }
                    drawDistSq = cx * cx + cy * cy + cz * cz;
                    if (draw.hasLocalCenter &&
                        drawDistSq > 16.0f &&
                        hasValidFrustumPlanes &&
                        (draw.worldHalfExtents[0] + draw.worldHalfExtents[1] + draw.worldHalfExtents[2]) > 0.001f &&
                        std::max({draw.worldHalfExtents[0], draw.worldHalfExtents[1], draw.worldHalfExtents[2]}) < 64.0f)
                    {
                        const float hx = draw.worldHalfExtents[0] + 2.0f;
                        const float hy = draw.worldHalfExtents[1] + 2.0f;
                        const float hz = draw.worldHalfExtents[2] + 2.0f;
                        const float clipW = vp[12] * cx + vp[13] * cy + vp[14] * cz + vp[15];
                        if (clipW + frAbsW[0] * hx + frAbsW[1] * hy + frAbsW[2] * hz < 0.0f)
                        {
                            cameraFrustumCulled = true;
                        }
                        else
                        {
                            const float clipX = vp[0] * cx + vp[1] * cy + vp[2] * cz + vp[3];
                            if ((clipW + clipX) + frAbsLeft[0] * hx + frAbsLeft[1] * hy + frAbsLeft[2] * hz < 0.0f ||
                                (clipW - clipX) + frAbsRight[0] * hx + frAbsRight[1] * hy + frAbsRight[2] * hz < 0.0f)
                            {
                                cameraFrustumCulled = true;
                            }
                            else
                            {
                                const float clipY = vp[4] * cx + vp[5] * cy + vp[6] * cz + vp[7];
                                if ((clipW + clipY) + frAbsBottom[0] * hx + frAbsBottom[1] * hy + frAbsBottom[2] * hz < 0.0f ||
                                    (clipW - clipY) + frAbsTop[0] * hx + frAbsTop[1] * hy + frAbsTop[2] * hz < 0.0f)
                                {
                                    cameraFrustumCulled = true;
                                }
                            }
                        }
                    }
                }
                const bool skipMainCamera = cameraFrustumCulled || draw.hideInMainCameraView;
                // True-Draw-Age LRU: only stamp world textures referenced by non-frustum-culled draws (or active masked shadow casters below).
                if (!skipMainCamera)
                {
                    if (draw.isFurShell)
                    {
                        ++out.furFlaggedDraws;
                    }
                    if (draw.textureSlot != lastTouchedSlot1)
                    {
                        markSlotTouchedLocal(draw.textureSlot);
                        lastTouchedSlot1 = draw.textureSlot;
                    }
                    if (draw.normalTextureSlot != lastTouchedSlot4)
                    {
                        markSlotTouchedLocal(draw.normalTextureSlot);
                        lastTouchedSlot4 = draw.normalTextureSlot;
                    }
                    if (draw.ormTextureSlot != lastTouchedSlot5)
                    {
                        markSlotTouchedLocal(draw.ormTextureSlot);
                        lastTouchedSlot5 = draw.ormTextureSlot;
                    }
                    if (draw.emissiveTextureSlot != lastTouchedSlot6)
                    {
                        markSlotTouchedLocal(draw.emissiveTextureSlot);
                        lastTouchedSlot6 = draw.emissiveTextureSlot;
                    }
                }
                const U32 di32 = static_cast<U32>(di);
                if (draw.isWaterExclusion)
                {
                    if (!skipMainCamera)
                    {
                        out.waterExclusionDraws.push_back(di32);
                    }
                    continue;
                }
                if (isWaterDraw)
                {
                    out.waterDraws.push_back(di32);
                }
                else if (draw.pipelineKind == 0u || draw.pipelineKind == 1u)
                {
                    const bool hasBayerDither = firedodoIsBayerDitherActive(draw.ditherCoverage255);
                    if (hasBayerDither)
                    {
                        out.hasBayerDitherDraws = true;
                    }
                    const U8 effPipelineKind = (draw.pipelineKind == 0u && hasBayerDither)
                        ? 1u
                        : static_cast<U8>(draw.pipelineKind & 1u);
                    if (gpuCsmIndirectWant)
                    {
                        classifyGpuCsmCandidateFastLocal(
                            draw, di, di32, drawArenaMode, effPipelineKind == 1u, skipMainCamera,
                            cx, cy, cz, drawDistSq, hasPrecomputedCamCenter);
                    }
                    else
                    {
                    float opShCx = cx;
                    float opShCy = cy;
                    float opShCz = cz;
                    float opShDistSq = drawDistSq;
                    if (!draw.isTerrain && !hasPrecomputedCamCenter)
                    {
                        if (draw.hasRiggedSortAnchor)
                        {
                            opShCx = draw.riggedSortAnchorCamRel[0];
                            opShCy = draw.riggedSortAnchorCamRel[1];
                            opShCz = draw.riggedSortAnchorCamRel[2];
                        }
                        else
                        {
                            opShCx = draw.worldMatrixCamRel[3];
                            opShCy = draw.worldMatrixCamRel[7];
                            opShCz = draw.worldMatrixCamRel[11];
                        }
                        opShDistSq = opShCx * opShCx + opShCy * opShCy + opShCz * opShCz;
                    }
                    bool allowCsmForDraw = false;
                    bool allowProjForDraw = false;
                    if (!draw.isTerrain &&
                        isShadowCasterEligibleLocal(
                            draw, opShCx, opShCy, opShCz, opShDistSq, effPipelineKind == 1u, allowCsmForDraw, allowProjForDraw))
                    {
                        const U8 csmMask = allowCsmForDraw ? computeDrawCsmCascadeMaskLocal(draw) : 0u;
                        csmCascadeMaskPtr[di] = csmMask;
                        if (csmMask == 0u && !allowProjForDraw)
                        {
                            ++out.shadowCulledCount;
                        }
                        else
                        {
                            if (effPipelineKind == 1u && skipMainCamera)
                            {
                                markSlotTouchedLocal(draw.textureSlot);
                            }
                            const bool effectiveDynamicShadow =
                                draw.isDynamicShadowCaster ||
                                (drawEffectiveDynamicPtr != nullptr && di < drawEffectiveDynamicCount && drawEffectiveDynamicPtr[di] != 0u);
                            if (effPipelineKind == 0u)
                            {
                                if (draw.useStaticArena && !effectiveDynamicShadow)
                                {
                                    out.staticOpaqueShadow.push_back(di32);
                                    if (csmMask != 0u)
                                    {
                                        const U64 geomKey =
                                            (static_cast<U64>(static_cast<U32>(draw.baseVertex)) << 32u) | draw.firstIndex;
                                        U64 itemH = 0xCBF29CE484222325ull;
                                        itemH = mixHash64Local(itemH, geomKey);
                                        itemH = mixHash64Local(itemH, draw.indexCount);
                                        itemH = mixHash64Local(itemH, draw.staticWorldTransformHash);
                                        itemH = splitmix64Local(itemH);
                                        for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                                        {
                                            if ((csmMask & (1u << ci)) == 0u) continue;
                                            out.staticOpaqueShadowByCascade[ci].push_back(di32);
                                            if (ci < kDirectNativeCsmStaticCacheCascadeCount)
                                            {
                                                ++out.csmOpaqueStaticCount[ci];
                                                out.staticOpaqueCastersSum[ci] += itemH;
                                                out.staticOpaqueCastersXor[ci] ^= splitmix64Local(
                                                    itemH ^ (static_cast<U64>(ci + 1u) * 0x9E3779B97F4A7C15ull));
                                            }
                                        }
                                    }
                                }
                                else
                                {
                                    out.dynamicOpaqueShadow.push_back(di32);
                                }
                            }
                            else
                            {
                                if (draw.useStaticArena && !effectiveDynamicShadow)
                                {
                                    out.staticMaskedShadow.push_back(di32);
                                }
                                else
                                {
                                    out.dynamicMaskedShadow.push_back(di32);
                                }
                            }
                        }
                    }
                    }
                    if (!skipMainCamera)
                    {
                        const U32 rawMatFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
                        U8 specKind = 0u;
                        if (effPipelineKind == 0u && !draw.isProxyPerVertexMaterial)
                        {
                            if ((rawMatFlags & 2048u) != 0u &&
                                (rawMatFlags & (32u | 2u | 4u | 8u | 1024u | 4096u)) == 0u &&
                                draw.materialParams[1] <= 1e-5f)
                            {
                                specKind = 1u; // TerrainPso
                            }
                            else if ((rawMatFlags & 32u) != 0u && (rawMatFlags & 2048u) == 0u)
                            {
                                specKind = 3u; // GltfPbrPso
                            }
                            else if ((rawMatFlags & (32u | 2048u | 2u | 4096u)) == 0u)
                            {
                                specKind = 2u; // LegacyLitPso
                            }
                        }
                        U32 quantDist = 2048u;
                        if (draw.isTerrain)
                        {
                            quantDist = 3584u;
                        }
                        else if (hasPrecomputedCamCenter && std::isfinite(drawDistSq) && drawDistSq >= 0.0f)
                        {
                            quantDist = std::min<U32>(3583u, static_cast<U32>(std::sqrt(drawDistSq) * 8.0f));
                        }
                        const U8 hasCullBounds = (!draw.isTerrain && draw.hasLocalCenter &&
                            std::isfinite(cx) && std::isfinite(cy) && std::isfinite(cz) &&
                            (draw.worldHalfExtents[0] + draw.worldHalfExtents[1] + draw.worldHalfExtents[2]) > 0.001f)
                            ? 1u
                            : 0u;
                        U64 sortKey = 0u;
                        if (foldOpaqueMapOrder && effPipelineKind == 0u && draw.opaqueMapOrder != 0u)
                        {
                            ++out.rankedOpaqueCount;
                            // Bit 63 = 0 (pipelineKind 0), Bit 62 = 0 (ranked PBR opaque), [61:30] = opaqueMapOrder, [29:0] = di.
                            sortKey =
                                (static_cast<U64>(draw.opaqueMapOrder) << 30u) |
                                static_cast<U64>(di32 & 0x3FFFFFFFu);
                        }
                        else
                        {
                            sortKey =
                                (static_cast<U64>(effPipelineKind & 1u) << 63u) |
                                (1ull << 62u) |
                                (static_cast<U64>(quantDist & 0xFFFu) << 50u) |
                                (static_cast<U64>(specKind & 3u) << 48u) |
                                (static_cast<U64>(drawArenaMode & 3u) << 46u) |
                                (static_cast<U64>(draw.textureSlot & 0x3FFFu) << 32u) |
                                (static_cast<U64>(draw.normalTextureSlot & 0x3FFFu) << 18u) |
                                (static_cast<U64>(draw.ormTextureSlot & 0x3FFFu) << 4u) |
                                static_cast<U64>(draw.emissiveTextureSlot & 0xFu);
                        }
                        if (furShellUpsampleActiveThisFrame &&
                            effPipelineKind == 1u &&
                            draw.isFurShell)
                        {
                            if (!draw.furShellCollapse || !draw.furShellCollapse->isValid)
                            {
                                ++out.furSkipNoCol;
                            }
                            else if (draw.isProxyPerVertexMaterial ||
                                     draw.isPlanarMirrorReceiver ||
                                     draw.isParticle ||
                                     draw.isHudAttachment ||
                                     draw.isWater ||
                                     draw.isTerrain ||
                                     firedodoIsBayerDitherActive(draw.ditherCoverage255))
                            {
                                ++out.furSkipGate;
                            }
                            else
                            {
                                float furDistSq = drawDistSq;
                                if (draw.hasRiggedSortAnchor)
                                {
                                    const float ax = draw.riggedSortAnchorCamRel[0];
                                    const float ay = draw.riggedSortAnchorCamRel[1];
                                    const float az = draw.riggedSortAnchorCamRel[2];
                                    furDistSq = ax * ax + ay * ay + az * az;
                                }
                                else if (!hasPrecomputedCamCenter)
                                {
                                    const float mx = draw.worldMatrixCamRel[3];
                                    const float my = draw.worldMatrixCamRel[7];
                                    const float mz = draw.worldMatrixCamRel[11];
                                    furDistSq = mx * mx + my * my + mz * mz;
                                }
                                const float furDistM = (std::isfinite(furDistSq) && furDistSq >= 0.0f) ? std::sqrt(furDistSq) : 1e9f;
                                const U32 furShellN = firedodo_d3d12_fur_shell_class::computeFurUpsampleShellCount(
                                    furDistM,
                                    draw.furShellCollapse->authoredShellCount,
                                    draw.furShellCollapse->isCollapsedSingleFace);
                                if (furShellN > 0u)
                                {
                                    DirectNativePresentTlsState::FurShellUpsampleEntry fe{};
                                    fe.drawIdx = di32;
                                    fe.shellCount = furShellN;
                                    fe.arenaMode = drawArenaMode;
                                    fe.useCollapsedIb = (!draw.furShellMultiTexSubDraw &&
                                                         draw.furShellCollapse->isCollapsedSingleFace &&
                                                         !draw.furShellCollapse->collapsedIndices.empty())
                                        ? 1u : 0u;
                                    fe.distSq = furDistSq;
                                    out.furShellUpsampleDraws.push_back(fe);
                                    continue;
                                }
                                ++out.furSkipFar;
                            }
                        }
                        out.opaqueDraws.push_back({
                            sortKey,
                            draw.drawId,
                            di32,
                            cx,
                            cy,
                            cz,
                            effPipelineKind,
                            specKind,
                            drawArenaMode,
                            hasCullBounds});
                    }
                    else if (planarMirrorTargetsReadyThisFrame &&
                             !draw.isPlanarMirrorReceiver)
                    {
                        float mcx = cx;
                        float mcy = cy;
                        float mcz = cz;
                        float mirDistSq = drawDistSq;
                        if (!hasPrecomputedCamCenter && !draw.isTerrain)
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
                            mirDistSq = mcx * mcx + mcy * mcy + mcz * mcz;
                        }
                        if (mirDistSq <= (128.0f * 128.0f))
                        {
                            const float ex = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[0]) : 1.5f;
                            const float ey = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[1]) : 1.5f;
                            const float ez = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[2]) : 1.5f;
                            const float maxMirExt = std::max({ex, ey, ez});
                            const float planeSigned =
                                mirPlaneNx * mcx + mirPlaneNy * mcy + mirPlaneNz * mcz + mirPlaneDCamRel;
                            const float planeExtent =
                                mirAbsN[0] * ex + mirAbsN[1] * ey + mirAbsN[2] * ez;
                            bool inMirrorFrustum =
                                (!draw.hasLocalCenter || mirDistSq <= (64.0f * 64.0f) || maxMirExt >= 0.35f) &&
                                (!hasValidMirrorPlane || (planeSigned + planeExtent > 0.02f));
                            if (inMirrorFrustum && hasValidMirrorFrustumPlanes)
                            {
                                const float mhx = ex + 2.0f;
                                const float mhy = ey + 2.0f;
                                const float mhz = ez + 2.0f;
                                const float mClipW =
                                    mirVpMat[12] * mcx + mirVpMat[13] * mcy + mirVpMat[14] * mcz + mirVpMat[15];
                                if (mClipW + mirFrAbsW[0] * mhx + mirFrAbsW[1] * mhy + mirFrAbsW[2] * mhz < 0.0f)
                                {
                                    inMirrorFrustum = false;
                                }
                                else
                                {
                                    const float mClipX =
                                        mirVpMat[0] * mcx + mirVpMat[1] * mcy + mirVpMat[2] * mcz + mirVpMat[3];
                                    if ((mClipW + mClipX) + mirFrAbsLeft[0] * mhx + mirFrAbsLeft[1] * mhy + mirFrAbsLeft[2] * mhz < 0.0f ||
                                        (mClipW - mClipX) + mirFrAbsRight[0] * mhx + mirFrAbsRight[1] * mhy + mirFrAbsRight[2] * mhz < 0.0f)
                                    {
                                        inMirrorFrustum = false;
                                    }
                                    else
                                    {
                                        const float mClipY =
                                            mirVpMat[4] * mcx + mirVpMat[5] * mcy + mirVpMat[6] * mcz + mirVpMat[7];
                                        if ((mClipW + mClipY) + mirFrAbsBottom[0] * mhx + mirFrAbsBottom[1] * mhy + mirFrAbsBottom[2] * mhz < 0.0f ||
                                            (mClipW - mClipY) + mirFrAbsTop[0] * mhx + mirFrAbsTop[1] * mhy + mirFrAbsTop[2] * mhz < 0.0f)
                                        {
                                            inMirrorFrustum = false;
                                        }
                                    }
                                }
                            }
                            if (inMirrorFrustum)
                            {
                                markSlotTouchedLocal(draw.textureSlot);
                                if (draw.normalTextureSlot != 0u) markSlotTouchedLocal(draw.normalTextureSlot);
                                if (draw.ormTextureSlot != 0u) markSlotTouchedLocal(draw.ormTextureSlot);
                                if (draw.emissiveTextureSlot != 0u) markSlotTouchedLocal(draw.emissiveTextureSlot);
                                const U64 mirSortKey =
                                    (static_cast<U64>(effPipelineKind & 1u) << 63u) |
                                    (1ull << 62u) |
                                    (static_cast<U64>(drawArenaMode & 3u) << 60u) |
                                    (static_cast<U64>(draw.textureSlot & 0x3FFFu) << 32u) |
                                    (static_cast<U64>(draw.normalTextureSlot & 0x3FFFu) << 18u) |
                                    (static_cast<U64>(draw.ormTextureSlot & 0x3FFFu) << 4u) |
                                    static_cast<U64>(draw.emissiveTextureSlot & 0xFu);
                                out.mirrorOnlyOpaqueDraws.push_back({
                                    mirSortKey,
                                    draw.drawId,
                                    di32,
                                    mcx,
                                    mcy,
                                    mcz,
                                    effPipelineKind,
                                    0u,
                                    drawArenaMode,
                                    1u});
                            }
                        }
                    }
                }
                else if (draw.pipelineKind == 2u)
                {
                    if (firedodoIsBayerDitherActive(draw.ditherCoverage255))
                    {
                        out.hasBayerDitherDraws = true;
                    }
                    if (!skipMainCamera)
                    {
                        if (furShellUpsampleActiveThisFrame && draw.isFurShell)
                        {
                            if (!draw.furShellCollapse || !draw.furShellCollapse->isValid)
                            {
                                ++out.furSkipNoCol;
                            }
                            else if (draw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                                     draw.isProxyPerVertexMaterial ||
                                     draw.isPlanarMirrorReceiver ||
                                     draw.isParticle ||
                                     draw.isHudAttachment ||
                                     draw.isWater ||
                                     draw.isTerrain ||
                                     firedodoIsBayerDitherActive(draw.ditherCoverage255))
                            {
                                ++out.furSkipGate;
                            }
                            else
                            {
                                float furDistSq = drawDistSq;
                                if (draw.hasRiggedSortAnchor)
                                {
                                    const float ax = draw.riggedSortAnchorCamRel[0];
                                    const float ay = draw.riggedSortAnchorCamRel[1];
                                    const float az = draw.riggedSortAnchorCamRel[2];
                                    furDistSq = ax * ax + ay * ay + az * az;
                                }
                                else if (!hasPrecomputedCamCenter)
                                {
                                    const float mx = draw.worldMatrixCamRel[3];
                                    const float my = draw.worldMatrixCamRel[7];
                                    const float mz = draw.worldMatrixCamRel[11];
                                    furDistSq = mx * mx + my * my + mz * mz;
                                }
                                const float furDistM = (std::isfinite(furDistSq) && furDistSq >= 0.0f) ? std::sqrt(furDistSq) : 1e9f;
                                const U32 furShellN = firedodo_d3d12_fur_shell_class::computeFurUpsampleShellCount(
                                    furDistM,
                                    draw.furShellCollapse->authoredShellCount,
                                    draw.furShellCollapse->isCollapsedSingleFace);
                                if (furShellN > 0u)
                                {
                                    DirectNativePresentTlsState::FurShellUpsampleEntry fe{};
                                    fe.drawIdx = di32;
                                    fe.shellCount = furShellN;
                                    fe.arenaMode = drawArenaMode;
                                    fe.useCollapsedIb = (!draw.furShellMultiTexSubDraw &&
                                                         draw.furShellCollapse->isCollapsedSingleFace &&
                                                         !draw.furShellCollapse->collapsedIndices.empty())
                                        ? 1u : 0u;
                                    fe.distSq = furDistSq;
                                    out.furShellUpsampleDraws.push_back(fe);
                                    continue;
                                }
                                ++out.furSkipFar;
                            }
                        }
                        if (hashedHairAlphaActiveThisFrame && firedodoIsEligibleHashedAlphaDraw(draw))
                        {
                            U32 hashedQuantDist = 2048u;
                            if (hasPrecomputedCamCenter && std::isfinite(drawDistSq) && drawDistSq >= 0.0f)
                            {
                                hashedQuantDist = std::min<U32>(3583u, static_cast<U32>(std::sqrt(drawDistSq) * 8.0f));
                            }
                            const U8 hashedHasCullBounds = (!draw.isTerrain && draw.hasLocalCenter &&
                                std::isfinite(cx) && std::isfinite(cy) && std::isfinite(cz) &&
                                (draw.worldHalfExtents[0] + draw.worldHalfExtents[1] + draw.worldHalfExtents[2]) > 0.001f)
                                ? 1u
                                : 0u;
                            const U64 hashedSortKey =
                                (1ull << 63u) |
                                (1ull << 62u) |
                                (static_cast<U64>(hashedQuantDist & 0xFFFu) << 50u) |
                                (static_cast<U64>(drawArenaMode & 3u) << 46u) |
                                (static_cast<U64>(draw.textureSlot & 0x3FFFu) << 32u) |
                                (static_cast<U64>(draw.normalTextureSlot & 0x3FFFu) << 18u) |
                                (static_cast<U64>(draw.ormTextureSlot & 0x3FFFu) << 4u) |
                                static_cast<U64>(draw.emissiveTextureSlot & 0xFu);
                            out.opaqueDraws.push_back({
                                hashedSortKey,
                                draw.drawId,
                                di32,
                                cx,
                                cy,
                                cz,
                                1u,
                                0u,
                                drawArenaMode,
                                hashedHasCullBounds});
                        }
                        else
                        {
                            const bool wboitEligible = wboitActiveThisFrame &&
                                firedodoIsEligibleWboitDraw(draw, draw.isPlanarMirrorReceiver);
                            if (!wboitEligible)
                            {
                                out.hasNonWboitAlphaDraws = true;
                            }
                            float alphaDistSq = drawDistSq;
                        float alphaCz = cz;
                        if (draw.hasRiggedSortAnchor)
                        {
                            const float ax = draw.riggedSortAnchorCamRel[0];
                            const float ay = draw.riggedSortAnchorCamRel[1];
                            alphaCz = draw.riggedSortAnchorCamRel[2];
                            alphaDistSq = ax * ax + ay * ay + alphaCz * alphaCz;
                        }
                        else if (!hasPrecomputedCamCenter)
                        {
                            const auto& m = draw.worldMatrixCamRel;
                            float acx = m[3];
                            float acy = m[7];
                            alphaCz = m[11];
                            alphaDistSq = acx * acx + acy * acy + alphaCz * alphaCz;
                            if (!draw.useStaticArena && !isGpuSkinnedDraw)
                            {
                                const U32 sampleCount = std::min<U32>(16u, draw.indexCount);
                                const U32 sampleStep = std::max<U32>(1u, draw.indexCount / sampleCount);
                                float sumVx = 0.0f, sumVy = 0.0f, sumVz = 0.0f;
                                U32 validSamples = 0u;
                                const std::size_t baseV = static_cast<std::size_t>(std::max<S32>(0, draw.baseVertex));
                                for (U32 si = 0u; si < draw.indexCount && validSamples < 16u; si += sampleStep)
                                {
                                    const std::size_t vIdx = baseV + static_cast<std::size_t>(activeIndicesRef[draw.firstIndex + si]);
                                    if (vIdx < activeVertsRef.size())
                                    {
                                        sumVx += activeVertsRef[vIdx].position[0];
                                        sumVy += activeVertsRef[vIdx].position[1];
                                        sumVz += activeVertsRef[vIdx].position[2];
                                        ++validSamples;
                                    }
                                }
                                if (validSamples > 0u)
                                {
                                    const float invSamples = 1.0f / static_cast<float>(validSamples);
                                    const float vx = sumVx * invSamples;
                                    const float vy = sumVy * invSamples;
                                    const float vz = sumVz * invSamples;
                                    acx = vx * m[0] + vy * m[1] + vz * m[2] + m[3];
                                    acy = vx * m[4] + vy * m[5] + vz * m[6] + m[7];
                                    alphaCz = vx * m[8] + vy * m[9] + vz * m[10] + m[11];
                                    alphaDistSq = acx * acx + acy * acy + alphaCz * alphaCz;
                                }
                            }
                        }
                        const U32 entryAlphaOrder = foldAlphaGroupOrder ? draw.alphaGroupOrder : 0u;
                        if (entryAlphaOrder != 0u)
                        {
                            ++out.rankedAlphaCount;
                        }
                        const float alphaDist = (!std::isnan(alphaDistSq) && std::isfinite(alphaDistSq) && alphaDistSq > 0.0f)
                            ? std::sqrt(alphaDistSq)
                            : 0.0f;
                        const U64 distMmBucket = static_cast<U64>(
                            std::floor(static_cast<double>(alphaDist) * 1000.0 + 0.5));
                        const U32 effGroupOrder = (draw.alphaGroupOrder != 0u)
                            ? draw.alphaGroupOrder
                            : UINT32_MAX;
                        const U8 isPartDraw =
                            (draw.isParticle || (draw.materialFlags & kMatFlagParticleDraw) != 0u) ? 1u : 0u;
                            out.alphaDraws.push_back({
                                alphaDistSq,
                                alphaCz,
                                distMmBucket,
                                distMmBucket,
                                draw.spatialGroupKey,
                                effGroupOrder,
                                entryAlphaOrder,
                                draw.riggedAvatarId,
                                draw.riggedSubmeshOrder,
                                draw.drawId,
                                di32,
                                isPartDraw,
                                static_cast<U8>(std::isnan(alphaDistSq) ? 1u : 0u)});
                        }
                    }
                    else if (planarMirrorTargetsReadyThisFrame &&
                             !draw.isPlanarMirrorReceiver &&
                             (draw.materialFlags & kMatFlagPlanarMirrorReceiver) == 0u &&
                             !draw.isTerrain &&
                             !draw.isWater)
                    {
                        float mcx = cx;
                        float mcy = cy;
                        float mcz = cz;
                        float mirDistSq = drawDistSq;
                        if (draw.hasRiggedSortAnchor)
                        {
                            mcx = draw.riggedSortAnchorCamRel[0];
                            mcy = draw.riggedSortAnchorCamRel[1];
                            mcz = draw.riggedSortAnchorCamRel[2];
                            mirDistSq = mcx * mcx + mcy * mcy + mcz * mcz;
                        }
                        else if (!hasPrecomputedCamCenter)
                        {
                            mcx = draw.worldMatrixCamRel[3];
                            mcy = draw.worldMatrixCamRel[7];
                            mcz = draw.worldMatrixCamRel[11];
                            mirDistSq = mcx * mcx + mcy * mcy + mcz * mcz;
                        }
                        const bool isMirrorHashedHair =
                            hashedHairAlphaActiveThisFrame && firedodoIsEligibleHashedAlphaDraw(draw);
                        const float maxMirDistSq = isMirrorHashedHair ? (128.0f * 128.0f) : (96.0f * 96.0f);
                        if (mirDistSq <= maxMirDistSq)
                        {
                            const float ex = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[0]) : 1.5f;
                            const float ey = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[1]) : 1.5f;
                            const float ez = draw.hasLocalCenter ? std::max(0.0f, draw.worldHalfExtents[2]) : 1.5f;
                            const float planeSigned =
                                mirPlaneNx * mcx + mirPlaneNy * mcy + mirPlaneNz * mcz + mirPlaneDCamRel;
                            const float planeExtent =
                                mirAbsN[0] * ex + mirAbsN[1] * ey + mirAbsN[2] * ez;
                            bool inMirrorFrustum = !hasValidMirrorPlane ||
                                (isMirrorHashedHair
                                     ? (planeSigned + planeExtent > 0.02f)
                                     : (planeSigned + planeExtent > 0.02f && planeSigned - planeExtent <= 64.0f));
                            if (inMirrorFrustum && hasValidMirrorFrustumPlanes)
                            {
                                const float mhx = ex + 2.0f;
                                const float mhy = ey + 2.0f;
                                const float mhz = ez + 2.0f;
                                const float mClipW =
                                    mirVpMat[12] * mcx + mirVpMat[13] * mcy + mirVpMat[14] * mcz + mirVpMat[15];
                                if (mClipW + mirFrAbsW[0] * mhx + mirFrAbsW[1] * mhy + mirFrAbsW[2] * mhz < 0.0f)
                                {
                                    inMirrorFrustum = false;
                                }
                                else
                                {
                                    const float mClipX =
                                        mirVpMat[0] * mcx + mirVpMat[1] * mcy + mirVpMat[2] * mcz + mirVpMat[3];
                                    if ((mClipW + mClipX) + mirFrAbsLeft[0] * mhx + mirFrAbsLeft[1] * mhy + mirFrAbsLeft[2] * mhz < 0.0f ||
                                        (mClipW - mClipX) + mirFrAbsRight[0] * mhx + mirFrAbsRight[1] * mhy + mirFrAbsRight[2] * mhz < 0.0f)
                                    {
                                        inMirrorFrustum = false;
                                    }
                                    else
                                    {
                                        const float mClipY =
                                            mirVpMat[4] * mcx + mirVpMat[5] * mcy + mirVpMat[6] * mcz + mirVpMat[7];
                                        if ((mClipW + mClipY) + mirFrAbsBottom[0] * mhx + mirFrAbsBottom[1] * mhy + mirFrAbsBottom[2] * mhz < 0.0f ||
                                            (mClipW - mClipY) + mirFrAbsTop[0] * mhx + mirFrAbsTop[1] * mhy + mirFrAbsTop[2] * mhz < 0.0f)
                                        {
                                            inMirrorFrustum = false;
                                        }
                                    }
                                }
                            }
                            if (inMirrorFrustum)
                            {
                                markSlotTouchedLocal(draw.textureSlot);
                                if (draw.normalTextureSlot != 0u) markSlotTouchedLocal(draw.normalTextureSlot);
                                if (draw.ormTextureSlot != 0u) markSlotTouchedLocal(draw.ormTextureSlot);
                                if (draw.emissiveTextureSlot != 0u) markSlotTouchedLocal(draw.emissiveTextureSlot);
                                if (isMirrorHashedHair)
                                {
                                    const U64 mirSortKey =
                                        (1ull << 63u) |
                                        (1ull << 62u) |
                                        (static_cast<U64>(drawArenaMode & 3u) << 60u) |
                                        (static_cast<U64>(draw.textureSlot & 0x3FFFu) << 32u) |
                                        (static_cast<U64>(draw.normalTextureSlot & 0x3FFFu) << 18u) |
                                        (static_cast<U64>(draw.ormTextureSlot & 0x3FFFu) << 4u) |
                                        static_cast<U64>(draw.emissiveTextureSlot & 0xFu);
                                    out.mirrorOnlyOpaqueDraws.push_back({
                                        mirSortKey,
                                        draw.drawId,
                                        di32,
                                        mcx,
                                        mcy,
                                        mcz,
                                        1u,
                                        0u,
                                        drawArenaMode,
                                        1u});
                                }
                                else
                                {
                                    const float mirAlphaDist = (!std::isnan(mirDistSq) && std::isfinite(mirDistSq) && mirDistSq > 0.0f)
                                        ? std::sqrt(mirDistSq)
                                        : 0.0f;
                                    const U64 mirDistMmBucket = static_cast<U64>(
                                        std::floor(static_cast<double>(mirAlphaDist) * 1000.0 + 0.5));
                                    const U8 isPartDraw =
                                        (draw.isParticle || (draw.materialFlags & kMatFlagParticleDraw) != 0u) ? 1u : 0u;
                                    out.mirrorOnlyAlphaDraws.push_back({
                                        mirDistSq,
                                        mcz,
                                        mirDistMmBucket,
                                        mirDistMmBucket,
                                        draw.spatialGroupKey,
                                        (draw.alphaGroupOrder != 0u) ? draw.alphaGroupOrder : UINT32_MAX,
                                        0u,
                                        draw.riggedAvatarId,
                                        draw.riggedSubmeshOrder,
                                        draw.drawId,
                                        di32,
                                        isPartDraw,
                                        static_cast<U8>(std::isnan(mirDistSq) ? 1u : 0u)});
                                }
                            }
                        }
                    }
                    // Include alpha-cutout plants/ferns/lilypads AND rigged hair cores (Legacy & glTF PBR) with high base alpha.
                    // Exclude unlit/fullbright/particle clouds (kMatFlagUnlitFullbright) so avatar clouds NEVER cast 0.35-cutoff CSM shadows!
                    const bool isRiggedAlphaShadowCaster = (draw.materialFlags & 128u) != 0u;
                    if (gpuCsmIndirectWant)
                    {
                        if (!draw.isTerrain &&
                            (draw.materialFlags & kMatFlagUnlitFullbright) == 0u &&
                            (((draw.materialFlags & 32u) == 0u) || isRiggedAlphaShadowCaster) &&
                            firedodoIsWorldTexSrvSlot(draw.textureSlot) &&
                            draw.baseColor[3] >= 0.65f)
                        {
                            classifyGpuCsmCandidateFastLocal(
                                draw, di, di32, drawArenaMode, true, skipMainCamera,
                                cx, cy, cz, drawDistSq, hasPrecomputedCamCenter);
                        }
                    }
                    else
                    {
                    float shCx = cx;
                    float shCy = cy;
                    float shCz = cz;
                    float shDistSq = drawDistSq;
                    if (!hasPrecomputedCamCenter)
                    {
                        if (draw.hasRiggedSortAnchor)
                        {
                            shCx = draw.riggedSortAnchorCamRel[0];
                            shCy = draw.riggedSortAnchorCamRel[1];
                            shCz = draw.riggedSortAnchorCamRel[2];
                        }
                        else
                        {
                            shCx = draw.worldMatrixCamRel[3];
                            shCy = draw.worldMatrixCamRel[7];
                            shCz = draw.worldMatrixCamRel[11];
                        }
                        shDistSq = shCx * shCx + shCy * shCy + shCz * shCz;
                    }
                    bool allowAlphaCsmForDraw = false;
                    bool allowAlphaProjForDraw = false;
                    const float maxRiggedAlphaShDistSq = denseClubShadowScene ? (9.0f * 9.0f) : 144.0f;
                    if (!draw.isTerrain &&
                        (draw.materialFlags & kMatFlagUnlitFullbright) == 0u &&
                        (((draw.materialFlags & 32u) == 0u) || isRiggedAlphaShadowCaster) &&
                        (!isRiggedAlphaShadowCaster || shDistSq <= maxRiggedAlphaShDistSq) &&
                        firedodoIsWorldTexSrvSlot(draw.textureSlot) &&
                        draw.baseColor[3] >= 0.65f &&
                        isShadowCasterEligibleLocal(
                            draw, shCx, shCy, shCz, shDistSq, true, allowAlphaCsmForDraw, allowAlphaProjForDraw))
                    {
                        const U8 alphaCsmMask = allowAlphaCsmForDraw ? computeDrawCsmCascadeMaskLocal(draw) : 0u;
                        csmCascadeMaskPtr[di] = alphaCsmMask;
                        if (alphaCsmMask == 0u && !allowAlphaProjForDraw)
                        {
                            ++out.shadowCulledCount;
                        }
                        else
                        {
                            if (skipMainCamera)
                            {
                                markSlotTouchedLocal(draw.textureSlot);
                            }
                            const bool effectiveAlphaDynamicShadow =
                                draw.isDynamicShadowCaster ||
                                (drawEffectiveDynamicPtr != nullptr && di < drawEffectiveDynamicCount && drawEffectiveDynamicPtr[di] != 0u);
                            if (draw.useStaticArena && !effectiveAlphaDynamicShadow)
                            {
                                out.staticMaskedShadow.push_back(di32);
                            }
                            else
                            {
                                out.dynamicMaskedShadow.push_back(di32);
                            }
                        }
                    }
                    }
                }
            }
        };

        WorldSlotBitset mergedTouchedSlots{};
        WorldSlotBitset mergedRoleUpgradeSlots{};
        U64 mergedDxrDigestSum = 0u;
        U64 mergedDxrDigestXor = 0u;
        U64 mergedDxrCandCount = 0u;
        constexpr std::size_t kMinParallelClassifyDraws = 512u;
        constexpr std::size_t kClassifyChunkDraws = 512u;
        if (totalDraws >= std::max<std::size_t>(kMinParallelClassifyDraws, kClassifyChunkDraws * 2u))
        {
            static std::vector<ClassifyChunkOut> sClassifyChunks;
            const std::size_t maxParallelChunks = recordCacheOptEnabled()
                ? std::clamp<std::size_t>(
                      static_cast<std::size_t>(FiredodoD3D12MultiCorePool::instance().workerCount()),
                      2u,
                      8u)
                : 16u;
            const std::size_t numChunks = std::min<std::size_t>(
                maxParallelChunks,
                (totalDraws + kClassifyChunkDraws - 1u) / kClassifyChunkDraws);
            const std::size_t drawsPerChunk = (totalDraws + numChunks - 1u) / numChunks;
            if (sClassifyChunks.size() < numChunks)
            {
                sClassifyChunks.resize(numChunks);
            }
            ClassifyChunkOut* const classifyChunksPtr = sClassifyChunks.data();
            const std::size_t classifyChunksCap = sClassifyChunks.size();
            FiredodoD3D12MultiCorePool::instance().parallelFor(
                numChunks, [&](std::size_t ci) noexcept {
                    if (ci >= classifyChunksCap) return;
                    auto& chunk = classifyChunksPtr[ci];
                    chunk.clear();
                    const std::size_t dBeg = ci * drawsPerChunk;
                    const std::size_t dEnd = std::min<std::size_t>(totalDraws, dBeg + drawsPerChunk);
                    if (dBeg < dEnd)
                    {
                        chunk.opaqueDraws.reserve(dEnd - dBeg);
                        classifyDrawRange(dBeg, dEnd, chunk);
                        if (chunk.opaqueDraws.size() > 1u &&
                            (!recordCacheOptEnabled() ||
                             !std::is_sorted(chunk.opaqueDraws.begin(), chunk.opaqueDraws.end(), opaqueStateOrder)))
                        {
                            std::sort(chunk.opaqueDraws.begin(), chunk.opaqueDraws.end(), opaqueStateOrder);
                        }
                    }
                }, cpuProbe);
            sP23CoreDiag.parallelOpaqueChunkSortsLastFrame.store(
                static_cast<U32>(numChunks), std::memory_order_relaxed);
            std::array<std::size_t, 17> opaqueRunOffsets{};
            std::size_t numOpaqueRuns = 0u;
            opaqueRunOffsets[0] = 0u;
            for (std::size_t ci = 0u; ci < numChunks; ++ci)
            {
                const auto& chunk = classifyChunksPtr[ci];
                sStaticOpaqueShadowDraws.insert(
                    sStaticOpaqueShadowDraws.end(),
                    chunk.staticOpaqueShadow.begin(),
                    chunk.staticOpaqueShadow.end());
                sDynamicOpaqueShadowDraws.insert(
                    sDynamicOpaqueShadowDraws.end(),
                    chunk.dynamicOpaqueShadow.begin(),
                    chunk.dynamicOpaqueShadow.end());
                sStaticMaskedShadowDraws.insert(
                    sStaticMaskedShadowDraws.end(),
                    chunk.staticMaskedShadow.begin(),
                    chunk.staticMaskedShadow.end());
                sDynamicMaskedShadowDraws.insert(
                    sDynamicMaskedShadowDraws.end(),
                    chunk.dynamicMaskedShadow.begin(),
                    chunk.dynamicMaskedShadow.end());
                for (U32 sci = 0u; sci < kDirectNativeCsmCascadeCount; ++sci)
                {
                    sStaticOpaqueShadowByCascade[sci].insert(
                        sStaticOpaqueShadowByCascade[sci].end(),
                        chunk.staticOpaqueShadowByCascade[sci].begin(),
                        chunk.staticOpaqueShadowByCascade[sci].end());
                }
                for (U32 sci = 0u; sci < kDirectNativeCsmStaticCacheCascadeCount; ++sci)
                {
                    precomputedOpaqueStaticCount[sci] += chunk.csmOpaqueStaticCount[sci];
                    precomputedStaticOpaqueSum[sci] += chunk.staticOpaqueCastersSum[sci];
                    precomputedStaticOpaqueXor[sci] ^= chunk.staticOpaqueCastersXor[sci];
                }
                mergedDxrDigestSum += chunk.dxrStaticDigestSum;
                mergedDxrDigestXor ^= chunk.dxrStaticDigestXor;
                mergedDxrCandCount += chunk.dxrStaticCandCount;
                if (gpuCsmIndirectWant)
                {
                    firedodo_d3d12_csm_indirect::mergeCsmCandidateDigest(csmGpuDigest, chunk.csmGpuDigest);
                }
                if (!chunk.opaqueDraws.empty())
                {
                    sSortedOpaqueDraws.insert(
                        sSortedOpaqueDraws.end(),
                        chunk.opaqueDraws.begin(),
                        chunk.opaqueDraws.end());
                    opaqueRunOffsets[++numOpaqueRuns] = sSortedOpaqueDraws.size();
                }
                sMirrorOnlyOpaqueDraws.insert(
                    sMirrorOnlyOpaqueDraws.end(),
                    chunk.mirrorOnlyOpaqueDraws.begin(),
                    chunk.mirrorOnlyOpaqueDraws.end());
                sWaterDrawIndices.insert(
                    sWaterDrawIndices.end(),
                    chunk.waterDraws.begin(),
                    chunk.waterDraws.end());
                sWaterExclusionDrawIndices.insert(
                    sWaterExclusionDrawIndices.end(),
                    chunk.waterExclusionDraws.begin(),
                    chunk.waterExclusionDraws.end());
                sSortedAlphaDraws.insert(
                    sSortedAlphaDraws.end(),
                    chunk.alphaDraws.begin(),
                    chunk.alphaDraws.end());
                sMirrorOnlyAlphaDraws.insert(
                    sMirrorOnlyAlphaDraws.end(),
                    chunk.mirrorOnlyAlphaDraws.begin(),
                    chunk.mirrorOnlyAlphaDraws.end());
                sFurShellUpsampleDraws.insert(
                    sFurShellUpsampleDraws.end(),
                    chunk.furShellUpsampleDraws.begin(),
                    chunk.furShellUpsampleDraws.end());
                for (std::size_t w = 0u; w < kWorldBitWords; ++w)
                {
                    mergedTouchedSlots[w] |= chunk.touchedSlots[w];
                    mergedRoleUpgradeSlots[w] |= chunk.roleUpgradeSlots[w];
                }
                perf.shadowCulledCount += chunk.shadowCulledCount;
                perf.textureKeyRejectChecks += chunk.textureKeyRejectChecks;
                furFlaggedDrawsThisFrame += chunk.furFlaggedDraws;
                furSkipNoColThisFrame += chunk.furSkipNoCol;
                furSkipGateThisFrame += chunk.furSkipGate;
                furSkipFarThisFrame += chunk.furSkipFar;
                rankedOpaqueDrawCount += chunk.rankedOpaqueCount;
                rankedAlphaDrawCount += chunk.rankedAlphaCount;
                if (chunk.hasBayerDitherDraws) anyBayerDitherActiveThisFrame = true;
                if (chunk.hasTexMatrixDraws) anyTexMatrixDrawsThisFrame = true;
                if (chunk.hasNonWboitAlphaDraws) hasNonWboitAlphaDrawsThisFrame = true;
            }
            if (numOpaqueRuns > 1u)
            {
                sOpaqueMergeScratch.resize(sSortedOpaqueDraws.size());
                while (numOpaqueRuns > 1u)
                {
                    std::size_t nextRuns = 0u;
                    std::array<std::size_t, 17> nextOffsets{};
                    nextOffsets[0] = 0u;
                    const std::size_t pairCount = (numOpaqueRuns + 1u) / 2u;
                    if (recordCacheOptEnabled() && pairCount >= 2u && sSortedOpaqueDraws.size() >= 1024u)
                    {
                        for (std::size_t pi = 0u; pi < pairCount; ++pi)
                        {
                            const std::size_t ri = pi * 2u;
                            nextOffsets[++nextRuns] = (ri + 1u < numOpaqueRuns)
                                ? opaqueRunOffsets[ri + 2u]
                                : opaqueRunOffsets[ri + 1u];
                        }
                        const OpaqueSortEntry* const srcBase = sSortedOpaqueDraws.data();
                        OpaqueSortEntry* const dstBase = sOpaqueMergeScratch.data();
                        FiredodoD3D12MultiCorePool::instance().parallelFor(
                            pairCount, [&](std::size_t pi) noexcept {
                                const std::size_t ri = pi * 2u;
                                const std::size_t b0 = opaqueRunOffsets[ri];
                                const std::size_t e0 = opaqueRunOffsets[ri + 1u];
                                if (ri + 1u < numOpaqueRuns)
                                {
                                    const std::size_t e1 = opaqueRunOffsets[ri + 2u];
                                    std::merge(
                                        srcBase + b0,
                                        srcBase + e0,
                                        srcBase + e0,
                                        srcBase + e1,
                                        dstBase + b0,
                                        opaqueStateOrder);
                                }
                                else
                                {
                                    std::copy(srcBase + b0, srcBase + e0, dstBase + b0);
                                }
                            }, cpuProbe);
                    }
                    else
                    {
                        for (std::size_t ri = 0u; ri < numOpaqueRuns; ri += 2u)
                        {
                            const std::size_t b0 = opaqueRunOffsets[ri];
                            const std::size_t e0 = opaqueRunOffsets[ri + 1u];
                            if (ri + 1u < numOpaqueRuns)
                            {
                                const std::size_t e1 = opaqueRunOffsets[ri + 2u];
                                std::merge(
                                    sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(b0),
                                    sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(e0),
                                    sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(e0),
                                    sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(e1),
                                    sOpaqueMergeScratch.begin() + static_cast<std::ptrdiff_t>(b0),
                                    opaqueStateOrder);
                                nextOffsets[++nextRuns] = e1;
                            }
                            else
                            {
                                std::copy(
                                    sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(b0),
                                    sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(e0),
                                    sOpaqueMergeScratch.begin() + static_cast<std::ptrdiff_t>(b0));
                                nextOffsets[++nextRuns] = e0;
                            }
                        }
                    }
                    sSortedOpaqueDraws.swap(sOpaqueMergeScratch);
                    opaqueRunOffsets = nextOffsets;
                    numOpaqueRuns = nextRuns;
                }
            }
            opaqueDrawsAlreadySorted = true;
        }
        else
        {
            sP23CoreDiag.parallelOpaqueChunkSortsLastFrame.store(0u, std::memory_order_relaxed);
            static thread_local ClassifyChunkOut sSingleChunk;
            sSingleChunk.clear();
            classifyDrawRange(0u, totalDraws, sSingleChunk);
            sStaticOpaqueShadowDraws.swap(sSingleChunk.staticOpaqueShadow);
            sDynamicOpaqueShadowDraws.swap(sSingleChunk.dynamicOpaqueShadow);
            sStaticMaskedShadowDraws.swap(sSingleChunk.staticMaskedShadow);
            sDynamicMaskedShadowDraws.swap(sSingleChunk.dynamicMaskedShadow);
            for (U32 sci = 0u; sci < kDirectNativeCsmCascadeCount; ++sci)
            {
                sStaticOpaqueShadowByCascade[sci].swap(sSingleChunk.staticOpaqueShadowByCascade[sci]);
            }
            precomputedOpaqueStaticCount = sSingleChunk.csmOpaqueStaticCount;
            precomputedStaticOpaqueSum = sSingleChunk.staticOpaqueCastersSum;
            precomputedStaticOpaqueXor = sSingleChunk.staticOpaqueCastersXor;
            mergedDxrDigestSum = sSingleChunk.dxrStaticDigestSum;
            mergedDxrDigestXor = sSingleChunk.dxrStaticDigestXor;
            mergedDxrCandCount = sSingleChunk.dxrStaticCandCount;
            if (gpuCsmIndirectWant)
            {
                csmGpuDigest = sSingleChunk.csmGpuDigest;
            }
            sSortedOpaqueDraws.swap(sSingleChunk.opaqueDraws);
            sMirrorOnlyOpaqueDraws.swap(sSingleChunk.mirrorOnlyOpaqueDraws);
            sWaterDrawIndices.swap(sSingleChunk.waterDraws);
            sWaterExclusionDrawIndices.swap(sSingleChunk.waterExclusionDraws);
            sSortedAlphaDraws.swap(sSingleChunk.alphaDraws);
            sMirrorOnlyAlphaDraws.swap(sSingleChunk.mirrorOnlyAlphaDraws);
            sFurShellUpsampleDraws.swap(sSingleChunk.furShellUpsampleDraws);
            mergedTouchedSlots = sSingleChunk.touchedSlots;
            mergedRoleUpgradeSlots = sSingleChunk.roleUpgradeSlots;
            perf.shadowCulledCount += sSingleChunk.shadowCulledCount;
            perf.textureKeyRejectChecks += sSingleChunk.textureKeyRejectChecks;
            furFlaggedDrawsThisFrame = sSingleChunk.furFlaggedDraws;
            furSkipNoColThisFrame = sSingleChunk.furSkipNoCol;
            furSkipGateThisFrame = sSingleChunk.furSkipGate;
            furSkipFarThisFrame = sSingleChunk.furSkipFar;
            rankedOpaqueDrawCount = sSingleChunk.rankedOpaqueCount;
            rankedAlphaDrawCount = sSingleChunk.rankedAlphaCount;
            if (sSingleChunk.hasBayerDitherDraws) anyBayerDitherActiveThisFrame = true;
            if (sSingleChunk.hasTexMatrixDraws) anyTexMatrixDrawsThisFrame = true;
            if (sSingleChunk.hasNonWboitAlphaDraws) hasNonWboitAlphaDrawsThisFrame = true;
        }

        // Enforce the per-frame 1024-draw budget BEFORE packet prep by returning farthest overflow
        // fur draws cleanly back to standard Alpha/Mask queues (zero dropped draws!).
        if (sFurShellUpsampleDraws.size() > firedodo_d3d12_fur_shell_class::kMaxFurUpsampleDrawsPerFrame)
        {
            std::nth_element(
                sFurShellUpsampleDraws.begin(),
                sFurShellUpsampleDraws.begin() + firedodo_d3d12_fur_shell_class::kMaxFurUpsampleDrawsPerFrame,
                sFurShellUpsampleDraws.end(),
                [](const auto& a, const auto& b) noexcept { return a.distSq < b.distSq; });
            for (std::size_t fi = firedodo_d3d12_fur_shell_class::kMaxFurUpsampleDrawsPerFrame;
                 fi < sFurShellUpsampleDraws.size(); ++fi)
            {
                const auto& ov = sFurShellUpsampleDraws[fi];
                if (ov.drawIdx >= activeDrawsRef.size()) continue;
                const auto& draw = activeDrawsRef[ov.drawIdx];
                const float mx = draw.hasRiggedSortAnchor ? draw.riggedSortAnchorCamRel[0] : draw.worldMatrixCamRel[3];
                const float my = draw.hasRiggedSortAnchor ? draw.riggedSortAnchorCamRel[1] : draw.worldMatrixCamRel[7];
                const float mz = draw.hasRiggedSortAnchor ? draw.riggedSortAnchorCamRel[2] : draw.worldMatrixCamRel[11];
                if (draw.pipelineKind == 1u)
                {
                    const U32 qDist = std::min<U32>(
                        3583u,
                        static_cast<U32>(std::sqrt(std::max(ov.distSq, 0.0f)) * 8.0f));
                    const U64 sortKey =
                        (1ull << 63u) |
                        (static_cast<U64>(qDist & 0xFFFu) << 50u) |
                        (static_cast<U64>(ov.arenaMode & 3u) << 46u) |
                        (static_cast<U64>(draw.textureSlot & 0x3FFFu) << 32u) |
                        (static_cast<U64>(draw.normalTextureSlot & 0x3FFFu) << 18u) |
                        (static_cast<U64>(draw.ormTextureSlot & 0x3FFFu) << 4u) |
                        static_cast<U64>(draw.emissiveTextureSlot & 0xFu);
                    sSortedOpaqueDraws.push_back({
                        sortKey, draw.drawId, ov.drawIdx, mx, my, mz, 1u, 0u, static_cast<U8>(ov.arenaMode), 0u});
                }
                else
                {
                    const U32 entryAlphaOrder = foldAlphaGroupOrder ? draw.alphaGroupOrder : 0u;
                    if (entryAlphaOrder != 0u)
                    {
                        ++rankedAlphaDrawCount;
                    }
                    const float alphaDist = (!std::isnan(ov.distSq) && std::isfinite(ov.distSq) && ov.distSq > 0.0f)
                        ? std::sqrt(ov.distSq)
                        : 0.0f;
                    const U64 distMmBucket = static_cast<U64>(
                        std::floor(static_cast<double>(alphaDist) * 1000.0 + 0.5));
                    const U32 effGroupOrder = (draw.alphaGroupOrder != 0u)
                        ? draw.alphaGroupOrder
                        : UINT32_MAX;
                    const U8 isPartDraw =
                        (draw.isParticle || (draw.materialFlags & kMatFlagParticleDraw) != 0u) ? 1u : 0u;
                    sSortedAlphaDraws.push_back({
                        ov.distSq,
                        mz,
                        distMmBucket,
                        distMmBucket,
                        draw.spatialGroupKey,
                        effGroupOrder,
                        entryAlphaOrder,
                        draw.riggedAvatarId,
                        draw.riggedSubmeshOrder,
                        draw.drawId,
                        ov.drawIdx,
                        isPartDraw,
                        static_cast<U8>(std::isnan(ov.distSq) ? 1u : 0u)});
                    hasNonWboitAlphaDrawsThisFrame = true;
                }
            }
            sFurShellUpsampleDraws.resize(firedodo_d3d12_fur_shell_class::kMaxFurUpsampleDrawsPerFrame);
        }

        {
            WorldTexRegistryLockGuard regLock(st);
            for (std::size_t wordIdx = 0u; wordIdx < kWorldBitWords; ++wordIdx)
            {
                U64 w = mergedTouchedSlots[wordIdx];
                while (w != 0u)
                {
                    unsigned long bit = 0ul;
                    _BitScanForward64(&bit, w);
                    w &= (w - 1ull);
                    const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                    if (wi < kDirectNativeWorldTexSlotCount &&
                        st.directPresentWorldTexLastUsedFrame[wi] != curFrameForEvict)
                    {
                        st.directPresentWorldTexLastUsedFrame[wi] = curFrameForEvict;
                        st.directPresentWorldTexLru[wi] = ++st.directPresentWorldTexLruClock;
                    }
                }
            }
        }
        applyRoleUpgradeBitsetOnMainThread(mergedRoleUpgradeSlots);
        hasPrecomputedStaticOpaqueCsmHash = true;
        if (wantParallelDxrStaticDigest)
        {
            auto mixDigest = [](U64 h, U64 v) noexcept -> U64 {
                h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
                return h;
            };
            U64 dh = 0xCBF29CE484222325ull;
            dh = mixDigest(dh, mergedDxrDigestSum);
            dh = mixDigest(dh, mergedDxrDigestXor);
            dh = mixDigest(dh, mergedDxrCandCount);
            dh = mixDigest(dh, sWorldTexRoleUpgradeEpoch);
            precomputedDxrStaticMaterialDigest = dh;
            precomputedDxrStaticCandCount = mergedDxrCandCount;
            hasPrecomputedDxrStaticDigest = true;
        }
    }
    else
    {
        sP23CoreDiag.parallelOpaqueChunkSortsLastFrame.store(0u, std::memory_order_relaxed);
    }

    // Round 9: Compute tight projected screen-space portal of visible main-camera mirror receiver draws
    // (safe file-scope static written before parallelFor invokes recordShadowPassAndClear).
    sRenderFrameMirrorReceiverPortal.valid = false;
    sRenderFrameMirrorReceiverPortal.hasVisibleReceiver = false;
    sRenderFrameMirrorReceiverPortal.ndcRect[0] = -1.0f;
    sRenderFrameMirrorReceiverPortal.ndcRect[1] = 1.0f;
    sRenderFrameMirrorReceiverPortal.ndcRect[2] = -1.0f;
    sRenderFrameMirrorReceiverPortal.ndcRect[3] = 1.0f;
    if (planarMirrorTargetsReadyThisFrame)
    {
        const auto& mainVp = pktViewProjMatrix;
        const float mainWRowSq = mainVp[12] * mainVp[12] + mainVp[13] * mainVp[13] + mainVp[14] * mainVp[14];
        const bool canProjectMain = (mainWRowSq > 0.25f && mainWRowSq < 4.0f);
        float recMinX = 1.0f;
        float recMaxX = -1.0f;
        float recMinY = 1.0f;
        float recMaxY = -1.0f;
        bool anyVisReceiver = false;
        bool expandFullPortal = !canProjectMain;
        auto accumulateReceiverDraw = [&](U32 di32) noexcept {
            if (di32 >= activeDrawsRef.size()) return;
            const auto& draw = activeDrawsRef[di32];
            if (!draw.isPlanarMirrorReceiver && (draw.materialFlags & kMatFlagPlanarMirrorReceiver) == 0u)
            {
                return;
            }
            anyVisReceiver = true;
            if (expandFullPortal) return;
            if (!draw.hasLocalCenter)
            {
                expandFullPortal = true;
                return;
            }
            const auto& m = draw.worldMatrixCamRel;
            const float cx = m[0] * draw.localCenter[0] + m[1] * draw.localCenter[1] + m[2] * draw.localCenter[2] + m[3];
            const float cy = m[4] * draw.localCenter[0] + m[5] * draw.localCenter[1] + m[6] * draw.localCenter[2] + m[7];
            const float cz = m[8] * draw.localCenter[0] + m[9] * draw.localCenter[1] + m[10] * draw.localCenter[2] + m[11];
            const float ex = std::max(0.05f, draw.worldHalfExtents[0]);
            const float ey = std::max(0.05f, draw.worldHalfExtents[1]);
            const float ez = std::max(0.05f, draw.worldHalfExtents[2]);
            if (std::fabs(cx) <= ex && std::fabs(cy) <= ey && std::fabs(cz) <= ez)
            {
                expandFullPortal = true;
                return;
            }
            constexpr float kRecNearW = 0.05f;
            constexpr int kRecEdges[12][2] = {
                {0, 1}, {2, 3}, {4, 5}, {6, 7},
                {0, 2}, {1, 3}, {4, 6}, {5, 7},
                {0, 4}, {1, 5}, {2, 6}, {3, 7}};
            float rX[8]{}, rY[8]{}, rW[8]{};
            bool rOk[8]{};
            for (int ci = 0; ci < 8; ++ci)
            {
                const float px = cx + ((ci & 4) ? ex : -ex);
                const float py = cy + ((ci & 2) ? ey : -ey);
                const float pz = cz + ((ci & 1) ? ez : -ez);
                rX[ci] = mainVp[0] * px + mainVp[1] * py + mainVp[2] * pz + mainVp[3];
                rY[ci] = mainVp[4] * px + mainVp[5] * py + mainVp[6] * pz + mainVp[7];
                rW[ci] = mainVp[12] * px + mainVp[13] * py + mainVp[14] * pz + mainVp[15];
                rOk[ci] = std::isfinite(rX[ci]) && std::isfinite(rY[ci]) && std::isfinite(rW[ci]);
                if (rOk[ci] && rW[ci] > kRecNearW)
                {
                    const float invW = 1.0f / rW[ci];
                    recMinX = std::min(recMinX, rX[ci] * invW);
                    recMaxX = std::max(recMaxX, rX[ci] * invW);
                    recMinY = std::min(recMinY, rY[ci] * invW);
                    recMaxY = std::max(recMaxY, rY[ci] * invW);
                }
            }
            for (int ei = 0; ei < 12; ++ei)
            {
                const int a = kRecEdges[ei][0];
                const int b = kRecEdges[ei][1];
                if (!rOk[a] || !rOk[b]) continue;
                const bool aFront = (rW[a] > kRecNearW);
                const bool bFront = (rW[b] > kRecNearW);
                if (aFront != bFront)
                {
                    const float denom = rW[b] - rW[a];
                    if (std::fabs(denom) > 1e-6f)
                    {
                        const float t = (kRecNearW - rW[a]) / denom;
                        const float ix = (rX[a] + t * (rX[b] - rX[a])) / kRecNearW;
                        const float iy = (rY[a] + t * (rY[b] - rY[a])) / kRecNearW;
                        if (std::isfinite(ix) && std::isfinite(iy))
                        {
                            recMinX = std::min(recMinX, ix);
                            recMaxX = std::max(recMaxX, ix);
                            recMinY = std::min(recMinY, iy);
                            recMaxY = std::max(recMaxY, iy);
                        }
                    }
                }
            }
        };
        for (const auto& oe : sSortedOpaqueDraws) accumulateReceiverDraw(oe.di);
        for (const auto& ae : sSortedAlphaDraws) accumulateReceiverDraw(ae.di);
        sRenderFrameMirrorReceiverPortal.valid = true;
        sRenderFrameMirrorReceiverPortal.hasVisibleReceiver = anyVisReceiver;
        if (!anyVisReceiver)
        {
            sMirrorOnlyOpaqueDraws.clear();
            sMirrorOnlyAlphaDraws.clear();
        }
        else if (!expandFullPortal && recMinX <= recMaxX && recMinY <= recMaxY)
        {
            recMinX = std::clamp(recMinX - 0.08f, -1.0f, 1.0f);
            recMaxX = std::clamp(recMaxX + 0.08f, -1.0f, 1.0f);
            recMinY = std::clamp(recMinY - 0.08f, -1.0f, 1.0f);
            recMaxY = std::clamp(recMaxY + 0.08f, -1.0f, 1.0f);
            sRenderFrameMirrorReceiverPortal.ndcRect[0] = recMinX;
            sRenderFrameMirrorReceiverPortal.ndcRect[1] = recMaxX;
            sRenderFrameMirrorReceiverPortal.ndcRect[2] = recMinY;
            sRenderFrameMirrorReceiverPortal.ndcRect[3] = recMaxY;
            const auto& mVp = pktPlanarMirrorVp;
            const float mWRowSq = mVp[12] * mVp[12] + mVp[13] * mVp[13] + mVp[14] * mVp[14];
            if ((recMinX > -0.99f || recMaxX < 0.99f || recMinY > -0.99f || recMaxY < 0.99f) &&
                mWRowSq > 0.25f && mWRowSq < 4.0f)
            {
                const float pLeft[3] = {mVp[0] - recMinX * mVp[12], mVp[1] - recMinX * mVp[13], mVp[2] - recMinX * mVp[14]};
                const float pRight[3] = {recMaxX * mVp[12] - mVp[0], recMaxX * mVp[13] - mVp[1], recMaxX * mVp[14] - mVp[2]};
                const float pBot[3] = {mVp[4] - recMinY * mVp[12], mVp[5] - recMinY * mVp[13], mVp[6] - recMinY * mVp[14]};
                const float pTop[3] = {recMaxY * mVp[12] - mVp[4], recMaxY * mVp[13] - mVp[5], recMaxY * mVp[14] - mVp[6]};
                const float pLeftAbs[3] = {std::fabs(pLeft[0]), std::fabs(pLeft[1]), std::fabs(pLeft[2])};
                const float pRightAbs[3] = {std::fabs(pRight[0]), std::fabs(pRight[1]), std::fabs(pRight[2])};
                const float pBotAbs[3] = {std::fabs(pBot[0]), std::fabs(pBot[1]), std::fabs(pBot[2])};
                const float pTopAbs[3] = {std::fabs(pTop[0]), std::fabs(pTop[1]), std::fabs(pTop[2])};
                auto overlapsMirrorPortal = [&](U32 di32, float cx, float cy, float cz) noexcept -> bool {
                    if (di32 >= activeDrawsRef.size()) return false;
                    const auto& d = activeDrawsRef[di32];
                    if (d.isTerrain) return true;
                    const float hx = (d.hasLocalCenter ? std::max(0.0f, d.worldHalfExtents[0]) : 1.5f) + 2.0f;
                    const float hy = (d.hasLocalCenter ? std::max(0.0f, d.worldHalfExtents[1]) : 1.5f) + 2.0f;
                    const float hz = (d.hasLocalCenter ? std::max(0.0f, d.worldHalfExtents[2]) : 1.5f) + 2.0f;
                    const float cw = mVp[12] * cx + mVp[13] * cy + mVp[14] * cz + mVp[15];
                    const float px = mVp[0] * cx + mVp[1] * cy + mVp[2] * cz + mVp[3];
                    if ((px - recMinX * cw) + pLeftAbs[0] * hx + pLeftAbs[1] * hy + pLeftAbs[2] * hz < 0.0f ||
                        (recMaxX * cw - px) + pRightAbs[0] * hx + pRightAbs[1] * hy + pRightAbs[2] * hz < 0.0f)
                    {
                        return false;
                    }
                    const float py = mVp[4] * cx + mVp[5] * cy + mVp[6] * cz + mVp[7];
                    if ((py - recMinY * cw) + pBotAbs[0] * hx + pBotAbs[1] * hy + pBotAbs[2] * hz < 0.0f ||
                        (recMaxY * cw - py) + pTopAbs[0] * hx + pTopAbs[1] * hy + pTopAbs[2] * hz < 0.0f)
                    {
                        return false;
                    }
                    return true;
                };
                if (!sMirrorOnlyOpaqueDraws.empty())
                {
                    std::size_t writeIdx = 0u;
                    for (std::size_t i = 0u; i < sMirrorOnlyOpaqueDraws.size(); ++i)
                    {
                        const auto& e = sMirrorOnlyOpaqueDraws[i];
                        if (overlapsMirrorPortal(e.di, e.cx, e.cy, e.cz))
                        {
                            if (writeIdx != i) sMirrorOnlyOpaqueDraws[writeIdx] = e;
                            ++writeIdx;
                        }
                    }
                    sMirrorOnlyOpaqueDraws.resize(writeIdx);
                }
                if (!sMirrorOnlyAlphaDraws.empty())
                {
                    std::size_t writeIdx = 0u;
                    for (std::size_t i = 0u; i < sMirrorOnlyAlphaDraws.size(); ++i)
                    {
                        const auto& e = sMirrorOnlyAlphaDraws[i];
                        if (e.di < activeDrawsRef.size())
                        {
                            const auto& d = activeDrawsRef[e.di];
                            float acx = d.worldMatrixCamRel[3];
                            float acy = d.worldMatrixCamRel[7];
                            float acz = d.worldMatrixCamRel[11];
                            if (d.hasRiggedSortAnchor)
                            {
                                acx = d.riggedSortAnchorCamRel[0];
                                acy = d.riggedSortAnchorCamRel[1];
                                acz = d.riggedSortAnchorCamRel[2];
                            }
                            else if (d.hasLocalCenter)
                            {
                                const auto& m = d.worldMatrixCamRel;
                                acx = m[0] * d.localCenter[0] + m[1] * d.localCenter[1] + m[2] * d.localCenter[2] + m[3];
                                acy = m[4] * d.localCenter[0] + m[5] * d.localCenter[1] + m[6] * d.localCenter[2] + m[7];
                                acz = m[8] * d.localCenter[0] + m[9] * d.localCenter[1] + m[10] * d.localCenter[2] + m[11];
                            }
                            if (overlapsMirrorPortal(e.di, acx, acy, acz))
                            {
                                if (writeIdx != i) sMirrorOnlyAlphaDraws[writeIdx] = e;
                                ++writeIdx;
                            }
                        }
                    }
                    sMirrorOnlyAlphaDraws.resize(writeIdx);
                }
            }
        }
    }
    // Wave B (#305 #4) & Fas 19 (Problem A): Ensure water & shore-depth flags match active water draws + targets!
    if (st.directPresentFrameCbvMapped[slot])
    {
        auto* mappedCb = static_cast<D3D12NativeFrameConstantsCPU*>(st.directPresentFrameCbvMapped[slot]);
        const bool waterPassActiveWithTargets =
            waterTargetsReadyThisFrame &&
            !sWaterDrawIndices.empty() &&
            st.directPresentWorldHdrD3D12 != nullptr &&
            st.directPresentDepthD3D12 != nullptr &&
            nextGenState().waterPreAlphaHdrD3D12 != nullptr &&
            nextGenState().waterExclusionMaskD3D12 != nullptr &&
            nextGenState().waterExclusionRtvHeap != nullptr;
        const bool opaqueShoreDepthWillBeSnapshotted =
            waterTargetsReadyThisFrame &&
            st.waterOpaqueShoreDepthD3D12 != nullptr &&
            st.directPresentDepthD3D12 != nullptr &&
            (waterPassActiveWithTargets || !sSortedAlphaDraws.empty());
        if (!waterPassActiveWithTargets)
        {
            mappedCb->punctualAndWaveBCounts[3] &=
                ~(kWaveBFlagWaterRefractionSsrActive |
                  kWaveBFlagWaterExclusionActive);
        }
        else if (nextGenState().waterExclusionPso != nullptr &&
                 (!pktWaterExclDraws.empty() || !sWaterExclusionDrawIndices.empty()))
        {
            mappedCb->punctualAndWaveBCounts[3] |= kWaveBFlagWaterExclusionActive;
        }
        if (opaqueShoreDepthWillBeSnapshotted)
        {
            mappedCb->punctualAndWaveBCounts[3] |= kFas19FlagOpaqueShoreDepthActive;
            mappedCb->eepCelestialAndWaterFlags[3] |= kFas19WaterFlagOpaqueShoreDepthValid;
        }
        else
        {
            mappedCb->punctualAndWaveBCounts[3] &= ~kFas19FlagOpaqueShoreDepthActive;
            mappedCb->eepCelestialAndWaterFlags[3] &= ~kFas19WaterFlagOpaqueShoreDepthValid;
            mappedCb->skinLookParams[2] = 0.0f;
        }
    }
    if (st.directPresentTimestampQueryHeap)
    {
        cmdList->EndQuery(
            st.directPresentTimestampQueryHeap,
            D3D12_QUERY_TYPE_TIMESTAMP,
            slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 1u);
        noteDirectNativeTimestampMask(st, slot, 1u << 1u);
    }

    }

    void DirectNativePresentRecorder::finalizeShadowAndAlphaDrawLists()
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
    const auto tDrawPrepSort0 = std::chrono::steady_clock::now();
    if ((shadowsToRecord || projShadowsToRecord) && sceneBuffersReady &&
        (!gpuCsmIndirectWant || projShadowsToRecord))
    {
        if (sDynamicOpaqueShadowDraws.size() > 1u)
        {
            std::sort(
                sDynamicOpaqueShadowDraws.begin(),
                sDynamicOpaqueShadowDraws.end(),
                [&](U32 a, U32 b) noexcept {
                    const bool sa = (activeDrawsRef[a].materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                    const bool sb = (activeDrawsRef[b].materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                    return (sa != sb) ? (!sa && sb) : (a < b);
                });
        }
        auto sortShadowByTextureSlot = [&](std::vector<U32>& list, bool groupGpuSkinned) {
            if (list.size() > 1u)
            {
                std::sort(
                    list.begin(),
                    list.end(),
                    [&](U32 a, U32 b) noexcept {
                        if (groupGpuSkinned)
                        {
                            const bool sa = (activeDrawsRef[a].materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                            const bool sb = (activeDrawsRef[b].materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                            if (sa != sb) return !sa && sb;
                        }
                        const U32 ta = activeDrawsRef[a].textureSlot;
                        const U32 tb = activeDrawsRef[b].textureSlot;
                        return (ta != tb) ? (ta < tb) : (a < b);
                    });
            }
        };
        sortShadowByTextureSlot(sStaticMaskedShadowDraws, false);
        sortShadowByTextureSlot(sDynamicMaskedShadowDraws, true);
        if (shadowsToRecord && !gpuCsmIndirectWant && !sDrawCsmCascadeMask.empty())
        {
            const U8* const maskData = sDrawCsmCascadeMask.data();
            const std::size_t maskCount = sDrawCsmCascadeMask.size();
            const bool denseClubScatter = (activeDrawsTotalCount >= 1200u);
            auto scatterSortedShadowToCascades = [&](
                const std::vector<U32>& sortedSrc,
                std::array<std::vector<U32>, kDirectNativeCsmCascadeCount>& outCascades,
                bool filterDynamicCull) noexcept
            {
                if (sortedSrc.empty()) return;
                const std::size_t reserveHint = sortedSrc.size() / 2u + 8u;
                for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                {
                    outCascades[ci].reserve(reserveHint);
                }
                for (U32 di : sortedSrc)
                {
                    if (di >= activeDrawsTotalCount || di >= maskCount) continue;
                    const U8 m = maskData[di];
                    if (m == 0u) continue;
                    const auto& draw = activeDrawsRef[di];
                    const int actualArena = ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                        ? 2
                        : (draw.useStaticArena ? 1 : 0);
                    if (actualArena == 2 && !gpuSkinnedBuffersReady) continue;
                    if (actualArena == 1 && !staticBuffersReady) continue;
                    if (actualArena == 0 && !dynamicBuffersReady) continue;
                    for (U32 ci = 0u; ci < kDirectNativeCsmCascadeCount; ++ci)
                    {
                        if ((m & (1u << ci)) == 0u) continue;
                        if (filterDynamicCull &&
                            firedodoShouldCullDynamicCsmDraw(draw, actualArena, ci, denseClubScatter))
                        {
                            continue;
                        }
                        outCascades[ci].push_back(di);
                    }
                }
            };
            scatterSortedShadowToCascades(sDynamicOpaqueShadowDraws, sDynamicOpaqueShadowByCascade, true);
            scatterSortedShadowToCascades(sStaticMaskedShadowDraws, sStaticMaskedShadowByCascade, false);
            scatterSortedShadowToCascades(sDynamicMaskedShadowDraws, sDynamicMaskedShadowByCascade, true);
            // Still casters that a stored map lacks are drawn on top of it together with the moving ones.
            auto addLateStillCasters = [&](
                const std::vector<U32>& stillDraws,
                std::array<std::vector<U32>, kDirectNativeCsmCascadeCount>& outCascades) noexcept
            {
                if (!staticBuffersReady) return;
                for (const U32 di : stillDraws)
                {
                    if (di >= maskCount || di >= sDrawShadowMapsWithout.size()) continue;
                    const U8 lateCascades = static_cast<U8>(maskData[di] & sDrawShadowMapsWithout[di]);
                    if (lateCascades == 0u) continue;
                    ++csmGpuDigest.lateStaticCount;
                    for (U32 ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
                    {
                        if ((lateCascades & (1u << ci)) == 0u) continue;
                        outCascades[ci].push_back(di);
                        ++csmGpuDigest.cascadeLateStaticCount[ci];
                    }
                }
            };
            addLateStillCasters(sStaticOpaqueShadowDraws, sDynamicOpaqueShadowByCascade);
            addLateStillCasters(sStaticMaskedShadowDraws, sDynamicMaskedShadowByCascade);
        }
    }

    pureOpaqueDrawCount = 0u;
    if (!zeroGlStartupOrDisconnected && sceneBuffersReady && !sSortedOpaqueDraws.empty())
    {
        if (!opaqueDrawsAlreadySorted && sSortedOpaqueDraws.size() > 1u)
        {
            std::sort(sSortedOpaqueDraws.begin(), sSortedOpaqueDraws.end(), opaqueStateOrder);
            // Round 55 (Gap G14): within each coarse front-to-back / state band of unranked static
            // arena draws, stably group identical static meshes (firstIndex, indexCount, baseVertex)
            // so consecutive duplicate props receive contiguous gDrawPackets indices for GPU instancing.
            if (firedodo_d3d12_static_instancing::staticInstancingEnabled())
            {
                const std::size_t nOp = sSortedOpaqueDraws.size();
                std::size_t runStart = 0u;
                while (runStart < nOp)
                {
                    const auto& head = sSortedOpaqueDraws[runStart];
                    if ((head.sortKey & (1ull << 62u)) == 0u || head.arenaMode != 1u ||
                        head.di >= activeDrawsTotalCount)
                    {
                        ++runStart;
                        continue;
                    }
                    const bool headDs = activeDrawsRef[head.di].opaqueDoubleSidedOrMirrored;
                    const U64 headBand = firedodo_d3d12_static_instancing::staticInstancingSortBandKey(
                        head.sortKey, headDs);
                    std::size_t runEnd = runStart + 1u;
                    while (runEnd < nOp)
                    {
                        const auto& cur = sSortedOpaqueDraws[runEnd];
                        if ((cur.sortKey & (1ull << 62u)) == 0u || cur.arenaMode != 1u ||
                            cur.di >= activeDrawsTotalCount)
                        {
                            break;
                        }
                        const U64 curBand = firedodo_d3d12_static_instancing::staticInstancingSortBandKey(
                            cur.sortKey, activeDrawsRef[cur.di].opaqueDoubleSidedOrMirrored);
                        if (curBand != headBand)
                        {
                            break;
                        }
                        ++runEnd;
                    }
                    if (runEnd - runStart >= 2u)
                    {
                        std::stable_sort(
                            sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(runStart),
                            sSortedOpaqueDraws.begin() + static_cast<std::ptrdiff_t>(runEnd),
                            [&](const OpaqueSortEntry& a, const OpaqueSortEntry& b) noexcept {
                                const auto& da = activeDrawsRef[a.di];
                                const auto& db = activeDrawsRef[b.di];
                                if (da.firstIndex != db.firstIndex) return da.firstIndex < db.firstIndex;
                                if (da.indexCount != db.indexCount) return da.indexCount < db.indexCount;
                                return da.baseVertex < db.baseVertex;
                            });
                    }
                    runStart = runEnd;
                }
            }
        }
        if (foldOpaqueMapOrder && swapChainBackBuffer)
        {
            sPbrOpaqueMapOrderDraws += rankedOpaqueDrawCount;
        }
        while (pureOpaqueDrawCount < sSortedOpaqueDraws.size() &&
               sSortedOpaqueDraws[pureOpaqueDrawCount].pipelineKind == 0u)
        {
            ++pureOpaqueDrawCount;
        }
    }
    if (!zeroGlStartupOrDisconnected && sceneBuffersReady && sMirrorOnlyOpaqueDraws.size() > 1u)
    {
        std::sort(sMirrorOnlyOpaqueDraws.begin(), sMirrorOnlyOpaqueDraws.end(), opaqueStateOrder);
    }

    // Folded primary alpha sort on main thread prior to parallel recording fan-out.
    if (!zeroGlStartupOrDisconnected && sceneBuffersReady && !sSortedAlphaDraws.empty() &&
        (!wboitActiveThisFrame || hasNonWboitAlphaDrawsThisFrame))
    {
        struct SpatialGroupSortAccum
        {
            double sumDistMm = 0.0;
            U32 validCount = 0u;
            U8 hasParticle = 0u;
        };
        struct AlphaSpatialGroupHashSlot
        {
            U64 stamp = 0u;
            U64 key = 0u;
            U32 groupIdx = 0u;
        };
        static thread_local std::vector<SpatialGroupSortAccum> sAlphaSpatialGroupList;
        static thread_local std::vector<AlphaSpatialGroupHashSlot> sAlphaSpatialGroupTable;
        static thread_local std::vector<U32> sAlphaEntryGroupIdx;
        static thread_local U64 sAlphaSpatialGroupStamp = 0u;

        sAlphaSpatialGroupList.clear();
        bool groupTablePrepared = false;
        std::size_t groupTableMask = 0u;
        U64 curGroupStamp = 0u;
        auto findOrAddAlphaSpatialGroup = [&](U64 key) -> U32 {
            if (!groupTablePrepared)
            {
                std::size_t neededCap = 64u;
                const std::size_t minTarget = sSortedAlphaDraws.size() * 2u + 16u;
                while (neededCap < minTarget)
                {
                    neededCap <<= 1u;
                }
                if (sAlphaSpatialGroupTable.size() < neededCap)
                {
                    sAlphaSpatialGroupTable.assign(neededCap, AlphaSpatialGroupHashSlot{});
                    sAlphaSpatialGroupStamp = 1u;
                }
                else if (++sAlphaSpatialGroupStamp == 0u)
                {
                    sAlphaSpatialGroupTable.assign(sAlphaSpatialGroupTable.size(), AlphaSpatialGroupHashSlot{});
                    sAlphaSpatialGroupStamp = 1u;
                }
                curGroupStamp = sAlphaSpatialGroupStamp;
                groupTableMask = sAlphaSpatialGroupTable.size() - 1u;
                sAlphaSpatialGroupList.reserve(sSortedAlphaDraws.size());
                sAlphaEntryGroupIdx.assign(sSortedAlphaDraws.size(), UINT32_MAX);
                groupTablePrepared = true;
            }
            U64 h = key + 0x9E3779B97F4A7C15ull;
            h = (h ^ (h >> 30u)) * 0xBF58476D1CE4E5B9ull;
            h = (h ^ (h >> 27u)) * 0x94D049BB133111EBull;
            std::size_t slotIdx = static_cast<std::size_t>(h ^ (h >> 31u)) & groupTableMask;
            while (sAlphaSpatialGroupTable[slotIdx].stamp == curGroupStamp)
            {
                if (sAlphaSpatialGroupTable[slotIdx].key == key)
                {
                    return sAlphaSpatialGroupTable[slotIdx].groupIdx;
                }
                slotIdx = (slotIdx + 1u) & groupTableMask;
            }
            const U32 newIdx = static_cast<U32>(sAlphaSpatialGroupList.size());
            sAlphaSpatialGroupList.push_back(SpatialGroupSortAccum{});
            sAlphaSpatialGroupTable[slotIdx] = AlphaSpatialGroupHashSlot{curGroupStamp, key, newIdx};
            return newIdx;
        };

        U32 particleDrawsEmitted = 0u;
        for (std::size_t ei = 0u; ei < sSortedAlphaDraws.size(); ++ei)
        {
            auto& entry = sSortedAlphaDraws[ei];
            entry.groupDistNan = std::isnan(entry.distSq) ? 1u : 0u;
            entry.groupSortDistMm = entry.distMmBucket;
            if (entry.isParticle != 0u)
            {
                ++particleDrawsEmitted;
            }
            if (entry.spatialGroupKey != 0u)
            {
                const U32 gIdx = findOrAddAlphaSpatialGroup(entry.spatialGroupKey);
                sAlphaEntryGroupIdx[ei] = gIdx;
                auto& acc = sAlphaSpatialGroupList[gIdx];
                if (entry.groupDistNan == 0u)
                {
                    acc.sumDistMm += static_cast<double>(entry.distMmBucket);
                    ++acc.validCount;
                }
                acc.hasParticle |= entry.isParticle;
            }
        }

        U32 particleSpatialGroupsCount = 0u;
        if (!sAlphaSpatialGroupList.empty())
        {
            for (const auto& acc : sAlphaSpatialGroupList)
            {
                if (acc.hasParticle != 0u)
                {
                    ++particleSpatialGroupsCount;
                }
            }
            for (std::size_t ei = 0u; ei < sSortedAlphaDraws.size(); ++ei)
            {
                const U32 gIdx = sAlphaEntryGroupIdx[ei];
                if (gIdx >= sAlphaSpatialGroupList.size()) continue;
                auto& entry = sSortedAlphaDraws[ei];
                const auto& acc = sAlphaSpatialGroupList[gIdx];
                if (acc.validCount > 0u)
                {
                    entry.groupDistNan = 0u;
                    entry.groupSortDistMm = static_cast<U64>(std::floor(
                        acc.sumDistMm / static_cast<double>(acc.validCount) + 0.5));
                }
                else
                {
                    entry.groupDistNan = 1u;
                    entry.groupSortDistMm = 0u;
                }
            }
        }
        sFas18Telemetry.particleDrawsEmittedLastFrame.store(particleDrawsEmitted, std::memory_order_relaxed);
        sFas18Telemetry.particleSpatialGroupsSortedLastFrame.store(
            particleSpatialGroupsCount, std::memory_order_relaxed);

        const auto alphaBackToFrontOrder = [](const AlphaSortEntry& a, const AlphaSortEntry& b) noexcept {
            const bool aDistNan = std::isnan(a.distSq);
            const bool bDistNan = std::isnan(b.distSq);
            if (aDistNan != bDistNan) return !aDistNan;
            // Quantize radial distance to 1e-3m (1 mm) so close/equal distances and overlapping 16m
            // particle cells never flip front-to-back from dynamic AABB-midpoint jitter!
            if (!aDistNan && a.distMmBucket != b.distMmBucket)
            {
                return a.distMmBucket > b.distMmBucket;
            }
            if (a.effectiveGroupOrder != b.effectiveGroupOrder)
            {
                return a.effectiveGroupOrder < b.effectiveGroupOrder;
            }
            if (a.riggedAvatarId != b.riggedAvatarId) return a.riggedAvatarId < b.riggedAvatarId;
            if (a.riggedSubmeshOrder != b.riggedSubmeshOrder) return a.riggedSubmeshOrder < b.riggedSubmeshOrder;
            if (a.drawId != b.drawId) return a.drawId < b.drawId;
            return a.di < b.di;
        };

        // Strict weak ordering: inter-group sort uses continuous group centroid distance (groupSortDistMm)
        // so dynamic particle bounds NEVER flip world alpha LLSpatialGroups out of distance order;
        // alphaGroupOrder tie-breaking is scoped strictly intra-LLSpatialGroup (spatialGroupKey != 0).
        const auto alphaSpatialScopedOrder = [&](const AlphaSortEntry& a, const AlphaSortEntry& b) noexcept {
            if (a.spatialGroupKey == 0u || a.spatialGroupKey != b.spatialGroupKey)
            {
                if (a.groupDistNan != b.groupDistNan) return a.groupDistNan < b.groupDistNan;
                if (a.groupDistNan == 0u && a.groupSortDistMm != b.groupSortDistMm)
                {
                    return a.groupSortDistMm > b.groupSortDistMm;
                }
                if (a.spatialGroupKey != b.spatialGroupKey)
                {
                    return a.spatialGroupKey < b.spatialGroupKey;
                }
                return alphaBackToFrontOrder(a, b);
            }
            // Same non-zero spatialGroupKey (intra-LLSpatialGroup):
            if (foldAlphaGroupOrder)
            {
                const bool aRanked = (a.alphaGroupOrder != 0u);
                const bool bRanked = (b.alphaGroupOrder != 0u);
                if (aRanked != bRanked) return aRanked;
                if (aRanked && a.alphaGroupOrder != b.alphaGroupOrder)
                {
                    return a.alphaGroupOrder < b.alphaGroupOrder;
                }
            }
            return alphaBackToFrontOrder(a, b);
        };

        if (foldAlphaGroupOrder && rankedAlphaDrawCount > 0u)
        {
            sAlphaGroupOrderDraws += rankedAlphaDrawCount;
        }
        if (sSortedAlphaDraws.size() > 1u &&
            !std::is_sorted(sSortedAlphaDraws.begin(), sSortedAlphaDraws.end(), alphaSpatialScopedOrder))
        {
            std::sort(sSortedAlphaDraws.begin(), sSortedAlphaDraws.end(), alphaSpatialScopedOrder);
        }
    }
    else if (!zeroGlStartupOrDisconnected)
    {
        sFas18Telemetry.particleDrawsEmittedLastFrame.store(0u, std::memory_order_relaxed);
        sFas18Telemetry.particleSpatialGroupsSortedLastFrame.store(0u, std::memory_order_relaxed);
    }

    // Fas 19 (Problem A): Split back-to-front sorted alpha into PreWater and PostWater pass slices
    // whenever Pass_Water prepasses will run this frame. Straddling draws emit in both and clip per-pixel.
    frameCamUnderwater =
        st.eepSkyParamsReady && (st.eepSkyParams.cameraUnderwater != 0u);
    wantTwoPassWaterAlphaSplit =
        !zeroGlStartupOrDisconnected &&
        waterTargetsReadyThisFrame &&
        !sWaterDrawIndices.empty() &&
        st.directPresentWorldHdrD3D12 != nullptr &&
        st.directPresentDepthD3D12 != nullptr &&
        ng.waterPreAlphaHdrD3D12 != nullptr &&
        ng.waterExclusionMaskD3D12 != nullptr &&
        ng.waterExclusionRtvHeap != nullptr;
    sPreWaterAlphaDraws.clear();
    sPostWaterAlphaDraws.clear();
    U32 straddlingWaterAlphaCount = 0u;
    if (wantTwoPassWaterAlphaSplit && !sSortedAlphaDraws.empty())
    {
        sPreWaterAlphaDraws.reserve(sSortedAlphaDraws.size());
        sPostWaterAlphaDraws.reserve(sSortedAlphaDraws.size());
        const float camOx = std::isfinite(pktCamOrigin[0]) ? pktCamOrigin[0] : 0.0f;
        const float camOy = std::isfinite(pktCamOrigin[1]) ? pktCamOrigin[1] : 0.0f;
        const float camOz = std::isfinite(pktCamOrigin[2]) ? pktCamOrigin[2] : 0.0f;
        const std::span<const FiredodoGpuRegionWaterEntry> regionWaterSpan(pktRegionWaterEntries);
        const auto weatherSplitSnap = firedodo_weather::readGlobalWeatherSnapshot();
        const float waterSplitWaveMargin =
            ((weatherSplitSnap.active || weatherSplitSnap.enhancedEepActive) &&
             weatherSplitSnap.waterWaveStrength > 1e-3f &&
             std::isfinite(weatherSplitSnap.sea.heightM))
                ? std::clamp(weatherSplitSnap.sea.heightM * 1.5f, 0.0f, 4.0f)
                : 0.0f;
        const float waterSplitEps = 0.05f + waterSplitWaveMargin;

        for (const auto& entry : sSortedAlphaDraws)
        {
            if (entry.di >= activeDrawsTotalCount) continue;
            const auto& draw = activeDrawsRef[entry.di];
            U8 mask = draw.alphaWaterPassMask;
            if (mask == kFiredodoAlphaWaterPassAuto)
            {
                const auto& wm = draw.worldMatrixCamRel;
                float cx = wm[3];
                float cy = wm[7];
                float cz = wm[11];
                if (draw.hasLocalCenter)
                {
                    const float vx = draw.localCenter[0];
                    const float vy = draw.localCenter[1];
                    const float vz = draw.localCenter[2];
                    cx += vx * wm[0] + vy * wm[1] + vz * wm[2];
                    cy += vx * wm[4] + vy * wm[5] + vz * wm[6];
                    cz += vx * wm[8] + vy * wm[9] + vz * wm[10];
                }
                const float worldX = camOx + cx;
                const float worldY = camOy + cy;
                const float regionWaterZ = firedodoResolveAgentRegionWaterHeight(
                    regionWaterSpan, worldX, worldY, pktWaterHeight);

                float minZ = camOz + cz;
                float maxZ = minZ;
                if (draw.hasWorldZBounds && std::isfinite(draw.worldMinZ) && std::isfinite(draw.worldMaxZ))
                {
                    minZ = std::min(draw.worldMinZ, draw.worldMaxZ);
                    maxZ = std::max(draw.worldMinZ, draw.worldMaxZ);
                }
                else
                {
                    const float hz = std::isfinite(draw.worldHalfExtents[2])
                        ? std::max(0.0f, draw.worldHalfExtents[2])
                        : 0.5f;
                    minZ -= hz;
                    maxZ += hz;
                }

                bool wantPre = false;
                bool wantPost = false;
                if (!frameCamUnderwater)
                {
                    wantPre = (minZ <= (regionWaterZ + waterSplitEps));
                    wantPost = (maxZ >= (regionWaterZ - waterSplitEps));
                }
                else
                {
                    wantPre = (maxZ >= (regionWaterZ - waterSplitEps));
                    wantPost = (minZ <= (regionWaterZ + waterSplitEps));
                }
                mask = (wantPre ? kFiredodoAlphaWaterPassPreWater : 0u) |
                       (wantPost ? kFiredodoAlphaWaterPassPostWater : 0u);
                if (mask == 0u)
                {
                    mask = kFiredodoAlphaWaterPassPostWater;
                }
            }
            const bool goPre = (mask & kFiredodoAlphaWaterPassPreWater) != 0u;
            const bool goPost = (mask & kFiredodoAlphaWaterPassPostWater) != 0u;
            if (goPre && goPost) ++straddlingWaterAlphaCount;
            if (goPre) sPreWaterAlphaDraws.push_back(entry);
            if (goPost) sPostWaterAlphaDraws.push_back(entry);
        }
        st.lastPreWaterAlphaDraws = static_cast<U32>(sPreWaterAlphaDraws.size());
        st.lastPostWaterAlphaDraws = static_cast<U32>(sPostWaterAlphaDraws.size());
    }
    else
    {
        st.lastPreWaterAlphaDraws = 0u;
        st.lastPostWaterAlphaDraws = static_cast<U32>(sSortedAlphaDraws.size());
    }
    sFas19Telemetry.preWaterAlphaDrawsLastFrame.store(
        st.lastPreWaterAlphaDraws, std::memory_order_relaxed);
    sFas19Telemetry.postWaterAlphaDrawsLastFrame.store(
        st.lastPostWaterAlphaDraws, std::memory_order_relaxed);
    sFas19Telemetry.straddlingWaterAlphaDrawsLastFrame.store(
        straddlingWaterAlphaCount, std::memory_order_relaxed);

    const auto tDrawPrepEnd = std::chrono::steady_clock::now();
    if (!frameHeadlessFlag && swapChainBackBuffer && st.directPresentWorldStarted)
    {
        static U32 sDpFrames = 0u;
        static double sDpTotMs = 0.0;
        static double sDpSnapMs = 0.0;
        static double sDpSortMs = 0.0;
        static U32 sDpSnapHits = 0u;
        static U32 sDpSnapPatch = 0u;
        static U32 sDpSnapMiss = 0u;
        static U64 sDpScanned = 0u;
        static U64 sDpMatched = 0u;
        const double frameTotMs = std::chrono::duration<double, std::milli>(tDrawPrepEnd - tDrawPrep0).count();
        const double frameSortMs = std::chrono::duration<double, std::milli>(tDrawPrepEnd - tDrawPrepSort0).count();
        ++sDpFrames;
        sDpTotMs += frameTotMs;
        sDpSnapMs += frameSnapMs;
        sDpSortMs += frameSortMs;
        if (frameSnapHit) ++sDpSnapHits;
        if (frameSnapPatch) ++sDpSnapPatch;
        if (frameSnapMiss) ++sDpSnapMiss;
        sDpScanned += frameSnapScanned;
        sDpMatched += frameSnapMatched;
        if (sDpFrames >= 300u)
        {
            const double inv = 1.0 / static_cast<double>(sDpFrames);
            const double avgTot = sDpTotMs * inv;
            const double avgSnap = sDpSnapMs * inv;
            const double avgSort = sDpSortMs * inv;
            const double avgMid = std::max(0.0, avgTot - avgSnap - avgSort);
            LL_INFOS("Firedodo")
                << "[D3D12DrawPrepPhases] frames=" << sDpFrames
                << " tot=" << avgTot
                << " snap=" << avgSnap
                << " mid=" << avgMid
                << " sort=" << avgSort
                << " snapHits=" << sDpSnapHits
                << " snapPatch=" << sDpSnapPatch
                << " snapMiss=" << sDpSnapMiss
                << " scanned=" << (static_cast<double>(sDpScanned) * inv)
                << " matched=" << (static_cast<double>(sDpMatched) * inv)
                << LL_ENDL;
            sDpFrames = 0u;
            sDpTotMs = 0.0;
            sDpSnapMs = 0.0;
            sDpSortMs = 0.0;
            sDpSnapHits = 0u;
            sDpSnapPatch = 0u;
            sDpSnapMiss = 0u;
            sDpScanned = 0u;
            sDpMatched = 0u;
        }
    }
    }

    // R79 (A2): Fill sky/far-plane pixels in the prepass velocity target with exact pure-rotational
    // motion vectors so TAA, DLSS, and DLSS-RR never smear sky, clouds, or horizon silhouettes.
    static void emitDirectNativeSkyVelocityFill(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        const DirectNativeNextGenState& ng,
        bool hasValidPrevCamRelHistory,
        bool reverseMainDepthPrepass,
        U32 renderW,
        U32 renderH,
        const D3D12_VIEWPORT& vpDesc,
        const D3D12_RECT& fullScissor,
        D3D12_CPU_DESCRIPTOR_HANDLE dsv,
        const std::array<float, 16>& unjitteredInvViewProj) noexcept
    {
        if (!hasValidPrevCamRelHistory ||
            !ng.prepassRtvHeap ||
            !ng.skyVelocityRootSig ||
            !ng.skyVelocityPso ||
            renderW == 0u ||
            renderH == 0u)
        {
            return;
        }
        struct SkyVelocityConsts20
        {
            float prevClipFromCurrNdc[16];
            float viewportPx[2];
            float farNdcZ;
            float pad;
        };
        static_assert(sizeof(SkyVelocityConsts20) == 80u, "SkyVelocityConsts20 must be 20 DWORDs");

        std::array<float, 16> prevRotOnlyVp = ng.prevUnjitteredViewProj;
        prevRotOnlyVp[3] = 0.0f;
        prevRotOnlyVp[7] = 0.0f;
        prevRotOnlyVp[11] = 0.0f;
        prevRotOnlyVp[15] = 0.0f;
        const std::array<float, 16> prevClipFromCurrNdc =
            multiplyMatrix4x4RowMajor(prevRotOnlyVp, unjitteredInvViewProj);

        SkyVelocityConsts20 skyConsts = {};
        std::memcpy(skyConsts.prevClipFromCurrNdc, prevClipFromCurrNdc.data(), sizeof(skyConsts.prevClipFromCurrNdc));
        skyConsts.viewportPx[0] = static_cast<float>(renderW);
        skyConsts.viewportPx[1] = static_cast<float>(renderH);
        skyConsts.farNdcZ = reverseMainDepthPrepass ? 0.0f : 1.0f;
        skyConsts.pad = 0.0f;

        D3D12ScopedPixEvent pixSkyVel(recList, L"Pass_SkyMotionVectorFill");
        const D3D12_CPU_DESCRIPTOR_HANDLE velOnlyRtv = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
        recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
        recList->OMSetRenderTargets(1u, &velOnlyRtv, FALSE, &dsv);
        recList->RSSetViewports(1u, &vpDesc);
        recList->RSSetScissorRects(1u, &fullScissor);
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        recList->SetGraphicsRootSignature(ng.skyVelocityRootSig);
        recList->SetPipelineState(ng.skyVelocityPso);
        ++ls.psoSwitchCount;
        recList->SetGraphicsRoot32BitConstants(0u, 20u, &skyConsts, 0u);
        recList->DrawInstanced(3u, 1u, 0u, 0u);
        ++ls.drawInstancedCount;
    }

    void DirectNativePresentRecorder::recordPrepassTargetsInit(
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
        constexpr D3D12_RESOURCE_STATES kReadBoth =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        D3D12_RESOURCE_BARRIER toPrepassRtv[3] = {};
        toPrepassRtv[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toPrepassRtv[0].Transition.pResource = ng.directPresentVelocityD3D12;
        toPrepassRtv[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toPrepassRtv[0].Transition.StateBefore = kReadBoth;
        toPrepassRtv[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

        toPrepassRtv[1] = toPrepassRtv[0];
        toPrepassRtv[1].Transition.pResource = ng.directPresentThinGBufferD3D12;

        UINT toPrepassCount = 2u;
        if (ng.directPresentPrimaryAlbedoD3D12)
        {
            toPrepassRtv[2] = toPrepassRtv[0];
            toPrepassRtv[2].Transition.pResource = ng.directPresentPrimaryAlbedoD3D12;
            toPrepassRtv[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            toPrepassCount = 3u;
        }
        recList->ResourceBarrier(toPrepassCount, toPrepassRtv);
        ++ls.resourceBarrierCalls;
        ls.resourceTransitionsCount += toPrepassCount;

        D3D12_CPU_DESCRIPTOR_HANDLE velRtv = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE gbRtv = velRtv;
        gbRtv.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
        D3D12_CPU_DESCRIPTOR_HANDLE albRtv = velRtv;
        albRtv.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
        static constexpr float kVelZeroClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        static constexpr float kThinGBufClear[4] = {0.5f, 0.5f, 1.0f, 0.0f};
        static constexpr float kPrimaryAlbedoClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        recList->ClearRenderTargetView(velRtv, kVelZeroClear, 0u, nullptr);
        recList->ClearRenderTargetView(gbRtv, kThinGBufClear, 0u, nullptr);
        if (ng.directPresentPrimaryAlbedoD3D12)
        {
            recList->ClearRenderTargetView(albRtv, kPrimaryAlbedoClear, 0u, nullptr);
        }
    }

    void DirectNativePresentRecorder::applyNativeVrsOnList(ID3D12GraphicsCommandList* recList, bool enableCoarse) noexcept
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
        if (!recList) return;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList5> cl5;
        if (FAILED(recList->QueryInterface(IID_PPV_ARGS(&cl5))) || !cl5)
        {
            return;
        }
        if (enableCoarse && vrsReadyForOpaqueDraws && ng.vrsShadingRateD3D12 != nullptr)
        {
            const D3D12_SHADING_RATE_COMBINER comb[2] = {
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH,
                D3D12_SHADING_RATE_COMBINER_OVERRIDE};
            cl5->RSSetShadingRate(D3D12_SHADING_RATE_1X1, comb);
            cl5->RSSetShadingRateImage(ng.vrsShadingRateD3D12);
        }
        else
        {
            const D3D12_SHADING_RATE_COMBINER comb[2] = {
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH,
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH};
            cl5->RSSetShadingRate(D3D12_SHADING_RATE_1X1, comb);
            cl5->RSSetShadingRateImage(nullptr);
        }
    }

    void DirectNativePresentRecorder::recordPrepassDrawsRange(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        std::size_t oiBeg,
        std::size_t oiEnd,
        bool initTargetsFirst,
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
        (void)freshWorkerCmdList;
        if (initTargetsFirst)
        {
            recordPrepassTargetsInit(recList, ls);
        }
        const std::size_t clampedOiEnd = std::min<std::size_t>(oiEnd, sceneDrawViews.sortedOpaqueCount);
        const bool hasMeshPrepassRange = (sceneDrawViews.sortedOpaquePtr != nullptr && oiBeg < clampedOiEnd);
        const bool emitBbInPrepass =
            bindlessActiveThisFrame &&
            mainImpostorBillboardCount > 0u &&
            ng.impostorBillboardPrepassPso != nullptr &&
            oiEnd >= sceneDrawViews.sortedOpaqueCount;
        if (!prepassRanDraws || (!hasMeshPrepassRange && !emitBbInPrepass))
        {
            return;
        }

        D3D12ScopedPixEvent pixPrepass(recList, L"Pass_DepthThinGBufferVelocityPrepass");
        D3D12_CPU_DESCRIPTOR_HANDLE velRtv = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE gbRtv = velRtv;
        gbRtv.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
        D3D12_CPU_DESCRIPTOR_HANDLE albRtv = velRtv;
        albRtv.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
        const D3D12_CPU_DESCRIPTOR_HANDLE prepassRtvs[3] = {velRtv, gbRtv, albRtv};

        if (bindlessActiveThisFrame)
        {
            bindBindlessGraphicsSceneState(recList, 1u, false);
            recList->OMSetRenderTargets(3u, prepassRtvs, FALSE, &dsv);
            recList->RSSetViewports(1u, &vpDesc);
            recList->RSSetScissorRects(1u, &fullScissor);

            ID3D12PipelineState* curPrepassPso = nullptr;
            int curPrepassArena = -1;
            bool vrsCoarsePrepass = false;
            for (std::size_t oi = oiBeg; hasMeshPrepassRange && oi < clampedOiEnd; ++oi)
            {
                const U8 preMode = (sceneDrawViews.prepassDrawModePtr && oi < sceneDrawViews.prepassDrawModeCount)
                    ? sceneDrawViews.prepassDrawModePtr[oi]
                    : 0u;
                if (preMode == 0u) continue;
                const auto& entry = sceneDrawViews.sortedOpaquePtr[oi];
                if (entry.di >= activeDrawsTotalCount) continue;
                const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && entry.di < sceneDrawViews.drawToPacketIdxCount)
                    ? sceneDrawViews.drawToPacketIdxPtr[entry.di]
                    : 0xFFFFFFFFu;
                if (pktIdx == 0xFFFFFFFFu) continue;
                const auto& draw = activeDrawsRef[entry.di];
                const int wantPreArena = static_cast<int>(entry.arenaMode);
                if (wantPreArena == 2 && !gpuSkinnedBuffersReady) continue;
                if (wantPreArena == 1 && !staticBuffersReady) continue;
                if (wantPreArena == 0 && !dynamicBuffersReady) continue;

                ID3D12PipelineState* wantPrePso = (preMode == 2u)
                    ? ((ng.opaqueBackCullActive &&
                        (draw.opaqueDoubleSidedOrMirrored || wantPreArena == 2 || wantPreArena == 0) &&
                        ng.bindlessPrepassMaskDoubleSidedPso)
                           ? ng.bindlessPrepassMaskDoubleSidedPso
                           : ng.bindlessPrepassMaskPso)
                    : ((ng.opaqueBackCullActive &&
                        (draw.opaqueDoubleSidedOrMirrored || wantPreArena == 2) &&
                        ng.bindlessPrepassOpaqueDoubleSidedPso)
                           ? ng.bindlessPrepassOpaqueDoubleSidedPso
                           : ng.bindlessPrepassOpaquePso);
                if (!wantPrePso) continue;
                const bool wantCoarse = vrsReadyForOpaqueDraws && allowCoarsePrepassVrs && (preMode == 1u) &&
                    (wantPreArena != 2) && ((draw.materialFlags & 128u) == 0u);
                if (wantCoarse != vrsCoarsePrepass)
                {
                    applyNativeVrsOnList(recList, wantCoarse);
                    vrsCoarsePrepass = wantCoarse;
                }
                if (curPrepassPso != wantPrePso)
                {
                    recList->SetPipelineState(wantPrePso);
                    curPrepassPso = wantPrePso;
                    ++ls.psoSwitchCount;
                }
                if (curPrepassArena != wantPreArena)
                {
                    const D3D12_VERTEX_BUFFER_VIEW* preVbv = (wantPreArena == 2)
                        ? &gpuSkinnedVbv
                        : (wantPreArena == 1 ? &staticVbv : &dynamicVbv);
                    const D3D12_INDEX_BUFFER_VIEW* preIbv = (wantPreArena == 2)
                        ? &gpuRiggedIbv
                        : (wantPreArena == 1 ? &staticIbv : &dynamicIbv);
                    recList->IASetVertexBuffers(0u, 1u, preVbv);
                    recList->IASetIndexBuffer(preIbv);
                    curPrepassArena = wantPreArena;
                }
                U32 instCount = 1u;
                if (wantPreArena == 1 && firedodo_d3d12_static_instancing::staticInstancingEnabled())
                {
                    while (oi + instCount < clampedOiEnd &&
                           instCount < firedodo_d3d12_static_instancing::kMaxStaticInstanceRunCpu)
                    {
                        const std::size_t nxtOi = oi + instCount;
                        const U8 nxtPreMode = (sceneDrawViews.prepassDrawModePtr && nxtOi < sceneDrawViews.prepassDrawModeCount)
                            ? sceneDrawViews.prepassDrawModePtr[nxtOi]
                            : 0u;
                        if (nxtPreMode != preMode) break;
                        const auto& nxtEntry = sceneDrawViews.sortedOpaquePtr[nxtOi];
                        if (nxtEntry.arenaMode != 1u || nxtEntry.di >= activeDrawsTotalCount) break;
                        const U32 nxtPktIdx = (sceneDrawViews.drawToPacketIdxPtr && nxtEntry.di < sceneDrawViews.drawToPacketIdxCount)
                            ? sceneDrawViews.drawToPacketIdxPtr[nxtEntry.di]
                            : 0xFFFFFFFFu;
                        const auto& nxtDraw = activeDrawsRef[nxtEntry.di];
                        ID3D12PipelineState* nxtPrePso = (nxtPreMode == 2u)
                            ? ((ng.opaqueBackCullActive &&
                                nxtDraw.opaqueDoubleSidedOrMirrored &&
                                ng.bindlessPrepassMaskDoubleSidedPso)
                                   ? ng.bindlessPrepassMaskDoubleSidedPso
                                   : ng.bindlessPrepassMaskPso)
                            : ((ng.opaqueBackCullActive &&
                                nxtDraw.opaqueDoubleSidedOrMirrored &&
                                ng.bindlessPrepassOpaqueDoubleSidedPso)
                                   ? ng.bindlessPrepassOpaqueDoubleSidedPso
                                   : ng.bindlessPrepassOpaquePso);
                        if (nxtPrePso != wantPrePso ||
                            !firedodo_d3d12_static_instancing::canExtendDirectStaticRun(
                                pktIdx, instCount, draw.indexCount, draw.firstIndex, draw.baseVertex,
                                nxtPktIdx, nxtDraw.indexCount, nxtDraw.firstIndex, nxtDraw.baseVertex))
                        {
                            break;
                        }
                        ++instCount;
                    }
                    if (instCount > 1u)
                    {
                        firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                        firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.prepassDirectMergedDraws.fetch_add(instCount - 1u, std::memory_order_relaxed);
                        oi += static_cast<std::size_t>(instCount - 1u);
                    }
                }
                recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                recList->DrawIndexedInstanced(
                    draw.indexCount,
                    instCount,
                    draw.firstIndex,
                    draw.baseVertex,
                    0u);
                ++ls.drawIndexedCount;
            }
            if (vrsCoarsePrepass)
            {
                applyNativeVrsOnList(recList, false);
                vrsCoarsePrepass = false;
            }
            if (emitBbInPrepass)
            {
                emitImpostorBillboardsOnList(
                    recList,
                    ls,
                    ng.impostorBillboardPrepassPso,
                    1u,
                    0u,
                    mainImpostorBillboardCount,
                    false);
            }
            return;
        }

        recList->OMSetRenderTargets(3u, prepassRtvs, FALSE, &dsv);
        recList->RSSetViewports(1u, &vpDesc);
        recList->RSSetScissorRects(1u, &fullScissor);
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        recList->SetGraphicsRootSignature(ng.prepassRootSig);

        const D3D12_GPU_VIRTUAL_ADDRESS cbGpuBase = ng.cullAabbUpload[slot]->GetGPUVirtualAddress();
        recList->SetGraphicsRootShaderResourceView(
            4u,
            gpuSkinBatch.plannedSkinnedPrevPos
                ? gpuSkinBatch.plannedSkinnedPrevPos->GetGPUVirtualAddress()
                : cbGpuBase);
        recList->SetGraphicsRootDescriptorTable(3u, defaultWhiteSrv);
        ++ls.rootDescTableCalls;

        auto* cbUploadBytes = static_cast<U8*>(ng.cullAabbUploadMapped[slot]);
        auto* aabbOutArray = reinterpret_cast<GpuCullAabb32*>(cbUploadBytes + totalPrepassDraws * 256u);
        const auto& prevWorldMats16f = gpuSkinStagingScratch().prevDrawWorldMatrices16f;
        const bool pbrAuthoredMaskPrepass = pbrAuthoredMaskSceneFlag;

        ID3D12PipelineState* curPrepassPso = nullptr;
        int curPrepassArena = -1;
        U32 curPrepassAlbedoSlot = 0u;
        float lastPreUv[2] = {-9999.0f, -9999.0f};
        U32 lastUsePrevSkin = 0xFFFFFFFFu;
        U32 lastSkinnedBaseVert = 0xFFFFFFFFu;
        bool vrsCoarseNonBindlessPrepass = false;

        for (std::size_t oi = oiBeg; oi < clampedOiEnd; ++oi)
        {
            const auto& entry = sceneDrawViews.sortedOpaquePtr[oi];
            if (entry.di >= activeDrawsTotalCount)
            {
                if (oi < pureOpaqueDrawCount)
                {
                    aabbOutArray[oi] = GpuCullAabb32{};
                }
                continue;
            }
            const auto& draw = activeDrawsRef[entry.di];
            if (oi < pureOpaqueDrawCount)
            {
                GpuCullAabb32 aabb{};
                if (entry.hasValidCullBounds != 0u)
                {
                    const float padM = (entry.arenaMode == 2u) ? 0.30f : 0.08f;
                    const float hx = draw.worldHalfExtents[0] + padM;
                    const float hy = draw.worldHalfExtents[1] + padM;
                    const float hz = draw.worldHalfExtents[2] + padM;
                    if (std::max({hx, hy, hz}) < 64.0f)
                    {
                        aabb.minWorld[0] = entry.cx - hx;
                        aabb.minWorld[1] = entry.cy - hy;
                        aabb.minWorld[2] = entry.cz - hz;
                        aabb.maxWorld[0] = entry.cx + hx;
                        aabb.maxWorld[1] = entry.cy + hy;
                        aabb.maxWorld[2] = entry.cz + hz;
                        const bool camOutsideNear =
                            (0.0f < aabb.minWorld[0] - 0.35f || 0.0f > aabb.maxWorld[0] + 0.35f ||
                             0.0f < aabb.minWorld[1] - 0.35f || 0.0f > aabb.maxWorld[1] + 0.35f ||
                             0.0f < aabb.minWorld[2] - 0.35f || 0.0f > aabb.maxWorld[2] + 0.35f);
                        if (camOutsideNear)
                        {
                            aabb.flags = 1u;
                        }
                    }
                }
                aabbOutArray[oi] = aabb;
            }

            const int wantPreArena = static_cast<int>(entry.arenaMode);
            if (wantPreArena == 2 && !gpuSkinnedBuffersReady) continue;
            if (wantPreArena == 1 && !staticBuffersReady) continue;
            if (wantPreArena == 0 && !dynamicBuffersReady) continue;

            const U32 rawPreMatFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
            float effPrepassCutoff = 0.0f;
            U32 prepassAlbedoSlot = 0u;
            bool useMaskPrepassPso = false;
            if (entry.pipelineKind == 1u)
            {
                const U32 baseWi = firedodoWorldTexSrvSlotToPoolIdx(draw.textureSlot);
                if (baseWi < kDirectNativeWorldTexSlotCount &&
                    testWorldSlotBit(slotPacketValidBits, baseWi) &&
                    !checkWorldSlotFullChannelsLocal(baseWi, ls))
                {
                    continue;
                }
                if (draw.baseColor[3] <= 1e-4f)
                {
                    continue;
                }
                const bool isGltfPbrMask = (rawPreMatFlags & 32u) != 0u;
                const bool authoredMask = pbrAuthoredMaskPrepass && isGltfPbrMask &&
                    (rawPreMatFlags & kPbrAuthoredMask) != 0u;
                float rawCut = draw.texCoordScaleBias[2];
                if (!authoredMask && rawCut >= 0.02f)
                {
                    const float camDist = std::sqrt(
                        entry.cx * entry.cx + entry.cy * entry.cy + entry.cz * entry.cz);
                    const float distFade = std::clamp((camDist - 28.0f) * 0.015f, 0.0f, 1.0f);
                    rawCut = rawCut + (std::min(rawCut, 0.40f) - rawCut) * distFade;
                }
                else if (authoredMask && rawCut <= 0.0f)
                {
                    rawCut = 1.0f / 2048.0f;
                }
                if (rawCut > 0.0f)
                {
                    effPrepassCutoff = std::clamp(
                        rawCut / std::max(draw.baseColor[3], 1e-4f),
                        1.0f / 1024.0f,
                        1.0f);
                    prepassAlbedoSlot = resolveReadyWorldTexSlotLocal(draw.textureSlot, 2u, true, ls);
                    useMaskPrepassPso = true;
                }
            }

            std::array<float, 16> prevWorldMat = draw.worldMatrixCamRel;
            if (entry.di < prevDrawWorldMatrixCount &&
                static_cast<std::size_t>(entry.di + 1u) * 16u <= prevWorldMats16f.size())
            {
                std::memcpy(
                    prevWorldMat.data(),
                    prevWorldMats16f.data() + static_cast<std::size_t>(entry.di) * 16u,
                    16u * sizeof(float));
            }

            const auto currMvp =
                multiplyViewProjByAffineWorld4x4(rasterViewProj, draw.worldMatrixCamRel);
            const auto prevMvp =
                multiplyViewProjByAffineWorld4x4(rasterPrevViewProjForCurrCamRel, prevWorldMat);

            auto* cbFloats = reinterpret_cast<float*>(cbUploadBytes + oi * 256u);
            std::memcpy(&cbFloats[0], currMvp.data(), 16u * sizeof(float));
            std::memcpy(&cbFloats[16], prevMvp.data(), 16u * sizeof(float));
            const auto& wm = draw.worldMatrixCamRel;
            const float roughOut = std::clamp(draw.materialParams[0], 0.0f, 1.0f);
            const float metalOut = ((rawPreMatFlags & 32u) != 0u && (rawPreMatFlags & 4096u) == 0u)
                ? std::clamp(draw.materialParams[1], 0.0f, 1.0f)
                : 0.0f;
            cbFloats[32] = wm[0];
            cbFloats[33] = wm[1];
            cbFloats[34] = wm[2];
            cbFloats[35] = roughOut;
            cbFloats[36] = wm[4];
            cbFloats[37] = wm[5];
            cbFloats[38] = wm[6];
            cbFloats[39] = metalOut;
            cbFloats[40] = wm[8];
            cbFloats[41] = wm[9];
            cbFloats[42] = wm[10];
            cbFloats[43] = effPrepassCutoff;

            ID3D12PipelineState* wantPrePso = useMaskPrepassPso
                ? ng.prepassMaskPso
                : ng.prepassOpaquePso;
            const bool wantCoarsePre = vrsReadyForOpaqueDraws && allowCoarsePrepassVrs &&
                !useMaskPrepassPso && (draw.pipelineKind == 0u) &&
                (wantPreArena != 2) && ((draw.materialFlags & 128u) == 0u);
            if (wantCoarsePre != vrsCoarseNonBindlessPrepass)
            {
                applyNativeVrsOnList(recList, wantCoarsePre);
                vrsCoarseNonBindlessPrepass = wantCoarsePre;
            }
            if (curPrepassPso != wantPrePso)
            {
                recList->SetPipelineState(wantPrePso);
                curPrepassPso = wantPrePso;
                ++ls.psoSwitchCount;
            }
            if (curPrepassArena != wantPreArena)
            {
                const D3D12_VERTEX_BUFFER_VIEW* preVbv = (wantPreArena == 2)
                    ? &gpuSkinnedVbv
                    : (wantPreArena == 1 ? &staticVbv : &dynamicVbv);
                const D3D12_INDEX_BUFFER_VIEW* preIbv = (wantPreArena == 2)
                    ? &gpuRiggedIbv
                    : (wantPreArena == 1 ? &staticIbv : &dynamicIbv);
                recList->IASetVertexBuffers(0u, 1u, preVbv);
                recList->IASetIndexBuffer(preIbv);
                curPrepassArena = wantPreArena;
            }

            recList->SetGraphicsRootConstantBufferView(
                0u, cbGpuBase + static_cast<UINT64>(oi) * 256ull);

            const bool isTerrainUv = (rawPreMatFlags & 2048u) != 0u;
            const float uvScaleX = isTerrainUv ? draw.texCoordScaleBias[0] : 1.0f;
            const float uvScaleY = isTerrainUv ? draw.texCoordScaleBias[1] : 1.0f;
            if (uvScaleX != lastPreUv[0] || uvScaleY != lastPreUv[1])
            {
                const float preUvConsts[4] = {uvScaleX, uvScaleY, 0.0f, 0.0f};
                recList->SetGraphicsRoot32BitConstants(1u, 4u, preUvConsts, 0u);
                lastPreUv[0] = uvScaleX;
                lastPreUv[1] = uvScaleY;
            }

            const U32 usePrevSkin =
                (wantPreArena == 2 && draw.usePreviousSkinnedPosition && gpuPreviousSkinnedPositionsReady)
                    ? 1u : 0u;
            const U32 skinnedBaseV = (usePrevSkin != 0u)
                ? static_cast<U32>(std::max<S32>(0, draw.baseVertex))
                : 0u;
            if (usePrevSkin != lastUsePrevSkin || skinnedBaseV != lastSkinnedBaseVert)
            {
                struct PreSkinVpConsts
                {
                    U32 usePrev;
                    U32 baseVert;
                    float vpW;
                    float vpH;
                };
                const PreSkinVpConsts svp = {
                    usePrevSkin,
                    skinnedBaseV,
                    static_cast<float>(renderW),
                    static_cast<float>(renderH)};
                recList->SetGraphicsRoot32BitConstants(2u, 4u, &svp, 0u);
                lastUsePrevSkin = usePrevSkin;
                lastSkinnedBaseVert = skinnedBaseV;
            }

            if (useMaskPrepassPso && prepassAlbedoSlot != curPrepassAlbedoSlot)
            {
                recList->SetGraphicsRootDescriptorTable(3u, srvGpuHandle(prepassAlbedoSlot));
                curPrepassAlbedoSlot = prepassAlbedoSlot;
                ++ls.rootDescTableCalls;
            }

            recList->DrawIndexedInstanced(
                draw.indexCount,
                1u,
                draw.firstIndex,
                draw.baseVertex,
                0u);
            ++ls.drawIndexedCount;
        }
        if (vrsCoarseNonBindlessPrepass)
        {
            applyNativeVrsOnList(recList, false);
        }
    }

    void DirectNativePresentRecorder::recordWaveCGtaoOnList(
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
        const DirectNativeGtaoContext gtaoCtx{
            st, ng, vpDesc, fullScissor, pktViewMatrix, pktProjMatrix,
            slot, renderW, renderH, pktFrameIndex, gtaoPassReadyThisFrame,
            ebActiveThisFrame, reverseMainDepthPrepass, frameCamNearZ, frameCamFarZ,
            pktSsaoFactor, pktSsaoEffect, pktGtaoRadiusMeters, pktSsaoMaxScale};
        const DirectNativeScreenShadowContext ssCtx{
            st, ng, slot, renderW, renderH, pktFrameIndex, activeShadowDim,
            screenShadowPassReadyThisFrame, reverseMainDepthPrepass, rtxReplaceShadowsActive,
            pktSettings.renderRtxReplaceShadows, screenShadowPrevDxrTexThisFrame, screenShadowCurLinDepthTexThisFrame, screenShadowPrevLinDepthValidThisFrame};
        recordDirectNativeWaveCGtaoLocked(gtaoCtx, recList, ls);
        if (!splitDxrSunShadowThisFrame)
        {
            recordDirectNativeScreenShadowMaskLocked(ssCtx, recList, ls);
        }
    }

    void DirectNativePresentRecorder::recordHiZOrFallback(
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
        const DirectNativeGtaoContext gtaoCtx{
            st, ng, vpDesc, fullScissor, pktViewMatrix, pktProjMatrix,
            slot, renderW, renderH, pktFrameIndex, gtaoPassReadyThisFrame,
            ebActiveThisFrame, reverseMainDepthPrepass, frameCamNearZ, frameCamFarZ,
            pktSsaoFactor, pktSsaoEffect, pktGtaoRadiusMeters, pktSsaoMaxScale};
        const DirectNativeScreenShadowContext ssCtx{
            st, ng, slot, renderW, renderH, pktFrameIndex, activeShadowDim,
            screenShadowPassReadyThisFrame, reverseMainDepthPrepass, rtxReplaceShadowsActive,
            pktSettings.renderRtxReplaceShadows, screenShadowPrevDxrTexThisFrame, screenShadowCurLinDepthTexThisFrame, screenShadowPrevLinDepthValidThisFrame};
        const DirectNativeHiZContext hizCtx{
            st, ng, rasterViewProj, slot, renderW, renderH,
            pureOpaqueDrawCount, hiZPredicationReady, reverseMainDepthPrepass};
        emitBindlessSnowBlanketPrepassOnList(recList, ls);
        emitBindlessFurShellPrepassOnList(recList, ls);
        emitDirectNativeSkyVelocityFill(
            recList, ls, ng, hasValidPrevCamRelHistory, reverseMainDepthPrepass,
            renderW, renderH, vpDesc, fullScissor, dsv, unjitteredInvViewProj);
        recordDirectNativeHiZOrFallbackLocked(hizCtx, gtaoCtx, ssCtx, recList, ls, !splitDxrSunShadowThisFrame);
    }

    void DirectNativePresentRecorder::emitSkyProceduralPassOnList(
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
        if (!st.directPresentSkyPso) return;
        D3D12ScopedPixEvent pixSkyScope(recList, L"Pass_SkyProcedural");
        recList->SetPipelineState(st.directPresentSkyPso);
        ++ls.psoSwitchCount;
        recList->SetGraphicsRoot32BitConstants(0u, 16u, unjitteredInvViewProj.data(), 0u);
        recList->DrawInstanced(3u, 1u, 0u, 0u);
        ++ls.drawInstancedCount;
    }

    void DirectNativePresentRecorder::emitBindlessSkyPassOnList(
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
        if (!ng.bindlessSkyPso || !ng.bindlessPassCbUpload[slot]) return;
        D3D12ScopedPixEvent pixSkyScope(recList, L"Pass_BindlessSkyProcedural");
        constexpr UINT64 kPassCbStrideSky =
            static_cast<UINT64>((sizeof(FiredodoBindlessPassFrameCB) + 255u) & ~std::size_t{255u});
        const D3D12_GPU_VIRTUAL_ADDRESS passCbBaseVa =
            ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress();
        recList->SetPipelineState(ng.bindlessSkyPso);
        ++ls.psoSwitchCount;
        recList->IASetVertexBuffers(0u, 1u, nullptr);
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        recList->SetGraphicsRootConstantBufferView(2u, passCbBaseVa + 6u * kPassCbStrideSky);
        recList->DrawInstanced(3u, 1u, 0u, 0u);
        ++ls.drawInstancedCount;
        recList->SetGraphicsRootConstantBufferView(2u, passCbBaseVa);
    }

    void DirectNativePresentRecorder::emitBindlessSnowBlanketPrepassOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        if (!snowBlanket3DActiveThisFrame || !bindlessActiveThisFrame || !prepassTargetsReadyThisFrame ||
            !ng.bindlessPrepassSnowBlanketPso || !ng.prepassRtvHeap || !ng.bindlessPassCbUpload[slot])
        {
            return;
        }
        D3D12ScopedPixEvent pixSnowPre(recList, L"Pass_BindlessSnowBlanket3D_Prepass");
        D3D12_CPU_DESCRIPTOR_HANDLE velRtv = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE gbRtv = velRtv;
        gbRtv.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
        D3D12_CPU_DESCRIPTOR_HANDLE albRtv = velRtv;
        albRtv.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
        const D3D12_CPU_DESCRIPTOR_HANDLE prepassRtvs[3] = {velRtv, gbRtv, albRtv};

        recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
        bindBindlessGraphicsSceneState(recList, 1u, false);
        recList->OMSetRenderTargets(ng.directPresentPrimaryAlbedoD3D12 ? 3u : 2u, prepassRtvs, FALSE, &dsv);
        recList->RSSetViewports(1u, &vpDesc);
        recList->RSSetScissorRects(1u, &fullScissor);
        recList->SetPipelineState(ng.bindlessPrepassSnowBlanketPso);
        ++ls.psoSwitchCount;
        recList->IASetVertexBuffers(0u, 1u, nullptr);
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // Frustum-culled tiled submission (8x8 tiles/ring, skipping Ring-1's 4 inner tiles covered by Ring-0).
        // Cuts ~65-75% of snow-blanket vertex shader work across BOTH Prepass and Lit with bit-identical depth!
        auto emitCulledSnowBlanketTiles = [&](ID3D12GraphicsCommandList* cl, WorkerSceneRecordStats& stats) noexcept {
            const auto& camOrig = *pktCamOriginPtr;
            constexpr float kSbSnapM = 1.125f;
            const float snapX = std::floor(camOrig[0] / kSbSnapM) * kSbSnapM;
            const float snapY = std::floor(camOrig[1] / kSbSnapM) * kSbSnapM;
            const float minZ = ng.weatherShelterValid ? (ng.weatherShelterAnchorWorld[2] - 96.0f) : (camOrig[2] - 96.0f);
            const float maxZ = ng.weatherShelterValid ? (ng.weatherShelterAnchorWorld[2] + 96.0f) : (camOrig[2] + 96.0f);
            const auto& vp = unjitteredViewProj;

            auto tileBoxVisible = [&](float x0, float x1, float y0, float y1) noexcept -> bool {
                const float rx[2] = {x0 - 0.35f - camOrig[0], x1 + 0.35f - camOrig[0]};
                const float ry[2] = {y0 - 0.35f - camOrig[1], y1 + 0.35f - camOrig[1]};
                const float rz[2] = {minZ - camOrig[2], maxZ - camOrig[2]};
                bool allBehind = true, allLeft = true, allRight = true, allBottom = true, allTop = true;
                for (int ix = 0; ix < 2; ++ix)
                {
                    for (int iy = 0; iy < 2; ++iy)
                    {
                        for (int iz = 0; iz < 2; ++iz)
                        {
                            const float x = rx[ix], y = ry[iy], z = rz[iz];
                            const float cx = vp[0] * x + vp[1] * y + vp[2] * z + vp[3];
                            const float cy = vp[4] * x + vp[5] * y + vp[6] * z + vp[7];
                            const float cw = vp[12] * x + vp[13] * y + vp[14] * z + vp[15];
                            if (cw > 0.01f) allBehind = false;
                            const float lim = cw * 1.06f;
                            if (cx >= -lim) allLeft = false;
                            if (cx <=  lim) allRight = false;
                            if (cy >= -lim) allBottom = false;
                            if (cy <=  lim) allTop = false;
                        }
                    }
                }
                return !(allBehind || allLeft || allRight || allBottom || allTop);
            };

            // Ring 0: 240x240 quads -> 8x8 tiles of 30x30 quads (2.25m x 2.25m each)
            constexpr U32 kR0TileDim = 30u;
            constexpr float kR0StepM = 0.075f;
            const float r0OrigX = snapX - 9.0f;
            const float r0OrigY = snapY - 9.0f;
            for (U32 ty = 0u; ty < 8u; ++ty)
            {
                const U32 sy = ty * kR0TileDim;
                const float y0 = r0OrigY + static_cast<float>(sy) * kR0StepM;
                const float y1 = y0 + static_cast<float>(kR0TileDim) * kR0StepM;
                for (U32 tx = 0u; tx < 8u; ++tx)
                {
                    const U32 sx = tx * kR0TileDim;
                    const float x0 = r0OrigX + static_cast<float>(sx) * kR0StepM;
                    const float x1 = x0 + static_cast<float>(kR0TileDim) * kR0StepM;
                    if (!tileBoxVisible(x0, x1, y0, y1)) continue;
                    const U32 packedTile = 0x80000000u | (kR0TileDim << 16u) | (sy << 8u) | sx;
                    cl->SetGraphicsRoot32BitConstant(0u, packedTile, 0u);
                    cl->DrawInstanced(6u, kR0TileDim * kR0TileDim, 0u, 0u);
                    ++stats.drawInstancedCount;
                }
            }

            // Ring 1: 256x256 quads -> 8x8 tiles of 32x32 quads (7.2m x 7.2m each); skip inner 4 tiles inside Ring 0
            constexpr U32 kR1TileDim = 32u;
            constexpr float kR1StepM = 0.225f;
            const float r1OrigX = snapX - 28.8f;
            const float r1OrigY = snapY - 28.8f;
            for (U32 ty = 0u; ty < 8u; ++ty)
            {
                const U32 sy = ty * kR1TileDim;
                const float y0 = r1OrigY + static_cast<float>(sy) * kR1StepM;
                const float y1 = y0 + static_cast<float>(kR1TileDim) * kR1StepM;
                for (U32 tx = 0u; tx < 8u; ++tx)
                {
                    if ((tx == 3u || tx == 4u) && (ty == 3u || ty == 4u)) continue;
                    const U32 sx = tx * kR1TileDim;
                    const float x0 = r1OrigX + static_cast<float>(sx) * kR1StepM;
                    const float x1 = x0 + static_cast<float>(kR1TileDim) * kR1StepM;
                    if (!tileBoxVisible(x0, x1, y0, y1)) continue;
                    const U32 packedTile = 0xC0000000u | (kR1TileDim << 16u) | (sy << 8u) | sx;
                    cl->SetGraphicsRoot32BitConstant(0u, packedTile, 0u);
                    cl->DrawInstanced(6u, kR1TileDim * kR1TileDim, 0u, 0u);
                    ++stats.drawInstancedCount;
                }
            }
            cl->SetGraphicsRoot32BitConstant(0u, 0u, 0u);
        };
        emitCulledSnowBlanketTiles(recList, ls);
    }

    void DirectNativePresentRecorder::emitBindlessSnowBlanketLitOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        if (!snowBlanket3DActiveThisFrame || !bindlessActiveThisFrame || !ng.bindlessPassCbUpload[slot])
        {
            return;
        }
        const bool snowPrepassRan =
            prepassTargetsReadyThisFrame && (ng.bindlessPrepassSnowBlanketPso != nullptr) && (ng.prepassRtvHeap != nullptr);
        ID3D12PipelineState* pso = (snowPrepassRan && ng.bindlessLitSnowBlanketZeroWritePso)
            ? ng.bindlessLitSnowBlanketZeroWritePso
            : ng.bindlessLitSnowBlanketDepthWritePso;
        if (!pso)
        {
            return;
        }
        D3D12ScopedPixEvent pixSnowLit(recList, L"Pass_BindlessSnowBlanket3D_Lit");
        recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
        bindBindlessGraphicsSceneState(recList, 0u, true);
        recList->OMSetRenderTargets(1u, &worldRtv, FALSE, &dsv);
        recList->RSSetViewports(1u, &vpDesc);
        recList->RSSetScissorRects(1u, &fullScissor);
        recList->SetPipelineState(pso);
        ++ls.psoSwitchCount;
        recList->IASetVertexBuffers(0u, 1u, nullptr);
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        const auto& camOrig = *pktCamOriginPtr;
        constexpr float kSbSnapM = 1.125f;
        const float snapX = std::floor(camOrig[0] / kSbSnapM) * kSbSnapM;
        const float snapY = std::floor(camOrig[1] / kSbSnapM) * kSbSnapM;
        const float minZ = ng.weatherShelterValid ? (ng.weatherShelterAnchorWorld[2] - 96.0f) : (camOrig[2] - 96.0f);
        const float maxZ = ng.weatherShelterValid ? (ng.weatherShelterAnchorWorld[2] + 96.0f) : (camOrig[2] + 96.0f);
        const auto& vp = unjitteredViewProj;

        auto tileBoxVisible = [&](float x0, float x1, float y0, float y1) noexcept -> bool {
            const float rx[2] = {x0 - 0.35f - camOrig[0], x1 + 0.35f - camOrig[0]};
            const float ry[2] = {y0 - 0.35f - camOrig[1], y1 + 0.35f - camOrig[1]};
            const float rz[2] = {minZ - camOrig[2], maxZ - camOrig[2]};
            bool allBehind = true, allLeft = true, allRight = true, allBottom = true, allTop = true;
            for (int ix = 0; ix < 2; ++ix)
            {
                for (int iy = 0; iy < 2; ++iy)
                {
                    for (int iz = 0; iz < 2; ++iz)
                    {
                        const float x = rx[ix], y = ry[iy], z = rz[iz];
                        const float cx = vp[0] * x + vp[1] * y + vp[2] * z + vp[3];
                        const float cy = vp[4] * x + vp[5] * y + vp[6] * z + vp[7];
                        const float cw = vp[12] * x + vp[13] * y + vp[14] * z + vp[15];
                        if (cw > 0.01f) allBehind = false;
                        const float lim = cw * 1.06f;
                        if (cx >= -lim) allLeft = false;
                        if (cx <=  lim) allRight = false;
                        if (cy >= -lim) allBottom = false;
                        if (cy <=  lim) allTop = false;
                    }
                }
            }
            return !(allBehind || allLeft || allRight || allBottom || allTop);
        };

        constexpr U32 kR0TileDim = 30u;
        constexpr float kR0StepM = 0.075f;
        const float r0OrigX = snapX - 9.0f;
        const float r0OrigY = snapY - 9.0f;
        for (U32 ty = 0u; ty < 8u; ++ty)
        {
            const U32 sy = ty * kR0TileDim;
            const float y0 = r0OrigY + static_cast<float>(sy) * kR0StepM;
            const float y1 = y0 + static_cast<float>(kR0TileDim) * kR0StepM;
            for (U32 tx = 0u; tx < 8u; ++tx)
            {
                const U32 sx = tx * kR0TileDim;
                const float x0 = r0OrigX + static_cast<float>(sx) * kR0StepM;
                const float x1 = x0 + static_cast<float>(kR0TileDim) * kR0StepM;
                if (!tileBoxVisible(x0, x1, y0, y1)) continue;
                const U32 packedTile = 0x80000000u | (kR0TileDim << 16u) | (sy << 8u) | sx;
                recList->SetGraphicsRoot32BitConstant(0u, packedTile, 0u);
                recList->DrawInstanced(6u, kR0TileDim * kR0TileDim, 0u, 0u);
                ++ls.drawInstancedCount;
            }
        }

        constexpr U32 kR1TileDim = 32u;
        constexpr float kR1StepM = 0.225f;
        const float r1OrigX = snapX - 28.8f;
        const float r1OrigY = snapY - 28.8f;
        for (U32 ty = 0u; ty < 8u; ++ty)
        {
            const U32 sy = ty * kR1TileDim;
            const float y0 = r1OrigY + static_cast<float>(sy) * kR1StepM;
            const float y1 = y0 + static_cast<float>(kR1TileDim) * kR1StepM;
            for (U32 tx = 0u; tx < 8u; ++tx)
            {
                if ((tx == 3u || tx == 4u) && (ty == 3u || ty == 4u)) continue;
                const U32 sx = tx * kR1TileDim;
                const float x0 = r1OrigX + static_cast<float>(sx) * kR1StepM;
                const float x1 = x0 + static_cast<float>(kR1TileDim) * kR1StepM;
                if (!tileBoxVisible(x0, x1, y0, y1)) continue;
                const U32 packedTile = 0xC0000000u | (kR1TileDim << 16u) | (sy << 8u) | sx;
                recList->SetGraphicsRoot32BitConstant(0u, packedTile, 0u);
                recList->DrawInstanced(6u, kR1TileDim * kR1TileDim, 0u, 0u);
                ++ls.drawInstancedCount;
            }
        }
        recList->SetGraphicsRoot32BitConstant(0u, 0u, 0u);
    }

    bool DirectNativePresentRecorder::prepareFurShellUpsampleBuffersLocked() noexcept
    {
        if (!furShellUpsampleActiveThisFrame || sFurShellUpsampleDraws.empty() || !st.directPresentDevice)
        {
            return false;
        }
        const auto& activeDrawsRef = *activeDrawsPtr;

        // Sort closest-first before applying the per-frame 1024-draw budget cap so nearest hero/Animesh
        // fur always gets GPU-instanced shells; excess far entries cleanly fall back to Fas 2 on next frame.
        if (sFurShellUpsampleDraws.size() > firedodo_d3d12_fur_shell_class::kMaxFurUpsampleDrawsPerFrame)
        {
            std::nth_element(
                sFurShellUpsampleDraws.begin(),
                sFurShellUpsampleDraws.begin() + firedodo_d3d12_fur_shell_class::kMaxFurUpsampleDrawsPerFrame,
                sFurShellUpsampleDraws.end(),
                [](const auto& a, const auto& b) noexcept { return a.distSq < b.distSq; });
            sFurShellUpsampleDraws.resize(firedodo_d3d12_fur_shell_class::kMaxFurUpsampleDrawsPerFrame);
        }

        // Order by (arenaMode, useCollapsedIb, distSq) to minimize VB/IB state switches.
        std::sort(
            sFurShellUpsampleDraws.begin(),
            sFurShellUpsampleDraws.end(),
            [](const auto& a, const auto& b) noexcept {
                if (a.arenaMode != b.arenaMode) return a.arenaMode < b.arenaMode;
                if (a.useCollapsedIb != b.useCollapsedIb) return a.useCollapsedIb < b.useCollapsedIb;
                return a.distSq < b.distSq;
            });

        // Filter to draws that received a valid staged draw packet and compute exact buffer sizes.
        std::size_t writeIdx = 0u;
        U32 totalCombVerts = 0u;
        U32 totalCollapsedIndices = 0u;
        for (std::size_t i = 0u; i < sFurShellUpsampleDraws.size(); ++i)
        {
            auto e = sFurShellUpsampleDraws[i];
            if (e.drawIdx >= activeDrawsRef.size() || e.drawIdx >= sDrawToPacketIdx.size())
            {
                continue;
            }
            const U32 pktIdx = sDrawToPacketIdx[e.drawIdx];
            if (pktIdx == 0xFFFFFFFFu)
            {
                continue;
            }
            const auto& draw = activeDrawsRef[e.drawIdx];
            if (!draw.furShellCollapse || !draw.furShellCollapse->isValid)
            {
                continue;
            }
            const auto& col = *draw.furShellCollapse;
            const bool vertCountAligned =
                (draw.dxrSliceVertexCount == 0u || draw.dxrSliceVertexCount == col.sourceVertexCount);
            if (!vertCountAligned && col.isCollapsedSingleFace)
            {
                // Skip simplified/remapped LOD draws so collapsed indices never mismatch arena vertices.
                continue;
            }
            e.drawPacketIdx = pktIdx;
            e.furDescIdx = static_cast<U32>(writeIdx);
            if (vertCountAligned)
            {
                totalCombVerts += static_cast<U32>(col.perVertexComb.size());
            }
            if (vertCountAligned && e.useCollapsedIb != 0u &&
                col.isCollapsedSingleFace && !col.collapsedIndices.empty())
            {
                e.collapsedFirstIdx = totalCollapsedIndices;
                e.collapsedIdxCount = static_cast<U32>(col.collapsedIndices.size());
                totalCollapsedIndices += e.collapsedIdxCount;
            }
            else
            {
                e.useCollapsedIb = 0u;
                e.collapsedFirstIdx = 0u;
                e.collapsedIdxCount = 0u;
            }
            sFurShellUpsampleDraws[writeIdx++] = e;
        }
        sFurShellUpsampleDraws.resize(writeIdx);
        if (sFurShellUpsampleDraws.empty())
        {
            return false;
        }

        const U32 headerFloat4s = static_cast<U32>(sFurShellUpsampleDraws.size()) * 2u;
        const U32 totalCombFloat4s = std::max<U32>(2u, headerFloat4s + totalCombVerts);
        const U32 combBytes = totalCombFloat4s * 16u;
        if (!ensureWave2BMappedUploadBufferLocked(
                st.directPresentDevice,
                st,
                ng.furCombUpload[slot],
                ng.furCombMapped[slot],
                ng.furCombCapBytes[slot],
                combBytes) ||
            !ng.furCombUpload[slot] || !ng.furCombMapped[slot])
        {
            return false;
        }

        U32* dstCollapsedIb = nullptr;
        if (totalCollapsedIndices > 0u)
        {
            const U32 ibBytes = totalCollapsedIndices * static_cast<U32>(sizeof(U32));
            if (!ensureWave2BMappedUploadBufferLocked(
                    st.directPresentDevice,
                    st,
                    ng.furCollapsedIbUpload[slot],
                    ng.furCollapsedIbMapped[slot],
                    ng.furCollapsedIbCapBytes[slot],
                    ibBytes) ||
                !ng.furCollapsedIbUpload[slot] || !ng.furCollapsedIbMapped[slot])
            {
                // Degrade collapsed entries cleanly to original indices rather than dropping draws.
                for (auto& e : sFurShellUpsampleDraws)
                {
                    e.useCollapsedIb = 0u;
                    e.collapsedFirstIdx = 0u;
                    e.collapsedIdxCount = 0u;
                }
            }
            else
            {
                dstCollapsedIb = static_cast<U32*>(ng.furCollapsedIbMapped[slot]);
            }
        }

        auto* dstFloat4 = static_cast<std::array<float, 4>*>(ng.furCombMapped[slot]);
        U32 curCombVertCursor = headerFloat4s;
        U32 totalShellInstances = 0u;
        U32 collapsedDrawCount = 0u;
        for (std::size_t i = 0u; i < sFurShellUpsampleDraws.size(); ++i)
        {
            const auto& e = sFurShellUpsampleDraws[i];
            const auto& draw = activeDrawsRef[e.drawIdx];
            const auto& col = *draw.furShellCollapse;
            const bool vertCountAligned =
                (draw.dxrSliceVertexCount == 0u || draw.dxrSliceVertexCount == col.sourceVertexCount);
            const bool hasPerVertComb = vertCountAligned && !col.perVertexComb.empty();
            const U32 combBase = hasPerVertComb ? curCombVertCursor : 0xFFFFFFFFu;
            const U32 combCount = hasPerVertComb ? static_cast<U32>(col.perVertexComb.size()) : 0u;
            const U32 furFlags = col.isCollapsedSingleFace ? 1u : 0u;
            totalShellInstances += e.shellCount;
            if (e.useCollapsedIb != 0u || (col.isCollapsedSingleFace && hasPerVertComb)) ++collapsedDrawCount;

            std::uint32_t hdr0u[4] = {combBase, combCount, furFlags, 0u};
            std::memcpy(&dstFloat4[i * 2u + 0u], hdr0u, sizeof(hdr0u));

            const float cellM =
                (col.tier == firedodo_d3d12_fur_shell_class::FurShellTier::FineKnit) ? 0.0011f :
                ((col.tier == firedodo_d3d12_fur_shell_class::FurShellTier::MediumMohair) ? 0.0016f :
                ((col.tier == firedodo_d3d12_fur_shell_class::FurShellTier::ThickWoolFur) ? 0.0022f : 0.0030f));
            dstFloat4[i * 2u + 1u] = {col.medianThicknessM, col.hStart, col.hEnd, cellM};

            if (hasPerVertComb)
            {
                std::memcpy(
                    &dstFloat4[curCombVertCursor],
                    col.perVertexComb.data(),
                    col.perVertexComb.size() * sizeof(firedodo_d3d12_fur_shell_class::FurShellCombVertex));
                curCombVertCursor += combCount;
            }
            if (dstCollapsedIb != nullptr && e.useCollapsedIb != 0u && e.collapsedIdxCount > 0u)
            {
                std::memcpy(
                    dstCollapsedIb + e.collapsedFirstIdx,
                    col.collapsedIndices.data(),
                    static_cast<std::size_t>(e.collapsedIdxCount) * sizeof(U32));
            }
        }

        const U32 srvNumElems = ng.furCombCapBytes[slot] / 16u;
        if (ng.furCombBoundSrvBuf[slot] != ng.furCombUpload[slot] ||
            ng.furCombBoundSrvElems[slot] != srvNumElems ||
            ng.furCombBoundSrvHeap[slot] != st.directPresentSrvHeap)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC combSrv = {};
            combSrv.Format = DXGI_FORMAT_UNKNOWN;
            combSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            combSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            combSrv.Buffer.FirstElement = 0u;
            combSrv.Buffer.NumElements = std::max<U32>(1u, srvNumElems);
            combSrv.Buffer.StructureByteStride = 16u;
            combSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            D3D12_CPU_DESCRIPTOR_HANDLE hCombSrv = frameSrvCpu;
            hCombSrv.ptr += static_cast<SIZE_T>(kDirectNativeFurCombSrvSlot) *
                            st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(ng.furCombUpload[slot], &combSrv, hCombSrv);
            ng.furCombBoundSrvBuf[slot] = ng.furCombUpload[slot];
            ng.furCombBoundSrvElems[slot] = srvNumElems;
            ng.furCombBoundSrvHeap[slot] = st.directPresentSrvHeap;
        }
        fur3DCollapsedDrawsThisFrame = collapsedDrawCount;
        fur3DShellInstancesThisFrame = totalShellInstances;
        if ((pktFrameIndex % 300u) == 0u)
        {
            std::ostringstream oss;
            oss << "[D3D12FurShell3D] frame=" << pktFrameIndex
                << " draws=" << sFurShellUpsampleDraws.size()
                << " collapsed=" << collapsedDrawCount
                << " shellInstances=" << totalShellInstances
                << " combKB=" << (combBytes / 1024u)
                << " collapsedIdx=" << totalCollapsedIndices;
            const std::size_t logN = std::min<std::size_t>(sFurShellUpsampleDraws.size(), 4u);
            for (std::size_t di = 0u; di < logN; ++di)
            {
                const auto& fe = sFurShellUpsampleDraws[di];
                const auto& fDraw = activeDrawsRef[fe.drawIdx];
                const auto* fCol = fDraw.furShellCollapse.get();
                const float distM = (std::isfinite(fe.distSq) && fe.distSq >= 0.0f) ? std::sqrt(fe.distSq) : -1.0f;
                oss << " d" << di
                    << "(v=" << fDraw.dxrSliceVertexCount
                    << ",i=" << fDraw.indexCount
                    << ",a=" << static_cast<U32>(fe.arenaMode)
                    << ",dist=" << static_cast<int>(distM * 10.0f + 0.5f) * 0.1f
                    << ",h=" << (fCol ? fCol->hStart : -1.0f) << ".." << (fCol ? fCol->hEnd : -1.0f)
                    << ",mm=" << (fCol ? fCol->medianThicknessM * 1000.0f : 0.0f)
                    << ",K=" << (fCol ? static_cast<U32>(fCol->authoredShellCount) : 0u)
                    << ",N=" << fe.shellCount
                    << ",tier=" << (fCol ? static_cast<U32>(fCol->tier) : 0u)
                    << ",col=" << (fe.useCollapsedIb != 0u ? 1 : 0)
                    << ",multi=" << (fDraw.furShellMultiTexSubDraw ? 1 : 0) << ")";
            }
            LL_INFOS("Firedodo") << oss.str() << LL_ENDL;
        }
        return true;
    }

    void DirectNativePresentRecorder::emitBindlessFurShellPrepassOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        if (!furShellUpsampleStagedThisFrame || !bindlessActiveThisFrame || !prepassTargetsReadyThisFrame ||
            !ng.bindlessPrepassFurShellPso || !ng.prepassRtvHeap || !ng.bindlessPassCbUpload[slot] ||
            sFurShellUpsampleDraws.empty())
        {
            return;
        }
        const auto& activeDrawsRef = *activeDrawsPtr;
        D3D12ScopedPixEvent pixFurPre(recList, L"Pass_BindlessFurShell3D_Prepass");
        D3D12_CPU_DESCRIPTOR_HANDLE velRtv = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE gbRtv = velRtv;
        gbRtv.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
        D3D12_CPU_DESCRIPTOR_HANDLE albRtv = velRtv;
        albRtv.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
        const D3D12_CPU_DESCRIPTOR_HANDLE prepassRtvs[3] = {velRtv, gbRtv, albRtv};

        recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
        bindBindlessGraphicsSceneState(recList, 1u, false);
        recList->OMSetRenderTargets(ng.directPresentPrimaryAlbedoD3D12 ? 3u : 2u, prepassRtvs, FALSE, &dsv);
        recList->RSSetViewports(1u, &vpDesc);
        recList->RSSetScissorRects(1u, &fullScissor);
        recList->SetPipelineState(ng.bindlessPrepassFurShellPso);
        ++ls.psoSwitchCount;
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        D3D12_INDEX_BUFFER_VIEW collapsedIbv = {};
        if (ng.furCollapsedIbUpload[slot] && ng.furCollapsedIbCapBytes[slot] >= 12u)
        {
            collapsedIbv.BufferLocation = ng.furCollapsedIbUpload[slot]->GetGPUVirtualAddress();
            collapsedIbv.SizeInBytes = ng.furCollapsedIbCapBytes[slot];
            collapsedIbv.Format = DXGI_FORMAT_R32_UINT;
        }

        int curArena = -1;
        int curIbKind = -1; // 0=arena0, 1=arena1, 2=arena2, 3=collapsedIb
        for (const auto& e : sFurShellUpsampleDraws)
        {
            if (e.drawIdx >= activeDrawsRef.size()) continue;
            const auto& draw = activeDrawsRef[e.drawIdx];
            const int wantArena = static_cast<int>(e.arenaMode);
            if (curArena != wantArena)
            {
                const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 2)
                    ? &gpuSkinnedVbv
                    : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                recList->IASetVertexBuffers(0u, 1u, vbv);
                curArena = wantArena;
            }
            const bool useColIb = (e.useCollapsedIb != 0u && e.collapsedIdxCount >= 3u && collapsedIbv.SizeInBytes > 0u);
            const int wantIbKind = useColIb ? 3 : wantArena;
            if (curIbKind != wantIbKind)
            {
                const D3D12_INDEX_BUFFER_VIEW* ibv = useColIb
                    ? &collapsedIbv
                    : ((wantArena == 2) ? &gpuRiggedIbv : (wantArena == 1 ? &staticIbv : &dynamicIbv));
                recList->IASetIndexBuffer(ibv);
                curIbKind = wantIbKind;
            }
            const U32 auxWord = (activeSamplerBankBase & 0xFFu) |
                                ((e.shellCount & 31u) << 8u) |
                                ((e.furDescIdx & 1023u) << 13u) |
                                (1u << 23u);
            recList->SetGraphicsRoot32BitConstant(0u, e.drawPacketIdx, 0u);
            recList->SetGraphicsRoot32BitConstant(0u, auxWord, 3u);
            recList->DrawIndexedInstanced(
                useColIb ? e.collapsedIdxCount : draw.indexCount,
                e.shellCount,
                useColIb ? e.collapsedFirstIdx : draw.firstIndex,
                draw.baseVertex,
                0u);
            ++ls.drawIndexedCount;
        }
        recList->SetGraphicsRoot32BitConstant(0u, 0u, 0u);
        recList->SetGraphicsRoot32BitConstant(0u, activeSamplerBankBase, 3u);
    }

    void DirectNativePresentRecorder::emitBindlessFurShellLitOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls) noexcept
    {
        if (!furShellUpsampleStagedThisFrame || !bindlessActiveThisFrame || !ng.bindlessPassCbUpload[slot] ||
            sFurShellUpsampleDraws.empty())
        {
            return;
        }
        const bool furPrepassRan =
            prepassTargetsReadyThisFrame && (ng.bindlessPrepassFurShellPso != nullptr) && (ng.prepassRtvHeap != nullptr);
        ID3D12PipelineState* pso = (furPrepassRan && ng.bindlessLitFurShellZeroWritePso)
            ? ng.bindlessLitFurShellZeroWritePso
            : ng.bindlessLitFurShellDepthWritePso;
        if (!pso)
        {
            return;
        }
        const auto& activeDrawsRef = *activeDrawsPtr;
        D3D12ScopedPixEvent pixFurLit(recList, L"Pass_BindlessFurShell3D_Lit");
        recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
        bindBindlessGraphicsSceneState(recList, 0u, true);
        recList->OMSetRenderTargets(1u, &worldRtv, FALSE, &dsv);
        recList->RSSetViewports(1u, &vpDesc);
        recList->RSSetScissorRects(1u, &fullScissor);
        recList->SetPipelineState(pso);
        ++ls.psoSwitchCount;
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        D3D12_INDEX_BUFFER_VIEW collapsedIbv = {};
        if (ng.furCollapsedIbUpload[slot] && ng.furCollapsedIbCapBytes[slot] >= 12u)
        {
            collapsedIbv.BufferLocation = ng.furCollapsedIbUpload[slot]->GetGPUVirtualAddress();
            collapsedIbv.SizeInBytes = ng.furCollapsedIbCapBytes[slot];
            collapsedIbv.Format = DXGI_FORMAT_R32_UINT;
        }

        int curArena = -1;
        int curIbKind = -1;
        for (const auto& e : sFurShellUpsampleDraws)
        {
            if (e.drawIdx >= activeDrawsRef.size()) continue;
            const auto& draw = activeDrawsRef[e.drawIdx];
            const int wantArena = static_cast<int>(e.arenaMode);
            if (curArena != wantArena)
            {
                const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 2)
                    ? &gpuSkinnedVbv
                    : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                recList->IASetVertexBuffers(0u, 1u, vbv);
                curArena = wantArena;
            }
            const bool useColIb = (e.useCollapsedIb != 0u && e.collapsedIdxCount >= 3u && collapsedIbv.SizeInBytes > 0u);
            const int wantIbKind = useColIb ? 3 : wantArena;
            if (curIbKind != wantIbKind)
            {
                const D3D12_INDEX_BUFFER_VIEW* ibv = useColIb
                    ? &collapsedIbv
                    : ((wantArena == 2) ? &gpuRiggedIbv : (wantArena == 1 ? &staticIbv : &dynamicIbv));
                recList->IASetIndexBuffer(ibv);
                curIbKind = wantIbKind;
            }
            const U32 auxWord = (activeSamplerBankBase & 0xFFu) |
                                ((e.shellCount & 31u) << 8u) |
                                ((e.furDescIdx & 1023u) << 13u) |
                                (1u << 23u);
            recList->SetGraphicsRoot32BitConstant(0u, e.drawPacketIdx, 0u);
            recList->SetGraphicsRoot32BitConstant(0u, auxWord, 3u);
            recList->DrawIndexedInstanced(
                useColIb ? e.collapsedIdxCount : draw.indexCount,
                e.shellCount,
                useColIb ? e.collapsedFirstIdx : draw.firstIndex,
                draw.baseVertex,
                0u);
            ++ls.drawIndexedCount;
        }
        recList->SetGraphicsRoot32BitConstant(0u, 0u, 0u);
        recList->SetGraphicsRoot32BitConstant(0u, activeSamplerBankBase, 3u);
    }

    void DirectNativePresentRecorder::emitMeshDrawItemOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        PerListMeshBindState& bs,
        U32 passStep,
        ID3D12PipelineState* passPso,
        const D3D12NativeMeshDrawItem& draw,
        U32 alphaSubPass,
        U8 opaqueSpecKind) noexcept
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
        const bool isGpuSkinnedItem = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
        const int wantArenaMode = isGpuSkinnedItem ? 2 : (draw.useStaticArena ? 1 : 0);
        if (wantArenaMode == 2 && !gpuSkinnedBuffersReady) return;
        if (wantArenaMode == 1 && !staticBuffersReady) return;
        if (wantArenaMode == 0 && !dynamicBuffersReady) return;
        if (bs.currentBoundArenaMode != wantArenaMode)
        {
            const D3D12_VERTEX_BUFFER_VIEW* vbvPtr = (wantArenaMode == 2)
                ? &gpuSkinnedVbv
                : (wantArenaMode == 1 ? &staticVbv : &dynamicVbv);
            const D3D12_INDEX_BUFFER_VIEW* ibvPtr = (wantArenaMode == 2)
                ? &gpuRiggedIbv
                : (wantArenaMode == 1 ? &staticIbv : &dynamicIbv);
            recList->IASetVertexBuffers(0u, 1u, vbvPtr);
            recList->IASetIndexBuffer(ibvPtr);
            bs.currentBoundArenaMode = wantArenaMode;
        }

        const U32 cleanDrawMatFlags = draw.materialFlags & ~kFiredodoInternalDrawFlagsMask;
        const bool isRiggedAlphaDraw = passStep == 2u && draw.pipelineKind == 2u && (cleanDrawMatFlags & 128u) != 0u;
        const bool geometricPbrAlpha = st.directPresentPbrGeometricAlphaPso && passStep == 2u && draw.pipelineKind == 2u &&
            (cleanDrawMatFlags & (32u | 128u)) == 32u;
        const bool geometricRiggedPbrAlpha = st.directPresentRiggedPbrGeometricAlphaPso && passStep == 2u &&
            draw.pipelineKind == 2u && alphaSubPass == kOrderedRiggedAlphaPass &&
            (cleanDrawMatFlags & (32u | 128u)) == (32u | 128u);
        const bool pbrAlphaSidedness = st.directPresentPbrAlphaBackCullPso && passStep == 2u &&
            draw.pipelineKind == 2u && alphaSubPass == 0u &&
            (cleanDrawMatFlags & (32u | 128u | kPbrSingleSidedBlend)) == (32u | kPbrSingleSidedBlend);
        ID3D12PipelineState* opaqueBasePso = passPso;
        if (passStep == 0u && draw.pipelineKind == 0u && prepassRanDraws)
        {
            ID3D12PipelineState* specZwPso = ng.litOpaqueZeroWritePso[opaqueSpecKind & 3u];
            if (!specZwPso) specZwPso = ng.litOpaqueZeroWritePso[0];
            if (specZwPso) opaqueBasePso = specZwPso;
        }
        ID3D12PipelineState* targetPso = opaqueBasePso;
        if (isRiggedAlphaDraw && alphaSubPass == 1u)
        {
            if (st.directPresentRiggedAlphaCorePso)
                targetPso = st.directPresentRiggedAlphaCorePso;
            else if (st.directPresentAlphaDepthPrepassPso)
                targetPso = st.directPresentAlphaDepthPrepassPso;
        }
        else if (isRiggedAlphaDraw && alphaSubPass == 2u)
        {
            if (st.directPresentRiggedAlphaFringePso)
                targetPso = st.directPresentRiggedAlphaFringePso;
            else
                targetPso = passPso;
        }
        else if (geometricPbrAlpha)
        {
            targetPso = st.directPresentPbrGeometricAlphaPso;
        }
        else if (alphaSubPass == kOrderedRiggedAlphaPass && st.directPresentAlphaDepthPrepassPso)
        {
            targetPso = st.directPresentAlphaDepthPrepassPso;
        }
        else if (passStep == 0u && draw.pipelineKind == 1u && st.directPresentAlphaMaskPso)
        {
            targetPso = st.directPresentAlphaMaskPso;
        }
        if (geometricRiggedPbrAlpha) targetPso = st.directPresentRiggedPbrGeometricAlphaPso;
        if (pbrAlphaSidedness) targetPso = st.directPresentPbrAlphaBackCullPso;
        if (passStep == 2u && draw.blendMode != kFiredodoBlendAlphaInvSrcAlpha)
        {
            if (draw.blendMode == kFiredodoBlendAdditiveSrcAlpha && ng.fallbackAlphaAdditiveSrcAlphaPso)
                targetPso = ng.fallbackAlphaAdditiveSrcAlphaPso;
            else if (draw.blendMode == kFiredodoBlendAdditiveOneOne && ng.fallbackAlphaAdditiveOneOnePso)
                targetPso = ng.fallbackAlphaAdditiveOneOnePso;
            else if (draw.blendMode == kFiredodoBlendModulateDestColor && ng.fallbackAlphaModulatePso)
                targetPso = ng.fallbackAlphaModulatePso;
        }
        if (bs.currentBoundPso != targetPso)
        {
            recList->SetPipelineState(targetPso);
            bs.currentBoundPso = targetPso;
            ++ls.psoSwitchCount;
        }

        float matConsts[12];
        std::memcpy(&matConsts[0], draw.baseColor.data(), 4u * sizeof(float));
        std::memcpy(&matConsts[4], draw.materialParams.data(), 4u * sizeof(float));
        std::memcpy(&matConsts[8], draw.texCoordScaleBias.data(), 4u * sizeof(float));
        if (draw.pipelineKind == 0u)
        {
            matConsts[10] = 0.0f;
        }
        else if (draw.pipelineKind == 2u)
        {
            if (alphaSubPass == 1u) matConsts[10] = 0.97f;
            else if (alphaSubPass == 2u) matConsts[10] = 0.004f;
            else if (draw.blendMode == kFiredodoBlendAdditiveOneOne ||
                     draw.blendMode == kFiredodoBlendModulateDestColor)
                matConsts[10] = 0.0f;
            else matConsts[10] = 0.01f;
        }

        U32 boundSlot = bs.lastBoundSlot1;
        const U32 baseWi = firedodoWorldTexSrvSlotToPoolIdx(draw.textureSlot);
        if ((draw.pipelineKind == 1u || draw.pipelineKind == 2u) &&
            baseWi < kDirectNativeWorldTexSlotCount &&
            testWorldSlotBit(slotPacketValidBits, baseWi) &&
            !checkWorldSlotFullChannelsLocal(baseWi, ls))
        {
            return;
        }
        if (draw.textureSlot != bs.lastRawSlot1)
        {
            // Pass_Water (passStep == 1u) samples RG normal XY only; allow BC5_UNORM without forcing fullChannels!
            boundSlot = resolveReadyWorldTexSlotLocal(draw.textureSlot, 2u, passStep != 1u, ls);
            bs.lastRawSlot1 = draw.textureSlot;
        }
        U32 boundNormalSlot = 0u;
        if (draw.normalTextureSlot != 0u)
        {
            if (draw.normalTextureSlot == bs.lastRawSlot4)
            {
                boundNormalSlot = bs.lastResolvedSlot4;
            }
            else
            {
                boundNormalSlot = resolveReadyWorldTexSlotLocal(draw.normalTextureSlot, 0u, false, ls);
                bs.lastRawSlot4 = draw.normalTextureSlot;
                bs.lastResolvedSlot4 = boundNormalSlot;
            }
        }
        U32 boundOrmSlot = 0u;
        U32 boundEmissiveSlot = 0u;
        if (passStep != 1u)
        {
            if (draw.ormTextureSlot != 0u)
            {
                if (draw.ormTextureSlot == bs.lastRawSlot5)
                {
                    boundOrmSlot = bs.lastResolvedSlot5;
                }
                else
                {
                    boundOrmSlot = resolveReadyWorldTexSlotLocal(draw.ormTextureSlot, 0u, true, ls);
                    bs.lastRawSlot5 = draw.ormTextureSlot;
                    bs.lastResolvedSlot5 = boundOrmSlot;
                }
            }
            if (draw.emissiveTextureSlot != 0u)
            {
                if (draw.emissiveTextureSlot == bs.lastRawSlot6)
                {
                    boundEmissiveSlot = bs.lastResolvedSlot6;
                }
                else
                {
                    boundEmissiveSlot = resolveReadyWorldTexSlotLocal(draw.emissiveTextureSlot, 0u, true, ls);
                    bs.lastRawSlot6 = draw.emissiveTextureSlot;
                    bs.lastResolvedSlot6 = boundEmissiveSlot;
                }
            }
        }
        U32 effectiveMatFlags = cleanDrawMatFlags;
        effectiveMatFlags &= ~kPbrSingleSidedBlend;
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
            matConsts[7] = -static_cast<float>(draw.pbrRoleUvIndex);
        }
        // Keep useCapturedIbl AND usePbrEmissiveRgb ENABLED on alphaSubPass == 1u (Pass 1 shades visible hair core!).
        const bool useCapturedIbl = capturedIblReady &&
            (effectiveMatFlags & (32u | 2048u)) == 32u && draw.pipelineKind <= 2u;
        if (useCapturedIbl) effectiveMatFlags |= kPbrCapturedIbl;
        const bool usePbrEmissiveRgb = pbrEmissiveRgb && draw.pbrEmissiveRgb[3] > 0.0f &&
            (effectiveMatFlags & (32u | 2048u)) == 32u &&
            draw.pipelineKind <= 2u;
        const bool useLegacySpecRgb = ((effectiveMatFlags & (32u | 2048u)) == 0u) &&
            draw.pipelineKind <= 2u && draw.pbrEmissiveRgb[3] < -0.5f;
        if (usePbrEmissiveRgb)
        {
            effectiveMatFlags |= kPbrEmissiveRgb;
        }
        if (usePbrEmissiveRgb || useLegacySpecRgb)
        {
            if (draw.pbrEmissiveRgb != bs.lastEmissiveRgb)
            {
                recList->SetGraphicsRoot32BitConstants(8u, 4u, draw.pbrEmissiveRgb.data(), 0u);
                bs.lastEmissiveRgb = draw.pbrEmissiveRgb;
            }
        }
        else if (bs.lastEmissiveRgb[3] < -0.5f)
        {
            static constexpr std::array<float, 4> kZeroEmissiveRgb = {0.0f, 0.0f, 0.0f, 0.0f};
            recList->SetGraphicsRoot32BitConstants(8u, 4u, kZeroEmissiveRgb.data(), 0u);
            bs.lastEmissiveRgb = kZeroEmissiveRgb;
        }
        if (draw.pipelineKind == 2u)
        {
            effectiveMatFlags |= 16u;
            if (useLegacyAlphaNearGeometry(legacyAlphaNearGeometry,
                    draw.hasLocalCenter, draw.isTerrain, draw.pipelineKind, effectiveMatFlags,
                    passStep, alphaSubPass) &&
                legacyAlphaMayCrossNearAfterPull(unjitteredViewProj, draw.worldMatrixCamRel,
                    draw.localCenter, draw.worldHalfExtents))
            {
                effectiveMatFlags |= kLegacyAlphaNearGeometry;
            }
            if (alphaSubPass == 1u) effectiveMatFlags |= 256u;
            else if (alphaSubPass == 2u) effectiveMatFlags |= (256u | 512u);
        }
        // R80 (C6): Forward particle flag in bit 23 (exact in float32) so classic path supports RenderLitParticles.
        if (draw.isParticle || (draw.materialFlags & kMatFlagParticleDraw) != 0u)
        {
            effectiveMatFlags |= kClassicMatFlagParticleDraw;
        }
        matConsts[11] = static_cast<float>(effectiveMatFlags);

        if (!bs.hasLastWorldMat ||
            draw.worldMatrixCamRel[3] != bs.lastWorldMat[3] ||
            draw.worldMatrixCamRel[7] != bs.lastWorldMat[7] ||
            draw.worldMatrixCamRel[11] != bs.lastWorldMat[11] ||
            std::memcmp(draw.worldMatrixCamRel.data(), bs.lastWorldMat.data(), 12u * sizeof(float)) != 0)
        {
            const auto mvp = multiplyViewProjByAffineWorld4x4(rasterViewProj, draw.worldMatrixCamRel);
            float transformConsts[32];
            std::memcpy(&transformConsts[0], mvp.data(), 16u * sizeof(float));
            std::memcpy(&transformConsts[16], draw.worldMatrixCamRel.data(), 16u * sizeof(float));
            recList->SetGraphicsRoot32BitConstants(0u, 32u, transformConsts, 0u);
            bs.lastWorldMat = draw.worldMatrixCamRel;
            bs.hasLastWorldMat = true;
        }
        if (std::memcmp(matConsts, bs.lastMatConsts, 10u * sizeof(float)) != 0)
        {
            recList->SetGraphicsRoot32BitConstants(0u, 12u, matConsts, 40u);
            std::memcpy(bs.lastMatConsts, matConsts, sizeof(matConsts));
        }
        else if (matConsts[10] != bs.lastMatConsts[10] || matConsts[11] != bs.lastMatConsts[11])
        {
            recList->SetGraphicsRoot32BitConstants(0u, 2u, &matConsts[10], 50u);
            bs.lastMatConsts[10] = matConsts[10];
            bs.lastMatConsts[11] = matConsts[11];
        }
        if (boundSlot != bs.lastBoundSlot1)
        {
            recList->SetGraphicsRootDescriptorTable(1u, srvGpuHandle(boundSlot));
            bs.lastBoundSlot1 = boundSlot;
            ++ls.rootDescTableCalls;
        }
        else
        {
            ++ls.redundantDescTableSkipped;
        }
        if (boundNormalSlot != 0u && boundNormalSlot != bs.lastBoundSlot4)
        {
            recList->SetGraphicsRootDescriptorTable(4u, srvGpuHandle(boundNormalSlot));
            bs.lastBoundSlot4 = boundNormalSlot;
            ++ls.rootDescTableCalls;
        }
        else
        {
            ++ls.redundantDescTableSkipped;
        }
        if (boundOrmSlot != 0u && boundOrmSlot != bs.lastBoundSlot5)
        {
            recList->SetGraphicsRootDescriptorTable(5u, srvGpuHandle(boundOrmSlot));
            bs.lastBoundSlot5 = boundOrmSlot;
            ++ls.rootDescTableCalls;
        }
        else
        {
            ++ls.redundantDescTableSkipped;
        }
        if (boundEmissiveSlot != 0u && boundEmissiveSlot != bs.lastBoundSlot6)
        {
            recList->SetGraphicsRootDescriptorTable(6u, srvGpuHandle(boundEmissiveSlot));
            bs.lastBoundSlot6 = boundEmissiveSlot;
            ++ls.rootDescTableCalls;
        }
        else
        {
            ++ls.redundantDescTableSkipped;
        }

        if (submittedWorldTextures)
        {
            noteSubmittedWorldSlotLocal(
                ls,
                boundSlot,
                (passStep == 1u) ? D3D12WorldTextureUseSample::Normal : D3D12WorldTextureUseSample::Other);
            if ((effectiveMatFlags & 1u) != 0u)
                noteSubmittedWorldSlotLocal(ls, boundNormalSlot, D3D12WorldTextureUseSample::Normal);
            if (passStep != 1u)
            {
                if ((effectiveMatFlags & 2u) != 0u || (effectiveMatFlags & (4096u | 8u)) == 8u)
                    noteSubmittedWorldSlotLocal(ls, boundOrmSlot, D3D12WorldTextureUseSample::Other);
                if ((effectiveMatFlags & 4u) != 0u && draw.materialParams[2] > 0.0f)
                    noteSubmittedWorldSlotLocal(ls, boundEmissiveSlot, D3D12WorldTextureUseSample::Other);
            }
        }
        if (traceWorldDraws)
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(boundSlot);
            if (wi < kDirectNativeWorldTexSlotCount)
            {
                const U64 key = frameWorldTexKeySnapAt(wi);
                for (std::size_t i = 0; i < tracedWorldKeys.size(); ++i)
                {
                    if (tracedWorldKeys[i] != 0u && key == tracedWorldKeys[i])
                        ls.tracedWorldDrawSlots[i] = boundSlot;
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
                    ls.bc5TrialNormalDrawSlot = boundNormalSlot;
            }
        }
        recList->DrawIndexedInstanced(
            draw.indexCount,
            1u,
            draw.firstIndex,
            draw.baseVertex,
            0u);
        if (frameWorldMediaSrvSlotSnap != 0u &&
            swapChainBackBuffer &&
            st.directPresentWorldStarted &&
            passStep != 1u &&
            boundSlot == frameWorldMediaSrvSlotSnap)
        {
            ls.recordedWorldMediaRevision =
                std::max(ls.recordedWorldMediaRevision, frameWorldMediaActiveRevSnap);
        }
        if ((effectiveMatFlags & kLegacyAlphaNearGeometry) != 0u)
            ++ls.legacyAlphaNearGeometryDraws;
        if (geometricPbrAlpha) ++ls.pbrGeometricAlphaDraws;
        if (pbrAlphaSidedness) ++ls.pbrAlphaSidednessDraws;
        if (usePbrEmissiveRgb) ++ls.pbrEmissiveRgbDraws;
        if (useCapturedIbl) ++ls.pbrCapturedIblEligibleDraws;
        if ((effectiveMatFlags & kPbrAuthoredMask) != 0u) ++ls.pbrAuthoredMaskDraws;
        if (usePbrRoleUv) ++ls.pbrRoleUvDraws;
        if (alphaSubPass == kOrderedRiggedAlphaPass) ++ls.riggedAlphaOrderedDraws;
        if (geometricRiggedPbrAlpha) ++ls.riggedPbrGeometricAlphaDraws;
        ++ls.drawIndexedCount;
        ++ls.threeDDrawCalls;
        if (draw.useStaticArena || isGpuSkinnedItem)
        {
            ++ls.staticDrawsFromArena;
        }
        else
        {
            ++ls.dynamicDrawsUploaded;
        }
    }

    void DirectNativePresentRecorder::recordIndirectPrepassAndHiZ(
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
        constexpr D3D12_RESOURCE_STATES kReadBoth =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        recordPrepassTargetsInit(recList, ls);
        if (totalPrepassDraws == 0u)
        {
            if (mainImpostorBillboardCount > 0u && ng.impostorBillboardPrepassPso != nullptr)
            {
                D3D12_CPU_DESCRIPTOR_HANDLE velRtv0 = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
                D3D12_CPU_DESCRIPTOR_HANDLE gbRtv0 = velRtv0;
                gbRtv0.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
                D3D12_CPU_DESCRIPTOR_HANDLE albRtv0 = velRtv0;
                albRtv0.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
                const D3D12_CPU_DESCRIPTOR_HANDLE prepassRtvs0[3] = {velRtv0, gbRtv0, albRtv0};
                bindBindlessGraphicsSceneState(recList, 1u, false);
                recList->OMSetRenderTargets(3u, prepassRtvs0, FALSE, &dsv);
                recList->RSSetViewports(1u, &vpDesc);
                recList->RSSetScissorRects(1u, &fullScissor);
                emitImpostorBillboardsOnList(
                    recList,
                    ls,
                    ng.impostorBillboardPrepassPso,
                    1u,
                    0u,
                    mainImpostorBillboardCount,
                    false);
            }
            if (st.directPresentTimestampQueryHeap)
            {
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 8u);
                noteDirectNativeTimestampMask(st, slot, 1u << 8u);
            }
            emitDirectNativeSkyVelocityFill(
                recList, ls, ng, hasValidPrevCamRelHistory, reverseMainDepthPrepass,
                renderW, renderH, vpDesc, fullScissor, dsv, unjitteredInvViewProj);
            D3D12_RESOURCE_BARRIER preToSrv[3] = {};
            preToSrv[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preToSrv[0].Transition.pResource = ng.directPresentVelocityD3D12;
            preToSrv[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preToSrv[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            preToSrv[0].Transition.StateAfter = kReadBoth;
            preToSrv[1] = preToSrv[0];
            preToSrv[1].Transition.pResource = ng.directPresentThinGBufferD3D12;
            UINT preToSrvCount = 2u;
            if (ng.directPresentPrimaryAlbedoD3D12)
            {
                preToSrv[2] = preToSrv[0];
                preToSrv[2].Transition.pResource = ng.directPresentPrimaryAlbedoD3D12;
                preToSrv[2].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                preToSrvCount = 3u;
            }
            recList->ResourceBarrier(preToSrvCount, preToSrv);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += preToSrvCount;
            recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
            if (st.directPresentTimestampQueryHeap)
            {
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 9u);
                noteDirectNativeTimestampMask(st, slot, 1u << 9u);
            }
            recordWaveCGtaoOnList(recList, ls);
            return;
        }

        D3D12ScopedPixEvent pixIndPre(recList, L"Pass_IndirectTwoStagePrepassAndHiZ");

        struct IndirectCullCbConsts44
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
        static_assert(sizeof(IndirectCullCbConsts44) == 176u, "IndirectCullCbConsts44 must be 44 DWORDs");

        const U32 cullDrawCount32 = persistentSceneActiveThisFrame
            ? persistentOrderedMainDrawCount32
            : static_cast<U32>(totalPrepassDraws);
        const UINT numCullGroups = static_cast<UINT>((cullDrawCount32 + 63u) / 64u);
        const U32 persistentCullBit = persistentSceneActiveThisFrame
            ? (firedodo_d3d12_gpu_scene::kIndirectCullModeWorldSpaceAndLod |
               firedodo_d3d12_gpu_scene::kIndirectCullModeOrderedSlotIndirection)
            : 0u;
        const D3D12_GPU_VIRTUAL_ADDRESS activeLodTableVa =
            (persistentSceneActiveThisFrame && ng.gpuSceneLodTableDefault)
                ? ng.gpuSceneLodTableDefault->GetGPUVirtualAddress()
                : (activeCullBoundsBuffer() ? activeCullBoundsBuffer()->GetGPUVirtualAddress() : 0u);
        const D3D12_GPU_VIRTUAL_ADDRESS activeOrderedSlotsVa =
            (persistentSceneActiveThisFrame && ng.gpuSceneOrderedSlotsUpload[slot])
                ? ng.gpuSceneOrderedSlotsUpload[slot]->GetGPUVirtualAddress()
                : activeLodTableVa;

        IndirectCullCbConsts44 cullCb{};
        std::memcpy(cullCb.currVp, rasterViewProj.data(), sizeof(cullCb.currVp));
        std::memcpy(cullCb.prevVpForCamRel, prevViewProjForCurrCamRel.data(), sizeof(cullCb.prevVpForCamRel));
        cullCb.mip0W = renderW;
        cullCb.mip0H = renderH;
        cullCb.mipCount = ng.hiZMipCount;
        cullCb.drawCount = cullDrawCount32;
        cullCb.nearZ = 0.05f;
        cullCb.maxDrawsPerBucket = ng.indirectArgsMaxDrawsPerBucket;
        cullCb.cameraOriginWorld[0] = pktCamOrigin[0];
        cullCb.cameraOriginWorld[1] = pktCamOrigin[1];
        cullCb.cameraOriginWorld[2] = pktCamOrigin[2];
        cullCb.lodFactor = activeVolumeLodFactor;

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

        // Stage 1 Compute: Classify -> PrefixScan -> Emit (6 Early Prepass buckets at base 0)
        if (!asyncStage1CullThisFrame)
        {
            D3D12_RESOURCE_BARRIER s1ToUav[5] = {
                makeBufTransition(
                    ng.indirectVisFlagsDefault[0],
                    ng.indirectVisFlagsInSrvState[0]
                        ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                        : D3D12_RESOURCE_STATE_COMMON,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                makeBufTransition(
                    ng.indirectGroupCountsDefault,
                    ng.indirectGroupCountsInSrvState
                        ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                        : D3D12_RESOURCE_STATE_COMMON,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                makeBufTransition(
                    ng.indirectGroupOffsetsDefault,
                    ng.indirectGroupOffsetsInSrvState
                        ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                        : D3D12_RESOURCE_STATE_COMMON,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                makeBufTransition(
                    ng.indirectBucketCountsDefault,
                    ng.indirectBucketCountsInArgState
                        ? D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT
                        : D3D12_RESOURCE_STATE_COMMON,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                makeBufTransition(
                    ng.indirectArgsDefault,
                    ng.indirectArgsInArgState
                        ? D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT
                        : D3D12_RESOURCE_STATE_COMMON,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
            recList->ResourceBarrier(5u, s1ToUav);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += 5u;

            recList->SetComputeRootSignature(ng.indirectCullRootSig);

            const U32 staticInstCullBit = firedodo_d3d12_static_instancing::staticInstancingEnabled()
                ? firedodo_d3d12_static_instancing::kIndirectCullModeStaticInstancing
                : 0u;
            if (staticInstCullBit != 0u)
            {
                firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.gpuIndirectInstDispatches.fetch_add(1u, std::memory_order_relaxed);
            }
            const U32 smoothLodCullBit = (pktSettings.renderSmoothLodTransitions && persistentSceneActiveThisFrame)
                ? firedodo_d3d12_gpu_scene::kIndirectCullModeSmoothLodCrossfade
                : 0u;
            cullCb.cullModeFlags =
                (reverseMainDepthPrepass ? 1u : 0u) |
                (hasValidPrevHiZForStage1 ? 2u : 0u) |
                persistentCullBit |
                staticInstCullBit |
                smoothLodCullBit;
            cullCb.bucketCountAndBase = 6u | (0u << 16u);
            recList->SetComputeRoot32BitConstants(0u, 44u, &cullCb, 0u);
            if (activeLodTableVa != 0u)
            {
                recList->SetComputeRootShaderResourceView(3u, activeLodTableVa);
            }
            if (activeOrderedSlotsVa != 0u)
            {
                recList->SetComputeRootShaderResourceView(4u, activeOrderedSlotsVa);
            }

            recList->SetPipelineState(ng.indirectClassifyStage1Pso);
            ++ls.psoSwitchCount;
            recList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 0u));
            recList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 4u));
            ls.rootDescTableCalls += 2u;
            if (numCullGroups > 0u)
            {
                recList->Dispatch(numCullGroups, 1u, 1u);
            }

            D3D12_RESOURCE_BARRIER s1ClsToScan[2] = {
                makeBufTransition(
                    ng.indirectVisFlagsDefault[0],
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                makeBufTransition(
                    ng.indirectGroupCountsDefault,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
            recList->ResourceBarrier(2u, s1ClsToScan);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += 2u;

            recList->SetPipelineState(ng.indirectBucketPrefixScanPso);
            ++ls.psoSwitchCount;
            recList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 8u));
            recList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 12u));
            ls.rootDescTableCalls += 2u;
            recList->Dispatch(1u, 1u, 1u);

            D3D12_RESOURCE_BARRIER s1ScanToEmit = makeBufTransition(
                ng.indirectGroupOffsetsDefault,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            recList->ResourceBarrier(1u, &s1ScanToEmit);
            ++ls.resourceBarrierCalls;
            ++ls.resourceTransitionsCount;

            recList->SetPipelineState(ng.indirectEmitOrderedPso);
            ++ls.psoSwitchCount;
            recList->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 16u));
            recList->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 20u));
            ls.rootDescTableCalls += 2u;
            if (numCullGroups > 0u)
            {
                recList->Dispatch(numCullGroups, 1u, 1u);
            }

            D3D12_RESOURCE_BARRIER s1EmitToArgs[2] = {
                makeBufTransition(
                    ng.indirectBucketCountsDefault,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT),
                makeBufTransition(
                    ng.indirectArgsDefault,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)};
            recList->ResourceBarrier(2u, s1EmitToArgs);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += 2u;
        }

        D3D12_CPU_DESCRIPTOR_HANDLE velRtv = ng.prepassRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE gbRtv = velRtv;
        gbRtv.ptr += static_cast<SIZE_T>(ng.prepassRtvStride);
        D3D12_CPU_DESCRIPTOR_HANDLE albRtv = velRtv;
        albRtv.ptr += static_cast<SIZE_T>(2u) * static_cast<SIZE_T>(ng.prepassRtvStride);
        const D3D12_CPU_DESCRIPTOR_HANDLE prepassRtvs[3] = {velRtv, gbRtv, albRtv};

        auto emitIndirectPrepassBuckets = [&](U32 slotBase) noexcept {
            bindBindlessGraphicsSceneState(recList, 1u, false);
            recList->OMSetRenderTargets(3u, prepassRtvs, FALSE, &dsv);
            recList->RSSetViewports(1u, &vpDesc);
            recList->RSSetScissorRects(1u, &fullScissor);

            ID3D12PipelineState* curPso = nullptr;
            int curArena = -1;
            bool vrsCoarsePrepass = false;
            for (U32 b = 0u; b < 6u; ++b)
            {
                const U32 srcMaxCmds = srcPrepassBucketCounts[b];
                if (srcMaxCmds == 0u) continue;
                const U32 maxCmds = (pktSettings.renderSmoothLodTransitions && persistentSceneActiveThisFrame)
                    ? std::min<U32>(srcMaxCmds * 2u, ng.indirectArgsMaxDrawsPerBucket)
                    : srcMaxCmds;
                const int wantArena = static_cast<int>(b % 3u);
                if (wantArena == 2 && !gpuSkinnedBuffersReady) continue;
                if (wantArena == 1 && !staticBuffersReady) continue;
                if (wantArena == 0 && !dynamicBuffersReady) continue;
                ID3D12PipelineState* wantPso = (b < 3u)
                    ? ((ng.opaqueBackCullActive && (wantArena == 2 || wantArena == 0) &&
                        ng.bindlessPrepassOpaqueDoubleSidedPso)
                           ? ng.bindlessPrepassOpaqueDoubleSidedPso
                           : ng.bindlessPrepassOpaquePso)
                    : ((ng.opaqueBackCullActive && (wantArena == 2 || wantArena == 0) &&
                        ng.bindlessPrepassMaskDoubleSidedPso)
                           ? ng.bindlessPrepassMaskDoubleSidedPso
                           : ng.bindlessPrepassMaskPso);
                if (!wantPso) continue;

                const bool wantCoarse = vrsReadyForOpaqueDraws && allowCoarsePrepassVrs && (b < 3u) && (wantArena != 2);
                if (wantCoarse != vrsCoarsePrepass)
                {
                    applyNativeVrsOnList(recList, wantCoarse);
                    vrsCoarsePrepass = wantCoarse;
                }
                if (curPso != wantPso)
                {
                    recList->SetPipelineState(wantPso);
                    curPso = wantPso;
                    ++ls.psoSwitchCount;
                }
                if (curArena != wantArena)
                {
                    const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 2)
                        ? &gpuSkinnedVbv
                        : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                    const D3D12_INDEX_BUFFER_VIEW* ibv = (wantArena == 2)
                        ? &gpuRiggedIbv
                        : (wantArena == 1 ? &staticIbv : &dynamicIbv);
                    recList->IASetVertexBuffers(0u, 1u, vbv);
                    recList->IASetIndexBuffer(ibv);
                    curArena = wantArena;
                }

                const U32 bucketSlot = slotBase + b;
                recList->ExecuteIndirect(
                    ng.bindlessIndirectCmdSig,
                    maxCmds,
                    ng.indirectArgsDefault,
                    static_cast<UINT64>(bucketSlot) * ng.indirectArgsMaxDrawsPerBucket *
                        sizeof(FiredodoGpuIndirectDrawCmd),
                    ng.indirectBucketCountsDefault,
                    static_cast<UINT64>(bucketSlot) * sizeof(U32));
                ++ls.indirectBucketsDrawn;
            }
            if (vrsCoarsePrepass)
            {
                applyNativeVrsOnList(recList, false);
            }
        };

        // Stage 1 Raster: Prepass_Early ExecuteIndirect (slots 0..5)
        {
            bool pipeStatsPre = false;
            const U32 psPreIdx =
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame + 1u;
            if (st.directPresentPipeStatsCaptureThisFrame &&
                st.directPresentPipeStatsQueryHeap &&
                (st.directPresentPipeStatsWrittenMasks[slot].fetch_or(1u << 1u, std::memory_order_acq_rel) & (1u << 1u)) == 0u)
            {
                recList->BeginQuery(st.directPresentPipeStatsQueryHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, psPreIdx);
                pipeStatsPre = true;
            }
            emitIndirectPrepassBuckets(0u);
            if (ng.opaqueBackCullActive && !indirectDoubleSidedStaticOis.empty() &&
                ng.bindlessPrepassOpaqueDoubleSidedPso && staticBuffersReady &&
                sceneDrawViews.sortedOpaquePtr && sceneDrawViews.drawToPacketIdxPtr)
            {
                recList->SetPipelineState(ng.bindlessPrepassOpaqueDoubleSidedPso);
                recList->IASetVertexBuffers(0u, 1u, &staticVbv);
                recList->IASetIndexBuffer(&staticIbv);
                ++ls.psoSwitchCount;
                const std::size_t dsCount = indirectDoubleSidedStaticOis.size();
                const bool dsInstOn = firedodo_d3d12_static_instancing::staticInstancingEnabled();
                for (std::size_t dsi = 0u; dsi < dsCount; ++dsi)
                {
                    const U32 oi = indirectDoubleSidedStaticOis[dsi];
                    if (oi >= sceneDrawViews.sortedOpaqueCount) continue;
                    const U32 di = sceneDrawViews.sortedOpaquePtr[oi].di;
                    if (di >= activeDrawsTotalCount || di >= sceneDrawViews.drawToPacketIdxCount) continue;
                    const U32 pktIdx = sceneDrawViews.drawToPacketIdxPtr[di];
                    if (pktIdx == 0xFFFFFFFFu) continue;
                    const auto& draw = activeDrawsRef[di];
                    U32 instCount = 1u;
                    if (dsInstOn)
                    {
                        while (dsi + instCount < dsCount &&
                               instCount < firedodo_d3d12_static_instancing::kMaxStaticInstanceRunCpu)
                        {
                            const U32 nxtOi = indirectDoubleSidedStaticOis[dsi + instCount];
                            if (nxtOi >= sceneDrawViews.sortedOpaqueCount) break;
                            const U32 nxtDi = sceneDrawViews.sortedOpaquePtr[nxtOi].di;
                            if (nxtDi >= activeDrawsTotalCount || nxtDi >= sceneDrawViews.drawToPacketIdxCount) break;
                            const U32 nxtPkt = sceneDrawViews.drawToPacketIdxPtr[nxtDi];
                            const auto& nxtDraw = activeDrawsRef[nxtDi];
                            if (!firedodo_d3d12_static_instancing::canExtendDirectStaticRun(
                                    pktIdx, instCount, draw.indexCount, draw.firstIndex, draw.baseVertex,
                                    nxtPkt, nxtDraw.indexCount, nxtDraw.firstIndex, nxtDraw.baseVertex))
                            {
                                break;
                            }
                            ++instCount;
                        }
                        if (instCount > 1u)
                        {
                            firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                            firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.prepassDirectMergedDraws.fetch_add(instCount - 1u, std::memory_order_relaxed);
                            dsi += static_cast<std::size_t>(instCount - 1u);
                        }
                    }
                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                    recList->DrawIndexedInstanced(draw.indexCount, instCount, draw.firstIndex, draw.baseVertex, 0u);
                    ++ls.drawIndexedCount;
                }
            }
            if (ng.opaqueBackCullActive && !indirectDoubleSidedStaticMaskOis.empty() &&
                ng.bindlessPrepassMaskDoubleSidedPso && staticBuffersReady &&
                sceneDrawViews.sortedOpaquePtr && sceneDrawViews.drawToPacketIdxPtr)
            {
                recList->SetPipelineState(ng.bindlessPrepassMaskDoubleSidedPso);
                recList->IASetVertexBuffers(0u, 1u, &staticVbv);
                recList->IASetIndexBuffer(&staticIbv);
                ++ls.psoSwitchCount;
                const std::size_t dsMaskCount = indirectDoubleSidedStaticMaskOis.size();
                const bool dsMaskInstOn = firedodo_d3d12_static_instancing::staticInstancingEnabled();
                for (std::size_t dsi = 0u; dsi < dsMaskCount; ++dsi)
                {
                    const U32 oi = indirectDoubleSidedStaticMaskOis[dsi];
                    if (oi >= sceneDrawViews.sortedOpaqueCount) continue;
                    const U32 di = sceneDrawViews.sortedOpaquePtr[oi].di;
                    if (di >= activeDrawsTotalCount || di >= sceneDrawViews.drawToPacketIdxCount) continue;
                    const U32 pktIdx = sceneDrawViews.drawToPacketIdxPtr[di];
                    if (pktIdx == 0xFFFFFFFFu) continue;
                    const auto& draw = activeDrawsRef[di];
                    U32 instCount = 1u;
                    if (dsMaskInstOn)
                    {
                        while (dsi + instCount < dsMaskCount &&
                               instCount < firedodo_d3d12_static_instancing::kMaxStaticInstanceRunCpu)
                        {
                            const U32 nxtOi = indirectDoubleSidedStaticMaskOis[dsi + instCount];
                            if (nxtOi >= sceneDrawViews.sortedOpaqueCount) break;
                            const U32 nxtDi = sceneDrawViews.sortedOpaquePtr[nxtOi].di;
                            if (nxtDi >= activeDrawsTotalCount || nxtDi >= sceneDrawViews.drawToPacketIdxCount) break;
                            const U32 nxtPkt = sceneDrawViews.drawToPacketIdxPtr[nxtDi];
                            const auto& nxtDraw = activeDrawsRef[nxtDi];
                            if (!firedodo_d3d12_static_instancing::canExtendDirectStaticRun(
                                    pktIdx, instCount, draw.indexCount, draw.firstIndex, draw.baseVertex,
                                    nxtPkt, nxtDraw.indexCount, nxtDraw.firstIndex, nxtDraw.baseVertex))
                            {
                                break;
                            }
                            ++instCount;
                        }
                        if (instCount > 1u)
                        {
                            firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                            firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.prepassDirectMergedDraws.fetch_add(instCount - 1u, std::memory_order_relaxed);
                            dsi += static_cast<std::size_t>(instCount - 1u);
                        }
                    }
                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                    recList->DrawIndexedInstanced(draw.indexCount, instCount, draw.firstIndex, draw.baseVertex, 0u);
                    ++ls.drawIndexedCount;
                }
            }
            if (pipeStatsPre)
            {
                recList->EndQuery(st.directPresentPipeStatsQueryHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, psPreIdx);
            }
        }
        if (mainImpostorBillboardCount > 0u && ng.impostorBillboardPrepassPso != nullptr)
        {
            emitImpostorBillboardsOnList(
                recList,
                ls,
                ng.impostorBillboardPrepassPso,
                1u,
                0u,
                mainImpostorBillboardCount,
                false);
        }
        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 8u);
            noteDirectNativeTimestampMask(st, slot, 1u << 8u);
        }

        // Build Frame N Hi-Z Pyramid from Prepass_Early Depth
        {
            D3D12_RESOURCE_BARRIER preToHiZ[2] = {};
            preToHiZ[0] = makeBufTransition(
                st.directPresentDepthD3D12,
                D3D12_RESOURCE_STATE_DEPTH_WRITE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            preToHiZ[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preToHiZ[1].Transition.pResource = ng.directPresentHiZPyramidD3D12;
            preToHiZ[1].Transition.Subresource = 0u;
            preToHiZ[1].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            preToHiZ[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            recList->ResourceBarrier(2u, preToHiZ);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += 2u;

            recList->SetComputeRootSignature(ng.hiZCsRootSig);
            recList->SetComputeRootDescriptorTable(2u, nextGenSvGpuHandle(ng, slot, 5u));
            ++ls.rootDescTableCalls;

            recList->SetPipelineState(ng.hiZMip0CsPso);
            ++ls.psoSwitchCount;
            const U32 mip0Consts[8] = {
                renderW, renderH, renderW, renderH, reverseMainDepthPrepass ? 1u : 0u, 0u, 0u, 0u};
            recList->SetComputeRoot32BitConstants(0u, 8u, mip0Consts, 0u);
            recList->SetComputeRootDescriptorTable(1u, nextGenSvGpuHandle(ng, slot, 5u));
            recList->SetComputeRootDescriptorTable(3u, nextGenSvGpuHandle(ng, slot, 23u));
            ls.rootDescTableCalls += 2u;
            recList->Dispatch((renderW + 7u) / 8u, (renderH + 7u) / 8u, 1u);

            if (ng.hiZMipCount > 1u)
            {
                recList->SetPipelineState(ng.hiZDownCsPso);
                ++ls.psoSwitchCount;
                U32 srcW = renderW;
                U32 srcH = renderH;
                for (U32 m = 1u; m < ng.hiZMipCount; ++m)
                {
                    const U32 dstW = std::max<U32>(1u, srcW >> 1u);
                    const U32 dstH = std::max<U32>(1u, srcH >> 1u);

                    D3D12_RESOURCE_BARRIER mipStep[2] = {};
                    mipStep[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    mipStep[0].Transition.pResource = ng.directPresentHiZPyramidD3D12;
                    mipStep[0].Transition.Subresource = m - 1u;
                    mipStep[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    mipStep[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

                    mipStep[1] = mipStep[0];
                    mipStep[1].Transition.Subresource = m;
                    mipStep[1].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    mipStep[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    recList->ResourceBarrier(2u, mipStep);
                    ++ls.resourceBarrierCalls;
                    ls.resourceTransitionsCount += 2u;

                    const U32 downConsts[8] = {
                        srcW, srcH, dstW, dstH, reverseMainDepthPrepass ? 1u : 0u, 0u, 0u, 0u};
                    recList->SetComputeRoot32BitConstants(0u, 8u, downConsts, 0u);
                    recList->SetComputeRootDescriptorTable(1u, nextGenSvGpuHandle(ng, slot, 9u + m - 1u));
                    recList->SetComputeRootDescriptorTable(3u, nextGenSvGpuHandle(ng, slot, 23u + m));
                    ls.rootDescTableCalls += 2u;
                    recList->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);

                    srcW = dstW;
                    srcH = dstH;
                }
            }

            D3D12_RESOURCE_BARRIER hiZDone[2] = {};
            hiZDone[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            hiZDone[0].Transition.pResource = ng.directPresentHiZPyramidD3D12;
            hiZDone[0].Transition.Subresource = ng.hiZMipCount - 1u;
            hiZDone[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            hiZDone[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            hiZDone[1] = makeBufTransition(
                st.directPresentDepthD3D12,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_DEPTH_WRITE);
            recList->ResourceBarrier(2u, hiZDone);
            ++ls.resourceBarrierCalls;
            ls.resourceTransitionsCount += 2u;
        }

        // Stage 2 Compute: Classify -> PrefixScan -> Emit (21 buckets at base 6: 6..11 Late + 12..26 Lit)
        {
            const U32 staticInstCullBitS2 = firedodo_d3d12_static_instancing::staticInstancingEnabled()
                ? firedodo_d3d12_static_instancing::kIndirectCullModeStaticInstancing
                : 0u;
            if (staticInstCullBitS2 != 0u)
            {
                firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.gpuIndirectInstDispatches.fetch_add(1u, std::memory_order_relaxed);
            }
            const U32 smoothLodCullBitS2 = (pktSettings.renderSmoothLodTransitions && persistentSceneActiveThisFrame)
                ? firedodo_d3d12_gpu_scene::kIndirectCullModeSmoothLodCrossfade
                : 0u;
            cullCb.cullModeFlags = (reverseMainDepthPrepass ? 1u : 0u) | persistentCullBit | staticInstCullBitS2 | smoothLodCullBitS2;
            cullCb.bucketCountAndBase = 21u | (6u << 16u);

            auto runS2Classify = [&](ID3D12GraphicsCommandList* cl) {
                cl->SetComputeRootSignature(ng.indirectCullRootSig);
                cl->SetComputeRoot32BitConstants(0u, 44u, &cullCb, 0u);
                if (activeLodTableVa != 0u)
                {
                    cl->SetComputeRootShaderResourceView(3u, activeLodTableVa);
                }
                if (activeOrderedSlotsVa != 0u)
                {
                    cl->SetComputeRootShaderResourceView(4u, activeOrderedSlotsVa);
                }
                cl->SetPipelineState(ng.indirectClassifyStage2Pso);
                ++ls.psoSwitchCount;
                cl->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 24u));
                cl->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 28u));
                ls.rootDescTableCalls += 2u;
                if (numCullGroups > 0u)
                {
                    cl->Dispatch(numCullGroups, 1u, 1u);
                }
            };
            auto runS2PrefixScan = [&](ID3D12GraphicsCommandList* cl) {
                cl->SetPipelineState(ng.indirectBucketPrefixScanPso);
                ++ls.psoSwitchCount;
                cl->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 8u));
                cl->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 12u));
                ls.rootDescTableCalls += 2u;
                cl->Dispatch(1u, 1u, 1u);
            };
            auto runS2Emit = [&](ID3D12GraphicsCommandList* cl) {
                cl->SetPipelineState(ng.indirectEmitOrderedPso);
                ++ls.psoSwitchCount;
                cl->SetComputeRootDescriptorTable(1u, indirectSvGpuHandle(ng, slot, 32u));
                cl->SetComputeRootDescriptorTable(2u, indirectSvGpuHandle(ng, slot, 36u));
                ls.rootDescTableCalls += 2u;
                if (numCullGroups > 0u)
                {
                    cl->Dispatch(numCullGroups, 1u, 1u);
                }
            };

            if (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled())
            {
                using namespace firedodo_d3d12_render_graph;
                static thread_local FiredodoRenderGraph sIndS2Rg{};
                sIndS2Rg.reset();

                auto declBuf = [&](const char* nm, ID3D12Resource* res, RgResourceAccess initA, RgResourceAccess finA) {
                    RgResourceDesc d{};
                    d.name = nm;
                    d.kind = RgResourceKind::Buffer;
                    d.resource = res;
                    d.initialAccess = initA;
                    d.finalAccess = finA;
                    d.isPersistentHistory = true;
                    d.isAliasEligible = false;
                    return sIndS2Rg.declareResource(d);
                };
                const std::uint32_t rVis1 = declBuf(
                    "IndirectVisFlags1", ng.indirectVisFlagsDefault[1],
                    ng.indirectVisFlagsInSrvState[1] ? RgResourceAccess::ShaderReadNonPS : RgResourceAccess::Common,
                    RgResourceAccess::ShaderReadNonPS);
                const std::uint32_t rGrpCnt = declBuf(
                    "IndirectGroupCounts", ng.indirectGroupCountsDefault,
                    RgResourceAccess::ShaderReadNonPS, RgResourceAccess::ShaderReadNonPS);
                const std::uint32_t rGrpOff = declBuf(
                    "IndirectGroupOffsets", ng.indirectGroupOffsetsDefault,
                    RgResourceAccess::ShaderReadNonPS, RgResourceAccess::ShaderReadNonPS);
                const std::uint32_t rBktCnt = declBuf(
                    "IndirectBucketCounts", ng.indirectBucketCountsDefault,
                    RgResourceAccess::IndirectArg, RgResourceAccess::IndirectArg);
                const std::uint32_t rIndArgs = declBuf(
                    "IndirectArgs", ng.indirectArgsDefault,
                    RgResourceAccess::IndirectArg, RgResourceAccess::IndirectArg);

                const RgPassAccess clsAcc[2] = {
                    {rVis1, RgResourceAccess::UnorderedAccess},
                    {rGrpCnt, RgResourceAccess::UnorderedAccess}};
                const RgPassAccess scanAcc[3] = {
                    {rGrpCnt, RgResourceAccess::ShaderReadCS},
                    {rGrpOff, RgResourceAccess::UnorderedAccess},
                    {rBktCnt, RgResourceAccess::UnorderedAccess}};
                const RgPassAccess emitAcc[4] = {
                    {rVis1, RgResourceAccess::ShaderReadCS},
                    {rGrpOff, RgResourceAccess::ShaderReadCS},
                    {rBktCnt, RgResourceAccess::UnorderedAccess},
                    {rIndArgs, RgResourceAccess::UnorderedAccess}};
                const RgPassAccess finAcc[2] = {
                    {rBktCnt, RgResourceAccess::IndirectArg},
                    {rIndArgs, RgResourceAccess::IndirectArg}};

                auto tCls = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                    (*static_cast<decltype(&runS2Classify)>(raw))(cl);
                };
                auto tScan = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                    (*static_cast<decltype(&runS2PrefixScan)>(raw))(cl);
                };
                auto tEmit = +[](void* raw, ID3D12GraphicsCommandList* cl) {
                    (*static_cast<decltype(&runS2Emit)>(raw))(cl);
                };
                const std::uint32_t pCls = sIndS2Rg.addPass(
                    "Main_IndirectS2Classify", RgQueueKind::Direct, clsAcc, 2u, tCls, &runS2Classify);
                const std::uint32_t pScan = sIndS2Rg.addPass(
                    "Main_IndirectS2PrefixScan", RgQueueKind::Direct, scanAcc, 3u, tScan, &runS2PrefixScan);
                const std::uint32_t pEmit = sIndS2Rg.addPass(
                    "Main_IndirectS2Emit", RgQueueKind::Direct, emitAcc, 4u, tEmit, &runS2Emit);
                const std::uint32_t pFin = sIndS2Rg.addPass(
                    "Main_IndirectS2Finalize", RgQueueKind::Direct, finAcc, 2u, nullptr, nullptr);
                sIndS2Rg.addDependency(pCls, pScan);
                sIndS2Rg.addDependency(pScan, pEmit);
                sIndS2Rg.addDependency(pEmit, pFin);
                if (sIndS2Rg.compile(false))
                {
                    sIndS2Rg.execute(
                        recList, false,
                        &ls.resourceBarrierCalls,
                        &ls.resourceTransitionsCount);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgOpaqueExec.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.fetch_add(4u, std::memory_order_relaxed);
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER s2ToUav[5] = {
                    makeBufTransition(
                        ng.indirectVisFlagsDefault[1],
                        ng.indirectVisFlagsInSrvState[1]
                            ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                            : D3D12_RESOURCE_STATE_COMMON,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                    makeBufTransition(
                        ng.indirectGroupCountsDefault,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                    makeBufTransition(
                        ng.indirectGroupOffsetsDefault,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                    makeBufTransition(
                        ng.indirectBucketCountsDefault,
                        D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                    makeBufTransition(
                        ng.indirectArgsDefault,
                        D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
                recList->ResourceBarrier(5u, s2ToUav);
                ++ls.resourceBarrierCalls;
                ls.resourceTransitionsCount += 5u;

                runS2Classify(recList);

                D3D12_RESOURCE_BARRIER s2ClsToScan[2] = {
                    makeBufTransition(
                        ng.indirectVisFlagsDefault[1],
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                    makeBufTransition(
                        ng.indirectGroupCountsDefault,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
                recList->ResourceBarrier(2u, s2ClsToScan);
                ++ls.resourceBarrierCalls;
                ls.resourceTransitionsCount += 2u;

                runS2PrefixScan(recList);

                D3D12_RESOURCE_BARRIER s2ScanToEmit = makeBufTransition(
                    ng.indirectGroupOffsetsDefault,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                recList->ResourceBarrier(1u, &s2ScanToEmit);
                ++ls.resourceBarrierCalls;
                ++ls.resourceTransitionsCount;

                runS2Emit(recList);

                D3D12_RESOURCE_BARRIER s2EmitToArgs[2] = {
                    makeBufTransition(
                        ng.indirectBucketCountsDefault,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT),
                    makeBufTransition(
                        ng.indirectArgsDefault,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)};
                recList->ResourceBarrier(2u, s2EmitToArgs);
                ++ls.resourceBarrierCalls;
                ls.resourceTransitionsCount += 2u;
            }
        }

        // Stage 2 Raster: Prepass_Late ExecuteIndirect (slots 6..11) for disoccluded CANDIDATE_RETEST draws
        if (hasValidPrevHiZForStage1)
        {
            emitIndirectPrepassBuckets(6u);
        }

        emitBindlessSnowBlanketPrepassOnList(recList, ls);
        emitBindlessFurShellPrepassOnList(recList, ls);

        emitDirectNativeSkyVelocityFill(
            recList, ls, ng, hasValidPrevCamRelHistory, reverseMainDepthPrepass,
            renderW, renderH, vpDesc, fullScissor, dsv, unjitteredInvViewProj);

        D3D12_RESOURCE_BARRIER preToSrv[3] = {
            makeBufTransition(
                ng.directPresentVelocityD3D12,
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                kReadBoth),
            makeBufTransition(
                ng.directPresentThinGBufferD3D12,
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                kReadBoth),
            {}};
        UINT preToSrvCount = 2u;
        if (ng.directPresentPrimaryAlbedoD3D12)
        {
            preToSrv[2] = makeBufTransition(
                ng.directPresentPrimaryAlbedoD3D12,
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            preToSrvCount = 3u;
        }
        recList->ResourceBarrier(preToSrvCount, preToSrv);
        ++ls.resourceBarrierCalls;
        ls.resourceTransitionsCount += preToSrvCount;
        recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 9u);
            noteDirectNativeTimestampMask(st, slot, 1u << 9u);
        }
        recordWaveCGtaoOnList(recList, ls);
    }

    void DirectNativePresentRecorder::recordIndirectLitAndSky(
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
        if (totalPrepassDraws > 0u)
        {
            D3D12ScopedPixEvent pixIndLit(recList, L"Pass_IndirectOpaqueAndMasked");
            bindBindlessGraphicsSceneState(recList, 0u, true);

            ID3D12PipelineState* curPso = nullptr;
            int curArena = -1;
            bool vrsCoarseActive = false;
            bool emittedLitOpqTs = false;
            bool pipeStatsLit = false;
            const U32 psLitIdx =
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentPipeStatsPerFrame + 2u;
            if (st.directPresentPipeStatsCaptureThisFrame &&
                st.directPresentPipeStatsQueryHeap &&
                (st.directPresentPipeStatsWrittenMasks[slot].fetch_or(1u << 2u, std::memory_order_acq_rel) & (1u << 2u)) == 0u)
            {
                recList->BeginQuery(st.directPresentPipeStatsQueryHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, psLitIdx);
                pipeStatsLit = true;
            }
            for (U32 litB = 0u; litB < 15u; ++litB)
            {
                if (litB == 12u && !emittedLitOpqTs)
                {
                    if (st.directPresentTimestampQueryHeap)
                    {
                        recList->EndQuery(
                            st.directPresentTimestampQueryHeap,
                            D3D12_QUERY_TYPE_TIMESTAMP,
                            slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 13u);
                        noteDirectNativeTimestampMask(st, slot, 1u << 13u);
                    }
                    emittedLitOpqTs = true;
                }
                const U32 srcMaxCmds = srcLitBucketCounts[litB];
                if (srcMaxCmds == 0u) continue;
                const U32 maxCmds = (pktSettings.renderSmoothLodTransitions && persistentSceneActiveThisFrame)
                    ? std::min<U32>(srcMaxCmds * 2u, ng.indirectArgsMaxDrawsPerBucket)
                    : srcMaxCmds;
                const int wantArena = static_cast<int>(litB % 3u);
                if (wantArena == 2 && !gpuSkinnedBuffersReady) continue;
                if (wantArena == 1 && !staticBuffersReady) continue;
                if (wantArena == 0 && !dynamicBuffersReady) continue;

                ID3D12PipelineState* wantPso = nullptr;
                if (litB < 12u)
                {
                    const U32 specKind = (litB / 3u) & 3u;
                    if (ng.opaqueBackCullActive && (wantArena == 2 || wantArena == 0) &&
                        ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[specKind])
                    {
                        wantPso = ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[specKind];
                    }
                    else
                    {
                        wantPso = ng.bindlessLitOpaqueZeroWritePso[specKind]
                            ? ng.bindlessLitOpaqueZeroWritePso[specKind]
                            : ng.bindlessLitOpaqueZeroWritePso[0];
                    }
                }
                else
                {
                    if (ng.opaqueBackCullActive && (wantArena == 2 || wantArena == 0) &&
                        (ng.bindlessAlphaMaskZeroWriteDoubleSidedPso || ng.bindlessAlphaMaskDepthWriteDoubleSidedPso))
                    {
                        wantPso = ng.bindlessAlphaMaskZeroWriteDoubleSidedPso
                            ? ng.bindlessAlphaMaskZeroWriteDoubleSidedPso
                            : ng.bindlessAlphaMaskDepthWriteDoubleSidedPso;
                    }
                    else
                    {
                        wantPso = ng.bindlessAlphaMaskZeroWritePso
                            ? ng.bindlessAlphaMaskZeroWritePso
                            : ng.bindlessAlphaMaskDepthWritePso;
                    }
                }
                if (!wantPso) continue;

                const bool wantCoarseVrs = vrsReadyForOpaqueDraws && !ng.indirectSplitValidThisFrame && (litB < 12u) && (wantArena != 2);
                if (wantCoarseVrs != vrsCoarseActive)
                {
                    applyNativeVrsOnList(recList, wantCoarseVrs);
                    vrsCoarseActive = wantCoarseVrs;
                }

                if (curPso != wantPso)
                {
                    recList->SetPipelineState(wantPso);
                    curPso = wantPso;
                    ++ls.psoSwitchCount;
                }
                if (curArena != wantArena)
                {
                    const D3D12_VERTEX_BUFFER_VIEW* vbv = (wantArena == 2)
                        ? &gpuSkinnedVbv
                        : (wantArena == 1 ? &staticVbv : &dynamicVbv);
                    const D3D12_INDEX_BUFFER_VIEW* ibv = (wantArena == 2)
                        ? &gpuRiggedIbv
                        : (wantArena == 1 ? &staticIbv : &dynamicIbv);
                    recList->IASetVertexBuffers(0u, 1u, vbv);
                    recList->IASetIndexBuffer(ibv);
                    curArena = wantArena;
                }

                const U32 bucketSlot = 12u + litB;
                recList->ExecuteIndirect(
                    ng.bindlessIndirectCmdSig,
                    maxCmds,
                    ng.indirectArgsDefault,
                    static_cast<UINT64>(bucketSlot) * ng.indirectArgsMaxDrawsPerBucket *
                        sizeof(FiredodoGpuIndirectDrawCmd),
                    ng.indirectBucketCountsDefault,
                    static_cast<UINT64>(bucketSlot) * sizeof(U32));
                ++ls.indirectBucketsDrawn;
            }
            if (ng.opaqueBackCullActive && !indirectDoubleSidedStaticOis.empty() &&
                staticBuffersReady && sceneDrawViews.sortedOpaquePtr && sceneDrawViews.drawToPacketIdxPtr)
            {
                if (vrsCoarseActive)
                {
                    applyNativeVrsOnList(recList, false);
                    vrsCoarseActive = false;
                }
                ID3D12PipelineState* dsCurPso = nullptr;
                recList->IASetVertexBuffers(0u, 1u, &staticVbv);
                recList->IASetIndexBuffer(&staticIbv);
                const std::size_t dsLitCount = indirectDoubleSidedStaticOis.size();
                const bool dsLitInstOn = firedodo_d3d12_static_instancing::staticInstancingEnabled();
                for (std::size_t dsi = 0u; dsi < dsLitCount; ++dsi)
                {
                    const U32 oi = indirectDoubleSidedStaticOis[dsi];
                    if (oi >= sceneDrawViews.sortedOpaqueCount) continue;
                    const auto& entry = sceneDrawViews.sortedOpaquePtr[oi];
                    if (entry.di >= activeDrawsTotalCount || entry.di >= sceneDrawViews.drawToPacketIdxCount) continue;
                    const U32 pktIdx = sceneDrawViews.drawToPacketIdxPtr[entry.di];
                    if (pktIdx == 0xFFFFFFFFu) continue;
                    const U32 sk = entry.specializedKind & 3u;
                    ID3D12PipelineState* dsPso = ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[sk]
                        ? ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[sk]
                        : ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[0];
                    if (!dsPso) continue;
                    if (dsCurPso != dsPso)
                    {
                        recList->SetPipelineState(dsPso);
                        dsCurPso = dsPso;
                        ++ls.psoSwitchCount;
                    }
                    const auto& draw = activeDrawsRef[entry.di];
                    U32 instCount = 1u;
                    if (dsLitInstOn)
                    {
                        while (dsi + instCount < dsLitCount &&
                               instCount < firedodo_d3d12_static_instancing::kMaxStaticInstanceRunCpu)
                        {
                            const U32 nxtOi = indirectDoubleSidedStaticOis[dsi + instCount];
                            if (nxtOi >= sceneDrawViews.sortedOpaqueCount) break;
                            const auto& nxtEntry = sceneDrawViews.sortedOpaquePtr[nxtOi];
                            if (nxtEntry.di >= activeDrawsTotalCount || nxtEntry.di >= sceneDrawViews.drawToPacketIdxCount) break;
                            const U32 nxtSk = nxtEntry.specializedKind & 3u;
                            ID3D12PipelineState* nxtDsPso = ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[nxtSk]
                                ? ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[nxtSk]
                                : ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[0];
                            if (nxtDsPso != dsPso) break;
                            const U32 nxtPkt = sceneDrawViews.drawToPacketIdxPtr[nxtEntry.di];
                            const auto& nxtDraw = activeDrawsRef[nxtEntry.di];
                            if (!firedodo_d3d12_static_instancing::canExtendDirectStaticRun(
                                    pktIdx, instCount, draw.indexCount, draw.firstIndex, draw.baseVertex,
                                    nxtPkt, nxtDraw.indexCount, nxtDraw.firstIndex, nxtDraw.baseVertex))
                            {
                                break;
                            }
                            ++instCount;
                        }
                        if (instCount > 1u)
                        {
                            firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                            firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.litDirectMergedDraws.fetch_add(instCount - 1u, std::memory_order_relaxed);
                            dsi += static_cast<std::size_t>(instCount - 1u);
                        }
                    }
                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                    recList->DrawIndexedInstanced(draw.indexCount, instCount, draw.firstIndex, draw.baseVertex, 0u);
                    ++ls.drawIndexedCount;
                }
            }
            if (ng.opaqueBackCullActive && !indirectDoubleSidedStaticMaskOis.empty() &&
                staticBuffersReady && sceneDrawViews.sortedOpaquePtr && sceneDrawViews.drawToPacketIdxPtr)
            {
                ID3D12PipelineState* dsMaskLitPso = ng.bindlessAlphaMaskZeroWriteDoubleSidedPso
                    ? ng.bindlessAlphaMaskZeroWriteDoubleSidedPso
                    : ng.bindlessAlphaMaskDepthWriteDoubleSidedPso;
                if (dsMaskLitPso)
                {
                    if (vrsCoarseActive)
                    {
                        applyNativeVrsOnList(recList, false);
                        vrsCoarseActive = false;
                    }
                    recList->SetPipelineState(dsMaskLitPso);
                    recList->IASetVertexBuffers(0u, 1u, &staticVbv);
                    recList->IASetIndexBuffer(&staticIbv);
                    ++ls.psoSwitchCount;
                    const std::size_t dsMaskLitCount = indirectDoubleSidedStaticMaskOis.size();
                    const bool dsMaskLitInstOn = firedodo_d3d12_static_instancing::staticInstancingEnabled();
                    for (std::size_t dsi = 0u; dsi < dsMaskLitCount; ++dsi)
                    {
                        const U32 oi = indirectDoubleSidedStaticMaskOis[dsi];
                        if (oi >= sceneDrawViews.sortedOpaqueCount) continue;
                        const auto& entry = sceneDrawViews.sortedOpaquePtr[oi];
                        if (entry.di >= activeDrawsTotalCount || entry.di >= sceneDrawViews.drawToPacketIdxCount) continue;
                        const U32 pktIdx = sceneDrawViews.drawToPacketIdxPtr[entry.di];
                        if (pktIdx == 0xFFFFFFFFu) continue;
                        const auto& draw = activeDrawsRef[entry.di];
                        U32 instCount = 1u;
                        if (dsMaskLitInstOn)
                        {
                            while (dsi + instCount < dsMaskLitCount &&
                                   instCount < firedodo_d3d12_static_instancing::kMaxStaticInstanceRunCpu)
                            {
                                const U32 nxtOi = indirectDoubleSidedStaticMaskOis[dsi + instCount];
                                if (nxtOi >= sceneDrawViews.sortedOpaqueCount) break;
                                const auto& nxtEntry = sceneDrawViews.sortedOpaquePtr[nxtOi];
                                if (nxtEntry.di >= activeDrawsTotalCount || nxtEntry.di >= sceneDrawViews.drawToPacketIdxCount) break;
                                const U32 nxtPkt = sceneDrawViews.drawToPacketIdxPtr[nxtEntry.di];
                                const auto& nxtDraw = activeDrawsRef[nxtEntry.di];
                                if (!firedodo_d3d12_static_instancing::canExtendDirectStaticRun(
                                        pktIdx, instCount, draw.indexCount, draw.firstIndex, draw.baseVertex,
                                        nxtPkt, nxtDraw.indexCount, nxtDraw.firstIndex, nxtDraw.baseVertex))
                                {
                                    break;
                                }
                                ++instCount;
                            }
                            if (instCount > 1u)
                            {
                                firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                                firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.litDirectMergedDraws.fetch_add(instCount - 1u, std::memory_order_relaxed);
                                dsi += static_cast<std::size_t>(instCount - 1u);
                            }
                        }
                        recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                        recList->DrawIndexedInstanced(draw.indexCount, instCount, draw.firstIndex, draw.baseVertex, 0u);
                        ++ls.drawIndexedCount;
                    }
                }
            }
            if (pipeStatsLit)
            {
                recList->EndQuery(st.directPresentPipeStatsQueryHeap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, psLitIdx);
            }
            if (!emittedLitOpqTs && st.directPresentTimestampQueryHeap)
            {
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 13u);
                noteDirectNativeTimestampMask(st, slot, 1u << 13u);
            }
            if (vrsCoarseActive)
            {
                applyNativeVrsOnList(recList, false);
                vrsCoarseActive = false;
            }
        }
        else if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 13u);
            noteDirectNativeTimestampMask(st, slot, 1u << 13u);
        }
        if (mainImpostorBillboardCount > 0u)
        {
            ID3D12PipelineState* bbLitPso = (prepassRanDraws && ng.impostorBillboardLitZeroWritePso)
                ? ng.impostorBillboardLitZeroWritePso
                : ng.impostorBillboardLitDepthWritePso;
            if (bbLitPso)
            {
                if (totalPrepassDraws == 0u)
                {
                    bindBindlessGraphicsSceneState(recList, 0u, true);
                }
                emitImpostorBillboardsOnList(
                    recList, ls, bbLitPso, 0u, 0u, mainImpostorBillboardCount, false);
            }
        }
        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 14u);
            noteDirectNativeTimestampMask(st, slot, 1u << 14u);
        }

        if (snowBlanket3DActiveThisFrame)
        {
            emitBindlessSnowBlanketLitOnList(recList, ls);
        }
        if (furShellUpsampleStagedThisFrame)
        {
            emitBindlessFurShellLitOnList(recList, ls);
        }

        if (ng.bindlessSkyPso && ng.bindlessPassCbUpload[slot])
        {
            if (totalPrepassDraws == 0u && mainImpostorBillboardCount == 0u)
            {
                bindBindlessGraphicsSceneState(recList, 0u, true);
            }
            emitBindlessSkyPassOnList(recList, ls);
            recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
            if (!freshWorkerCmdList)
            {
                std::array<float, 4> skyRestoreEm{};
                initSceneGraphicsCmdListState(recList, ls, true, skyRestoreEm);
                lastPbrEmissiveRgb = skyRestoreEm;
            }
        }
        else
        {
            std::array<float, 4> skyRestoreEm{};
            initSceneGraphicsCmdListState(recList, ls, true, skyRestoreEm);
            recList->SetGraphicsRoot32BitConstants(0u, 8u, frameSunAndCamConsts, 32u);
            emitSkyProceduralPassOnList(recList, ls);
            recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
            if (!freshWorkerCmdList)
            {
                lastPbrEmissiveRgb = skyRestoreEm;
            }
        }
        if (st.directPresentTimestampQueryHeap)
        {
            recList->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 11u);
            noteDirectNativeTimestampMask(st, slot, 1u << 11u);
        }
    }

    void DirectNativePresentRecorder::recordOpaqueChunkOnList(
        ID3D12GraphicsCommandList* recList,
        WorkerSceneRecordStats& ls,
        std::size_t oiBeg,
        std::size_t oiEnd,
        bool freshWorkerCmdList,
        bool emitSkyAfter) noexcept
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
        const std::size_t clampedOiEnd = std::min<std::size_t>(oiEnd, sceneDrawViews.sortedOpaqueCount);
        if (bindlessActiveThisFrame)
        {
            if (sceneDrawViews.sortedOpaquePtr && oiBeg < clampedOiEnd)
            {
                D3D12ScopedPixEvent pixOpScope(recList, L"Pass_BindlessOpaqueAndMasked");
                bindBindlessGraphicsSceneState(recList, 0u, true);
                ID3D12PipelineState* curBlPso = nullptr;
                int curBlArena = -1;
                bool predicationActive = false;

                for (std::size_t oi = oiBeg; oi < clampedOiEnd; ++oi)
                {
                    const auto& entry = sceneDrawViews.sortedOpaquePtr[oi];
                    if (entry.di >= activeDrawsTotalCount) continue;
                    const U32 pktIdx = (sceneDrawViews.drawToPacketIdxPtr && entry.di < sceneDrawViews.drawToPacketIdxCount)
                        ? sceneDrawViews.drawToPacketIdxPtr[entry.di]
                        : 0xFFFFFFFFu;
                    if (pktIdx == 0xFFFFFFFFu) continue;
                    const auto& draw = activeDrawsRef[entry.di];
                    const bool isGpuSkinnedItem = (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                    const int wantArena = isGpuSkinnedItem ? 2 : (draw.useStaticArena ? 1 : 0);
                    if (wantArena == 2 && !gpuSkinnedBuffersReady) continue;
                    if (wantArena == 1 && !staticBuffersReady) continue;
                    if (wantArena == 0 && !dynamicBuffersReady) continue;

                    if (hiZPredicationReady && ng.directPresentHiZPredicationDefault != nullptr &&
                        oi < pureOpaqueDrawCount && entry.pipelineKind == 0u)
                    {
                        recList->SetPredication(
                            ng.directPresentHiZPredicationDefault,
                            static_cast<UINT64>(oi) * sizeof(U64),
                            D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
                        predicationActive = true;
                    }
                    else if (predicationActive)
                    {
                        recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
                        predicationActive = false;
                    }

                    ID3D12PipelineState* wantPso = nullptr;
                    if (entry.pipelineKind == 1u)
                    {
                        const bool useMaskDs = ng.opaqueBackCullActive &&
                            (draw.opaqueDoubleSidedOrMirrored || wantArena == 2 || wantArena == 0);
                        if (prepassRanDraws)
                        {
                            wantPso = (useMaskDs && ng.bindlessAlphaMaskZeroWriteDoubleSidedPso)
                                ? ng.bindlessAlphaMaskZeroWriteDoubleSidedPso
                                : ng.bindlessAlphaMaskZeroWritePso;
                        }
                        else
                        {
                            wantPso = (useMaskDs && ng.bindlessAlphaMaskDepthWriteDoubleSidedPso)
                                ? ng.bindlessAlphaMaskDepthWriteDoubleSidedPso
                                : ng.bindlessAlphaMaskDepthWritePso;
                        }
                    }
                    else if (prepassRanDraws)
                    {
                        const U32 sk = entry.specializedKind & 3u;
                        if (ng.opaqueBackCullActive &&
                            (draw.opaqueDoubleSidedOrMirrored || wantArena == 2) &&
                            ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[sk])
                        {
                            wantPso = ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[sk];
                        }
                        else
                        {
                            wantPso = ng.bindlessLitOpaqueZeroWritePso[sk];
                            if (!wantPso) wantPso = ng.bindlessLitOpaqueZeroWritePso[0];
                        }
                    }
                    else
                    {
                        wantPso = (ng.opaqueBackCullActive &&
                                   (draw.opaqueDoubleSidedOrMirrored || wantArena == 2) &&
                                   ng.bindlessLitMeshFallbackDoubleSidedPso)
                            ? ng.bindlessLitMeshFallbackDoubleSidedPso
                            : ng.bindlessLitMeshFallbackPso;
                    }
                    if (!wantPso) continue;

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

                    recList->SetGraphicsRoot32BitConstants(0u, 1u, &pktIdx, 0u);
                    recList->DrawIndexedInstanced(
                        draw.indexCount,
                        1u,
                        draw.firstIndex,
                        draw.baseVertex,
                        0u);
                    ++ls.drawIndexedCount;
                    ++ls.threeDDrawCalls;
                    if (draw.useStaticArena || isGpuSkinnedItem) ++ls.staticDrawsFromArena;
                    else ++ls.dynamicDrawsUploaded;
                }
                if (predicationActive)
                {
                    recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
                }
            }
            bool boundBindlessForChunk = (sceneDrawViews.sortedOpaquePtr && oiBeg < clampedOiEnd);
            if (emitSkyAfter && mainImpostorBillboardCount > 0u)
            {
                ID3D12PipelineState* bbLitPso = (prepassRanDraws && ng.impostorBillboardLitZeroWritePso)
                    ? ng.impostorBillboardLitZeroWritePso
                    : ng.impostorBillboardLitDepthWritePso;
                if (bbLitPso)
                {
                    if (!boundBindlessForChunk)
                    {
                        bindBindlessGraphicsSceneState(recList, 0u, true);
                        boundBindlessForChunk = true;
                    }
                    emitImpostorBillboardsOnList(
                        recList, ls, bbLitPso, 0u, 0u, mainImpostorBillboardCount, false);
                }
            }
            if (emitSkyAfter && snowBlanket3DActiveThisFrame)
            {
                emitBindlessSnowBlanketLitOnList(recList, ls);
                boundBindlessForChunk = true;
            }
            if (emitSkyAfter && furShellUpsampleStagedThisFrame)
            {
                emitBindlessFurShellLitOnList(recList, ls);
                boundBindlessForChunk = true;
            }
            if (emitSkyAfter && ng.bindlessSkyPso && ng.bindlessPassCbUpload[slot])
            {
                if (!boundBindlessForChunk)
                {
                    bindBindlessGraphicsSceneState(recList, 0u, true);
                }
                emitBindlessSkyPassOnList(recList, ls);
                if (!freshWorkerCmdList)
                {
                    std::array<float, 4> restoreEm{};
                    initSceneGraphicsCmdListState(recList, ls, true, restoreEm);
                    lastPbrEmissiveRgb = restoreEm;
                }
            }
            else if (emitSkyAfter || !freshWorkerCmdList)
            {
                std::array<float, 4> restoreEm{};
                initSceneGraphicsCmdListState(recList, ls, true, restoreEm);
                recList->SetGraphicsRoot32BitConstants(0u, 8u, frameSunAndCamConsts, 32u);
                if (emitSkyAfter)
                {
                    emitSkyProceduralPassOnList(recList, ls);
                }
                if (!freshWorkerCmdList)
                {
                    lastPbrEmissiveRgb = restoreEm;
                }
            }
            if (emitSkyAfter && st.directPresentTimestampQueryHeap)
            {
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 11u);
                noteDirectNativeTimestampMask(st, slot, 1u << 11u);
            }
            return;
        }

        PerListMeshBindState bs{};
        if (freshWorkerCmdList)
        {
            initSceneGraphicsCmdListState(recList, ls, true, bs.lastEmissiveRgb);
        }
        else
        {
            bs.lastEmissiveRgb = lastPbrEmissiveRgb;
        }
        recList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        recList->SetGraphicsRoot32BitConstants(0u, 8u, frameSunAndCamConsts, 32u);

        if (st.directPresentLitMeshPso && sceneDrawViews.sortedOpaquePtr && oiBeg < clampedOiEnd)
        {
            D3D12ScopedPixEvent pixOpScope(recList, L"Pass_OpaqueAndMasked");
            bool predicationActive = false;
            bool vrsCoarseActive = false;
            for (std::size_t oi = oiBeg; oi < clampedOiEnd; ++oi)
            {
                const auto& entry = sceneDrawViews.sortedOpaquePtr[oi];
                if (entry.di >= activeDrawsTotalCount) continue;
                const auto& vrsLitDraw = activeDrawsRef[entry.di];
                const bool wantCoarseVrs = vrsReadyForOpaqueDraws && !ng.indirectSplitValidThisFrame &&
                    (entry.pipelineKind == 0u) &&
                    ((vrsLitDraw.materialFlags & (128u | kFiredodoGpuSkinnedArenaFlag)) == 0u);
                if (wantCoarseVrs != vrsCoarseActive)
                {
                    applyNativeVrsOnList(recList, wantCoarseVrs);
                    vrsCoarseActive = wantCoarseVrs;
                }
                if (hiZPredicationReady && ng.directPresentHiZPredicationDefault != nullptr &&
                    oi < pureOpaqueDrawCount && entry.pipelineKind == 0u)
                {
                    recList->SetPredication(
                        ng.directPresentHiZPredicationDefault,
                        static_cast<UINT64>(oi) * sizeof(U64),
                        D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
                    predicationActive = true;
                }
                else if (predicationActive)
                {
                    recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
                    predicationActive = false;
                }
                emitMeshDrawItemOnList(
                    recList,
                    ls,
                    bs,
                    0u,
                    st.directPresentLitMeshPso,
                    activeDrawsRef[entry.di],
                    0u,
                    entry.specializedKind);
            }
            // CRITICAL D3D12 INVARIANT: ALWAYS reset predication & VRS BEFORE sky/Close() on every opaque CL!
            if (predicationActive)
            {
                recList->SetPredication(nullptr, 0u, D3D12_PREDICATION_OP_EQUAL_ZERO);
                predicationActive = false;
            }
            if (vrsCoarseActive)
            {
                applyNativeVrsOnList(recList, false);
                vrsCoarseActive = false;
            }
        }
        if (emitSkyAfter)
        {
            emitSkyProceduralPassOnList(recList, ls);
            if (st.directPresentTimestampQueryHeap)
            {
                recList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 11u);
                noteDirectNativeTimestampMask(st, slot, 1u << 11u);
            }
        }
        if (!freshWorkerCmdList)
        {
            lastPbrEmissiveRgb = bs.lastEmissiveRgb;
        }
    }


    void DirectNativePresentRecorder::recordMultiClAndSerialScene()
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
        (void)pktLocalProbePosAndRadius; (void)pktLocalProbeExtentsAndAmbiance; (void)pktDisplayPolicy;
        auto& staticArenaBatch = *staticArenaBatchStorage;
        const auto& activeVertsRef = *activeVertsPtr;
        const auto& activeIndicesRef = *activeIndicesPtr;
        const auto& activeDrawsRef = *activeDrawsPtr;
        const auto& activeShadowViewProj = *activeShadowViewProjPtr;
        (void)staticArenaBatch;
        (void)activeVertsRef; (void)activeIndicesRef; (void)activeDrawsRef; (void)activeShadowViewProj;
        auto& gpuSkinBatch = *gpuSkinBatchStorage;
        (void)gpuSkinBatch;
    NativeSceneCpuPhaseScope sceneRecordCpu(cpuProbe, CpuPhase::SceneRecord);
    useMultiCl = multiCommandListEnabled() && !zeroGlStartupOrDisconnected &&
        (sceneBuffersReady || mainImpostorBillboardCount > 0u);
    if (useMultiCl)
    {
        NativeSceneCpuPhaseScope parallelRecordCpu(cpuProbe, CpuPhase::ParallelSceneRecord);
        enum class SceneWorkerTaskKind : U8
        {
            ShadowBakeStaticCascade = 0u,
            ShadowAndClear = 1u,
            PrepassPart0 = 2u,
            PrepassPart1AndHiZ = 3u,
            OpaqueChunk = 4u,
            WaterAndAlpha = 5u,
            IndirectPrepassAndHiZ = 6u,
            IndirectLitAndSky = 7u
        };
        struct SceneWorkerTaskDesc
        {
            SceneWorkerTaskKind kind = SceneWorkerTaskKind::OpaqueChunk;
            ID3D12GraphicsCommandList* cl = nullptr;
            std::size_t beg = 0u;
            std::size_t end = 0u;
            bool flag0 = false;
            WorkerSceneRecordStats stats{};
        };

        std::array<SceneWorkerTaskDesc, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists> workerTasks{};
        std::size_t workerTaskCount = 0u;
        U32 nextWorkerPoolSlot = 0u;
        bool allocFailed = false;

        auto allocTaskCl = [&]() noexcept -> ID3D12GraphicsCommandList* {
            ID3D12GraphicsCommandList* wCl = acquireWorkerSceneCmdList(nextWorkerPoolSlot++);
            if (!wCl) allocFailed = true;
            return wCl;
        };

        const bool splitCsmBakeWorkers =
            shadowsToRecord && csmCanUseStaticShadowCache && csmNumCacheMissSlices >= 2u;
        if (splitCsmBakeWorkers)
        {
            for (U32 mi = 0u; mi + 1u < csmNumCacheMissSlices && !allocFailed; ++mi)
            {
                auto& tBake = workerTasks[workerTaskCount++];
                tBake.kind = SceneWorkerTaskKind::ShadowBakeStaticCascade;
                tBake.cl = allocTaskCl();
                tBake.beg = csmMissCascades[mi];
            }
            if (!allocFailed)
            {
                auto& t = workerTasks[workerTaskCount++];
                t.kind = SceneWorkerTaskKind::ShadowAndClear;
                t.cl = allocTaskCl();
                t.beg = csmMissCascades[csmNumCacheMissSlices - 1u];
                t.flag0 = true;
            }
        }
        else if (shadowsToRecord || projShadowsToRecord || planarMirrorTargetsReadyThisFrame)
        {
            auto& t = workerTasks[workerTaskCount++];
            t.kind = SceneWorkerTaskKind::ShadowAndClear;
            t.cl = allocTaskCl();
            t.beg = 0u;
            t.flag0 = false;
        }

        if (indirectActiveThisFrame)
        {
            if (!allocFailed)
            {
                auto& tIndPre = workerTasks[workerTaskCount++];
                tIndPre.kind = SceneWorkerTaskKind::IndirectPrepassAndHiZ;
                tIndPre.cl = allocTaskCl();
            }
            if (!allocFailed)
            {
                auto& tIndLit = workerTasks[workerTaskCount++];
                tIndLit.kind = SceneWorkerTaskKind::IndirectLitAndSky;
                tIndLit.cl = allocTaskCl();
            }
        }
        else
        {
            const bool splitPrepass = prepassTargetsReadyThisFrame && prepassRanDraws && totalPrepassDraws >= 256u;
            const std::size_t prepassMid = splitPrepass ? (totalPrepassDraws / 2u) : 0u;
            if (splitPrepass && !allocFailed)
            {
                auto& t0 = workerTasks[workerTaskCount++];
                t0.kind = SceneWorkerTaskKind::PrepassPart0;
                t0.cl = allocTaskCl();
                t0.beg = 0u;
                t0.end = prepassMid;
            }
            if (prepassTargetsReadyThisFrame && !allocFailed)
            {
                auto& t1 = workerTasks[workerTaskCount++];
                t1.kind = SceneWorkerTaskKind::PrepassPart1AndHiZ;
                t1.cl = allocTaskCl();
                t1.beg = prepassMid;
                t1.end = totalPrepassDraws;
                t1.flag0 = !splitPrepass;
            }

            const std::size_t nOpaqueTotal = sceneDrawViews.sortedOpaqueCount;
            const std::size_t maxOpaqueChunks =
                (FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists > (workerTaskCount + 2u))
                    ? std::min<std::size_t>(
                          6u,
                          FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists - (workerTaskCount + 2u))
                    : 1u;
            const std::size_t opaqueChunkCount =
                std::clamp<std::size_t>((nOpaqueTotal + 319u) / 320u, 1u, maxOpaqueChunks);
            const std::size_t opaqueDrawsPerChunk =
                (nOpaqueTotal > 0u) ? ((nOpaqueTotal + opaqueChunkCount - 1u) / opaqueChunkCount) : 0u;
            for (std::size_t oc = 0u; oc < opaqueChunkCount && !allocFailed; ++oc)
            {
                const std::size_t cBeg = std::min<std::size_t>(nOpaqueTotal, oc * opaqueDrawsPerChunk);
                const std::size_t cEnd = (oc + 1u == opaqueChunkCount)
                    ? nOpaqueTotal
                    : std::min<std::size_t>(nOpaqueTotal, cBeg + opaqueDrawsPerChunk);
                auto& tOp = workerTasks[workerTaskCount++];
                tOp.kind = SceneWorkerTaskKind::OpaqueChunk;
                tOp.cl = allocTaskCl();
                tOp.beg = cBeg;
                tOp.end = cEnd;
                tOp.flag0 = (oc + 1u == opaqueChunkCount);
            }
        }

        if (!allocFailed)
        {
            auto& tAlpha = workerTasks[workerTaskCount++];
            tAlpha.kind = SceneWorkerTaskKind::WaterAndAlpha;
            tAlpha.cl = allocTaskCl();
        }

        ID3D12GraphicsCommandList* clEpilogue = !allocFailed ? allocTaskCl() : nullptr;
        if (allocFailed || !clEpilogue)
        {
            if (unsubmittedOpenWorkerCountPtr && unsubmittedOpenWorkerListsPtr)
            {
                for (U32 wi = 0u; wi < *unsubmittedOpenWorkerCountPtr; ++wi)
                {
                    if (unsubmittedOpenWorkerListsPtr[wi])
                    {
                        if (sceneProbe.closing) sceneProbe.closing(sceneProbe.context, unsubmittedOpenWorkerListsPtr[wi]);
                        (void)unsubmittedOpenWorkerListsPtr[wi]->Close();
                        unsubmittedOpenWorkerListsPtr[wi] = nullptr;
                    }
                }
                *unsubmittedOpenWorkerCountPtr = 0u;
            }
            useMultiCl = false;
        }
        else
        {
            if (!shadowsToRecord && !projShadowsToRecord && !planarMirrorTargetsReadyThisFrame)
            {
                WorkerSceneRecordStats prolClearStats{};
                recordTimestamp2AndMainTargetClear(cmdList, prolClearStats, false);
                perf.resourceBarrierCalls += prolClearStats.resourceBarrierCalls;
                perf.resourceTransitionsCount += prolClearStats.resourceTransitionsCount;
            }

            if (shadowsToRecord && csmCanUseStaticShadowCache && csmNumCacheMissSlices > 0u)
            {
                sP23CoreDiag.parallelCsmWorkerListsLastBake.store(
                    splitCsmBakeWorkers ? csmNumCacheMissSlices : 1u, std::memory_order_relaxed);
            }

            SceneWorkerTaskDesc* const workerTasksPtr = workerTasks.data();
            const std::size_t workerTasksCap = workerTasks.size();
            std::atomic<U64> workerSlotMask{0u};
            if (csmCpuTrace)
            {
                csmCpuTrace->parallelTasks = true;
                csmCpuTrace->taskCount = workerTaskCount;
                csmCpuTrace->dispatch.beginNs = csmCpuTrace->now();
            }
            FiredodoD3D12MultiCorePool::instance().parallelRecordChunks(
                workerTaskCount, [&](std::size_t taskIdx, U32 workerSlot) noexcept {
                    if (workerSlot < 64u)
                    {
                        workerSlotMask.fetch_or(U64{1u} << workerSlot, std::memory_order_relaxed);
                    }
                    if (taskIdx >= workerTaskCount || taskIdx >= workerTasksCap) return;
                    auto& task = workerTasksPtr[taskIdx];
                    auto* tracedTask = csmCpuTrace ? &csmCpuTrace->tasks[taskIdx] : nullptr;
                    if (tracedTask)
                    {
                        constexpr std::array<const char*, 8> kinds{
                            "staticSlice", "shadowAndClear", "prepassFirst", "prepassHiZ",
                            "opaque", "waterAndAlpha", "indirectPrepassHiZ", "indirectLitSky"};
                        tracedTask->kind = kinds[static_cast<std::size_t>(task.kind)];
                        tracedTask->thread = GetCurrentThreadId();
                        tracedTask->task.beginNs = csmCpuTrace->now();
                    }
                    switch (task.kind)
                    {
                    case SceneWorkerTaskKind::ShadowBakeStaticCascade:
                        recordSingleStaticShadowCascadeBakeOnList(
                            task.cl, task.stats, static_cast<U32>(task.beg), tracedTask);
                        break;
                    case SceneWorkerTaskKind::ShadowAndClear:
                        recordShadowPassAndClear(
                            task.cl, task.stats, true, task.flag0, static_cast<U32>(task.beg), tracedTask);
                        break;
                    case SceneWorkerTaskKind::PrepassPart0:
                        recordPrepassDrawsRange(task.cl, task.stats, task.beg, task.end, true, true);
                        break;
                    case SceneWorkerTaskKind::PrepassPart1AndHiZ:
                        recordPrepassDrawsRange(task.cl, task.stats, task.beg, task.end, task.flag0, true);
                        if (st.directPresentTimestampQueryHeap)
                        {
                            task.cl->EndQuery(
                                st.directPresentTimestampQueryHeap,
                                D3D12_QUERY_TYPE_TIMESTAMP,
                                slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 8u);
                            noteDirectNativeTimestampMask(st, slot, 1u << 8u);
                        }
                        recordHiZOrFallback(task.cl, task.stats);
                        break;
                    case SceneWorkerTaskKind::OpaqueChunk:
                        recordOpaqueChunkOnList(task.cl, task.stats, task.beg, task.end, true, task.flag0);
                        break;
                    case SceneWorkerTaskKind::WaterAndAlpha:
                        recordWaterAndAlphaOnList(task.cl, task.stats, true);
                        break;
                    case SceneWorkerTaskKind::IndirectPrepassAndHiZ:
                        recordIndirectPrepassAndHiZ(task.cl, task.stats);
                        break;
                    case SceneWorkerTaskKind::IndirectLitAndSky:
                        recordIndirectLitAndSky(task.cl, task.stats, true);
                        break;
                    }
                    if (tracedTask) tracedTask->task.endNs = csmCpuTrace->now();
                }, cpuProbe);
            if (csmCpuTrace) csmCpuTrace->dispatch.endNs = csmCpuTrace->now();

            WorldSlotBitset mergedUpgrades{};
            WorldSlotBitset mergedNormals{};
            WorldSlotBitset mergedOthers{};
            if (bindlessActiveThisFrame)
            {
                mergeWorkerSceneStats(bindlessPrepStats, mergedUpgrades, mergedNormals, mergedOthers);
            }
            for (std::size_t ti = 0u; ti < workerTaskCount; ++ti)
            {
                submitSceneLists[submitSceneListCount++] = workerTasks[ti].cl;
                mergeWorkerSceneStats(workerTasks[ti].stats, mergedUpgrades, mergedNormals, mergedOthers);
            }
            flushMergedWorldSlotUsage(mergedUpgrades, mergedNormals, mergedOthers);
            {
                U64 usedMask = workerSlotMask.load(std::memory_order_relaxed);
                U32 usedCount = 0u;
                while (usedMask != 0u)
                {
                    usedMask &= (usedMask - 1ull);
                    ++usedCount;
                }
                parallelSceneWorkersUsedThisFrame = std::max<U32>(1u, usedCount);
            }

            WorkerSceneRecordStats epilogueInitStats{};
            initSceneGraphicsCmdListState(clEpilogue, epilogueInitStats, true, lastPbrEmissiveRgb);
            perf.rootDescTableCalls += epilogueInitStats.rootDescTableCalls;
            submitSceneLists[submitSceneListCount++] = clEpilogue;
            epilogueCmdList = clEpilogue;
        }
    }

    if (!useMultiCl)
    {
        NativeSceneCpuPhaseScope serialRecordCpu(cpuProbe, CpuPhase::SerialSceneRecord);
        WorkerSceneRecordStats seqStats{};
        auto* tracedTask = csmCpuTrace ? &csmCpuTrace->tasks[0] : nullptr;
        if (tracedTask)
        {
            csmCpuTrace->taskCount = 1u;
            tracedTask->kind = "serialScene";
            tracedTask->thread = csmCpuTrace->caller;
            csmCpuTrace->dispatch.beginNs = tracedTask->task.beginNs = csmCpuTrace->now();
        }
        recordShadowPassAndClear(cmdList, seqStats, false, false, 0u, tracedTask);
        if (indirectActiveThisFrame)
        {
            recordIndirectPrepassAndHiZ(cmdList, seqStats);
        }
        else if (prepassTargetsReadyThisFrame)
        {
            recordPrepassDrawsRange(cmdList, seqStats, 0u, totalPrepassDraws, true, false);
            if (st.directPresentTimestampQueryHeap)
            {
                cmdList->EndQuery(
                    st.directPresentTimestampQueryHeap,
                    D3D12_QUERY_TYPE_TIMESTAMP,
                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 8u);
                noteDirectNativeTimestampMask(st, slot, 1u << 8u);
            }
            recordHiZOrFallback(cmdList, seqStats);
            initSceneGraphicsCmdListState(cmdList, seqStats, true, lastPbrEmissiveRgb);
        }
        if (zeroGlStartupOrDisconnected)
        {
            if (st.directPresentTimestampQueryHeap)
            {
                const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 11u);
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 12u);
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 3u);
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 4u);
                noteDirectNativeTimestampMask(
                    st,
                    slot,
                    (1u << 11u) | (1u << 12u) | (1u << 3u) | (1u << 4u));
            }
        }
        else if (!sceneBuffersReady && mainImpostorBillboardCount == 0u)
        {
            if (bindlessActiveThisFrame && ng.bindlessSkyPso && ng.bindlessPassCbUpload[slot])
            {
                cmdList->SetGraphicsRootSignature(ng.bindlessSceneRootSig);
                const U32 pushInit[4] = {
                    0u, srvFrameDescriptorBase, makeBindlessPassModeFlags(0u), activeSamplerBankBase};
                cmdList->SetGraphicsRoot32BitConstants(0u, 4u, pushInit, 0u);
                if (st.directPresentFrameCbvUpload[slot])
                {
                    cmdList->SetGraphicsRootConstantBufferView(
                        1u, st.directPresentFrameCbvUpload[slot]->GetGPUVirtualAddress());
                }
                const D3D12_GPU_VIRTUAL_ADDRESS passCbVa =
                    ng.bindlessPassCbUpload[slot]->GetGPUVirtualAddress();
                cmdList->SetGraphicsRootShaderResourceView(3u, passCbVa);
                cmdList->SetGraphicsRootShaderResourceView(4u, passCbVa);
                cmdList->OMSetRenderTargets(1u, zeroGlStartupOrDisconnected ? &rtv : &worldRtv, FALSE, &dsv);
                cmdList->RSSetViewports(1u, &vpDesc);
                cmdList->RSSetScissorRects(1u, &fullScissor);
                emitBindlessSkyPassOnList(cmdList, seqStats);
                initSceneGraphicsCmdListState(cmdList, seqStats, true, lastPbrEmissiveRgb);
            }
            else
            {
                cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                cmdList->SetGraphicsRoot32BitConstants(0u, 8u, frameSunAndCamConsts, 32u);
                emitSkyProceduralPassOnList(cmdList, seqStats);
            }
            if (st.directPresentTimestampQueryHeap)
            {
                const U32 tsBase = slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 11u);
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 12u);
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 3u);
                cmdList->EndQuery(st.directPresentTimestampQueryHeap, D3D12_QUERY_TYPE_TIMESTAMP, tsBase + 4u);
                noteDirectNativeTimestampMask(
                    st,
                    slot,
                    (1u << 11u) | (1u << 12u) | (1u << 3u) | (1u << 4u));
            }
        }
        else if (indirectActiveThisFrame)
        {
            recordIndirectLitAndSky(cmdList, seqStats, false);
            recordWaterAndAlphaOnList(cmdList, seqStats, false);
        }
        else
        {
            recordOpaqueChunkOnList(cmdList, seqStats, 0u, sceneDrawViews.sortedOpaqueCount, false, true);
            recordWaterAndAlphaOnList(cmdList, seqStats, false);
        }
        if (tracedTask) csmCpuTrace->dispatch.endNs = tracedTask->task.endNs = csmCpuTrace->now();
        WorldSlotBitset mergedUpgrades{};
        WorldSlotBitset mergedNormals{};
        WorldSlotBitset mergedOthers{};
        if (bindlessActiveThisFrame)
        {
            mergeWorkerSceneStats(bindlessPrepStats, mergedUpgrades, mergedNormals, mergedOthers);
        }
        mergeWorkerSceneStats(seqStats, mergedUpgrades, mergedNormals, mergedOthers);
        flushMergedWorldSlotUsage(mergedUpgrades, mergedNormals, mergedOthers);
        epilogueCmdList = cmdList;
    }
    sceneRecordCpu.finish();
    }

    bool DirectNativePresentRecorder::recordMultiClAndSerialScenePhase1A()
    {
        phase1ASubmittedLists = {};
        phase1ASubmittedListCount = 0u;
        phase1ANextWorkerPoolSlot = 0u;
        phase1AUsedMultiCl = false;

        useMultiCl = multiCommandListEnabled() && !zeroGlStartupOrDisconnected &&
            (sceneBuffersReady || mainImpostorBillboardCount > 0u);
        if (useMultiCl)
        {
            enum class Phase1ATaskKind : U8
            {
                ShadowBakeStaticCascade = 0u,
                ShadowAndClear = 1u,
                PrepassPart0 = 2u,
                PrepassPart1AndHiZ = 3u,
                IndirectPrepassAndHiZ = 4u
            };
            struct Phase1ATaskDesc
            {
                Phase1ATaskKind kind = Phase1ATaskKind::ShadowAndClear;
                ID3D12GraphicsCommandList* cl = nullptr;
                std::size_t beg = 0u;
                std::size_t end = 0u;
                bool flag0 = false;
                WorkerSceneRecordStats stats{};
            };
            std::array<Phase1ATaskDesc, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists> tasks{};
            std::size_t taskCount = 0u;
            U32 nextWorkerPoolSlot = 0u;
            bool allocFailed = false;
            auto allocTaskCl = [&]() noexcept -> ID3D12GraphicsCommandList* {
                ID3D12GraphicsCommandList* wCl = acquireWorkerSceneCmdList(nextWorkerPoolSlot++);
                if (!wCl) allocFailed = true;
                return wCl;
            };

            const bool splitCsmBakeWorkers =
                shadowsToRecord && csmCanUseStaticShadowCache && csmNumCacheMissSlices >= 2u;
            if (splitCsmBakeWorkers)
            {
                for (U32 mi = 0u; mi + 1u < csmNumCacheMissSlices && !allocFailed; ++mi)
                {
                    auto& tBake = tasks[taskCount++];
                    tBake.kind = Phase1ATaskKind::ShadowBakeStaticCascade;
                    tBake.cl = allocTaskCl();
                    tBake.beg = csmMissCascades[mi];
                }
                if (!allocFailed)
                {
                    auto& t = tasks[taskCount++];
                    t.kind = Phase1ATaskKind::ShadowAndClear;
                    t.cl = allocTaskCl();
                    t.beg = csmMissCascades[csmNumCacheMissSlices - 1u];
                    t.flag0 = true;
                }
            }
            else if (shadowsToRecord || projShadowsToRecord || planarMirrorTargetsReadyThisFrame)
            {
                auto& t = tasks[taskCount++];
                t.kind = Phase1ATaskKind::ShadowAndClear;
                t.cl = allocTaskCl();
                t.beg = 0u;
                t.flag0 = false;
            }

            if (indirectActiveThisFrame)
            {
                if (!allocFailed)
                {
                    auto& tIndPre = tasks[taskCount++];
                    tIndPre.kind = Phase1ATaskKind::IndirectPrepassAndHiZ;
                    tIndPre.cl = allocTaskCl();
                }
            }
            else
            {
                const bool splitPrepass = prepassTargetsReadyThisFrame && prepassRanDraws && totalPrepassDraws >= 256u;
                const std::size_t prepassMid = splitPrepass ? (totalPrepassDraws / 2u) : 0u;
                if (splitPrepass && !allocFailed)
                {
                    auto& t0 = tasks[taskCount++];
                    t0.kind = Phase1ATaskKind::PrepassPart0;
                    t0.cl = allocTaskCl();
                    t0.beg = 0u;
                    t0.end = prepassMid;
                }
                if (prepassTargetsReadyThisFrame && !allocFailed)
                {
                    auto& t1 = tasks[taskCount++];
                    t1.kind = Phase1ATaskKind::PrepassPart1AndHiZ;
                    t1.cl = allocTaskCl();
                    t1.beg = prepassMid;
                    t1.end = totalPrepassDraws;
                    t1.flag0 = !splitPrepass;
                }
            }

            if (allocFailed)
            {
                if (unsubmittedOpenWorkerCountPtr && unsubmittedOpenWorkerListsPtr)
                {
                    for (U32 wi = 0u; wi < *unsubmittedOpenWorkerCountPtr; ++wi)
                    {
                        if (unsubmittedOpenWorkerListsPtr[wi])
                        {
                            if (sceneProbe.closing) sceneProbe.closing(sceneProbe.context, unsubmittedOpenWorkerListsPtr[wi]);
                            (void)unsubmittedOpenWorkerListsPtr[wi]->Close();
                            unsubmittedOpenWorkerListsPtr[wi] = nullptr;
                        }
                    }
                    *unsubmittedOpenWorkerCountPtr = 0u;
                }
                useMultiCl = false;
            }
            else
            {
                if (!shadowsToRecord && !projShadowsToRecord && !planarMirrorTargetsReadyThisFrame)
                {
                    WorkerSceneRecordStats prolClearStats{};
                    recordTimestamp2AndMainTargetClear(cmdList, prolClearStats, false);
                    perf.resourceBarrierCalls += prolClearStats.resourceBarrierCalls;
                    perf.resourceTransitionsCount += prolClearStats.resourceTransitionsCount;
                }
                if (shadowsToRecord && csmCanUseStaticShadowCache && csmNumCacheMissSlices > 0u)
                {
                    sP23CoreDiag.parallelCsmWorkerListsLastBake.store(
                        splitCsmBakeWorkers ? csmNumCacheMissSlices : 1u, std::memory_order_relaxed);
                }

                Phase1ATaskDesc* const tasksPtr = tasks.data();
                const std::size_t tasksCap = tasks.size();
                std::atomic<U64> workerSlotMask{0u};
                FiredodoD3D12MultiCorePool::instance().parallelRecordChunks(
                    taskCount, [&](std::size_t taskIdx, U32 workerSlot) noexcept {
                        if (workerSlot < 64u)
                        {
                            workerSlotMask.fetch_or(U64{1u} << workerSlot, std::memory_order_relaxed);
                        }
                        if (taskIdx >= taskCount || taskIdx >= tasksCap) return;
                        auto& task = tasksPtr[taskIdx];
                        switch (task.kind)
                        {
                        case Phase1ATaskKind::ShadowBakeStaticCascade:
                            recordSingleStaticShadowCascadeBakeOnList(
                                task.cl, task.stats, static_cast<U32>(task.beg), nullptr);
                            break;
                        case Phase1ATaskKind::ShadowAndClear:
                            recordShadowPassAndClear(
                                task.cl, task.stats, true, task.flag0, static_cast<U32>(task.beg), nullptr);
                            break;
                        case Phase1ATaskKind::PrepassPart0:
                            recordPrepassDrawsRange(task.cl, task.stats, task.beg, task.end, true, true);
                            break;
                        case Phase1ATaskKind::PrepassPart1AndHiZ:
                            recordPrepassDrawsRange(task.cl, task.stats, task.beg, task.end, task.flag0, true);
                            if (st.directPresentTimestampQueryHeap)
                            {
                                task.cl->EndQuery(
                                    st.directPresentTimestampQueryHeap,
                                    D3D12_QUERY_TYPE_TIMESTAMP,
                                    slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 8u);
                                noteDirectNativeTimestampMask(st, slot, 1u << 8u);
                            }
                            recordHiZOrFallback(task.cl, task.stats);
                            break;
                        case Phase1ATaskKind::IndirectPrepassAndHiZ:
                            recordIndirectPrepassAndHiZ(task.cl, task.stats);
                            break;
                        }
                    }, cpuProbe);

                WorldSlotBitset mergedUpgrades{};
                WorldSlotBitset mergedNormals{};
                WorldSlotBitset mergedOthers{};
                if (bindlessActiveThisFrame)
                {
                    mergeWorkerSceneStats(bindlessPrepStats, mergedUpgrades, mergedNormals, mergedOthers);
                }
                for (std::size_t ti = 0u; ti < taskCount; ++ti)
                {
                    submitSceneLists[submitSceneListCount++] = tasks[ti].cl;
                    mergeWorkerSceneStats(tasks[ti].stats, mergedUpgrades, mergedNormals, mergedOthers);
                }
                flushMergedWorldSlotUsage(mergedUpgrades, mergedNormals, mergedOthers);
                U64 usedMask = workerSlotMask.load(std::memory_order_relaxed);
                U32 usedCount = 0u;
                while (usedMask != 0u) { usedMask &= (usedMask - 1ull); ++usedCount; }
                parallelSceneWorkersUsedThisFrame = std::max<U32>(1u, usedCount);
                phase1ANextWorkerPoolSlot = nextWorkerPoolSlot;
                phase1AUsedMultiCl = true;
            }
        }

        if (!useMultiCl)
        {
            WorkerSceneRecordStats seqStats{};
            recordShadowPassAndClear(cmdList, seqStats, false, false, 0u, nullptr);
            if (indirectActiveThisFrame)
            {
                recordIndirectPrepassAndHiZ(cmdList, seqStats);
            }
            else if (prepassTargetsReadyThisFrame)
            {
                recordPrepassDrawsRange(cmdList, seqStats, 0u, totalPrepassDraws, true, false);
                if (st.directPresentTimestampQueryHeap)
                {
                    cmdList->EndQuery(
                        st.directPresentTimestampQueryHeap,
                        D3D12_QUERY_TYPE_TIMESTAMP,
                        slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame + 8u);
                    noteDirectNativeTimestampMask(st, slot, 1u << 8u);
                }
                recordHiZOrFallback(cmdList, seqStats);
            }
            WorldSlotBitset mergedUpgrades{};
            WorldSlotBitset mergedNormals{};
            WorldSlotBitset mergedOthers{};
            if (bindlessActiveThisFrame)
            {
                mergeWorkerSceneStats(bindlessPrepStats, mergedUpgrades, mergedNormals, mergedOthers);
            }
            mergeWorkerSceneStats(seqStats, mergedUpgrades, mergedNormals, mergedOthers);
            flushMergedWorldSlotUsage(mergedUpgrades, mergedNormals, mergedOthers);
            phase1ANextWorkerPoolSlot = 0u;
            phase1AUsedMultiCl = false;
        }
        return true;
    }

    bool DirectNativePresentRecorder::recordMultiClAndSerialScenePhase1B()
    {
        auto& ng = nextGenState();
        if (!ng.dxrPreLitPhase1BCmdAlloc[slot] &&
            FAILED(st.directPresentDevice->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT,
                __uuidof(ID3D12CommandAllocator),
                reinterpret_cast<void**>(&ng.dxrPreLitPhase1BCmdAlloc[slot]))))
        {
            return false;
        }
        if (FAILED(ng.dxrPreLitPhase1BCmdAlloc[slot]->Reset()))
        {
            return false;
        }
        if (!ng.dxrPreLitPhase1BCmdList)
        {
            if (FAILED(st.directPresentDevice->CreateCommandList(
                    0u,
                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                    ng.dxrPreLitPhase1BCmdAlloc[slot],
                    nullptr,
                    __uuidof(ID3D12GraphicsCommandList),
                    reinterpret_cast<void**>(&ng.dxrPreLitPhase1BCmdList))) ||
                !ng.dxrPreLitPhase1BCmdList)
            {
                return false;
            }
        }
        else if (FAILED(ng.dxrPreLitPhase1BCmdList->Reset(ng.dxrPreLitPhase1BCmdAlloc[slot], nullptr)))
        {
            return false;
        }

        ID3D12GraphicsCommandList* const headCl = ng.dxrPreLitPhase1BCmdList;
        if (sceneProbe.opened)
        {
            sceneProbe.opened(sceneProbe.context, headCl);
        }
        sDirectNativeCmdListOpen = true;
        bindUnifiedDescriptorHeaps(headCl, st.directPresentSrvHeap, ng.bindlessSamplerHeap, &perf);

        WorkerSceneRecordStats headStats{};
        const auto& pktSettings = *pktSettingsPtr;
        const DirectNativeScreenShadowContext ssCtx{
            st, ng, slot, renderW, renderH, pktFrameIndex, activeShadowDim,
            screenShadowPassReadyThisFrame, reverseMainDepthPrepass, rtxReplaceShadowsActive,
            pktSettings.renderRtxReplaceShadows, screenShadowPrevDxrTexThisFrame,
            screenShadowCurLinDepthTexThisFrame, screenShadowPrevLinDepthValidThisFrame,
            screenShadowIsCurrentFrameDxrThisFrame};
        recordDirectNativeScreenShadowMaskLocked(ssCtx, headCl, headStats);

        submitSceneLists = {};
        submitSceneListCount = 0u;
        submitSceneLists[submitSceneListCount++] = headCl;

        const bool canParallelPhase1B =
            phase1AUsedMultiCl &&
            (phase1ANextWorkerPoolSlot + 3u <= FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists);
        bool usedParallelPhase1B = false;
        if (canParallelPhase1B)
        {
            enum class Phase1BTaskKind : U8
            {
                OpaqueChunk = 0u,
                WaterAndAlpha = 1u,
                IndirectLitAndSky = 2u
            };
            struct Phase1BTaskDesc
            {
                Phase1BTaskKind kind = Phase1BTaskKind::OpaqueChunk;
                ID3D12GraphicsCommandList* cl = nullptr;
                std::size_t beg = 0u;
                std::size_t end = 0u;
                bool flag0 = false;
                WorkerSceneRecordStats stats{};
            };
            std::array<Phase1BTaskDesc, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists> tasks{};
            std::size_t taskCount = 0u;
            U32 nextWorkerPoolSlot = phase1ANextWorkerPoolSlot;
            bool allocFailed = false;
            auto allocTaskCl = [&]() noexcept -> ID3D12GraphicsCommandList* {
                ID3D12GraphicsCommandList* wCl = acquireWorkerSceneCmdList(nextWorkerPoolSlot++);
                if (!wCl) allocFailed = true;
                return wCl;
            };

            if (indirectActiveThisFrame)
            {
                if (!allocFailed)
                {
                    auto& tIndLit = tasks[taskCount++];
                    tIndLit.kind = Phase1BTaskKind::IndirectLitAndSky;
                    tIndLit.cl = allocTaskCl();
                }
            }
            else
            {
                const std::size_t nOpaqueTotal = sceneDrawViews.sortedOpaqueCount;
                const U32 remainingSlots = (FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists > (nextWorkerPoolSlot + 2u))
                    ? (FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists - (nextWorkerPoolSlot + 2u))
                    : 1u;
                const std::size_t maxOpaqueChunks = std::min<std::size_t>(6u, std::max<U32>(1u, remainingSlots));
                const std::size_t opaqueChunkCount =
                    std::clamp<std::size_t>((nOpaqueTotal + 319u) / 320u, 1u, maxOpaqueChunks);
                const std::size_t opaqueDrawsPerChunk =
                    (nOpaqueTotal > 0u) ? ((nOpaqueTotal + opaqueChunkCount - 1u) / opaqueChunkCount) : 0u;
                for (std::size_t oc = 0u; oc < opaqueChunkCount && !allocFailed; ++oc)
                {
                    const std::size_t cBeg = std::min<std::size_t>(nOpaqueTotal, oc * opaqueDrawsPerChunk);
                    const std::size_t cEnd = (oc + 1u == opaqueChunkCount)
                        ? nOpaqueTotal
                        : std::min<std::size_t>(nOpaqueTotal, cBeg + opaqueDrawsPerChunk);
                    auto& tOp = tasks[taskCount++];
                    tOp.kind = Phase1BTaskKind::OpaqueChunk;
                    tOp.cl = allocTaskCl();
                    tOp.beg = cBeg;
                    tOp.end = cEnd;
                    tOp.flag0 = (oc + 1u == opaqueChunkCount);
                }
            }
            if (!allocFailed)
            {
                auto& tAlpha = tasks[taskCount++];
                tAlpha.kind = Phase1BTaskKind::WaterAndAlpha;
                tAlpha.cl = allocTaskCl();
            }
            ID3D12GraphicsCommandList* clEpilogue = !allocFailed ? allocTaskCl() : nullptr;
            if (allocFailed || !clEpilogue)
            {
                if (unsubmittedOpenWorkerCountPtr && unsubmittedOpenWorkerListsPtr)
                {
                    for (U32 wi = 0u; wi < *unsubmittedOpenWorkerCountPtr; ++wi)
                    {
                        if (unsubmittedOpenWorkerListsPtr[wi])
                        {
                            if (sceneProbe.closing) sceneProbe.closing(sceneProbe.context, unsubmittedOpenWorkerListsPtr[wi]);
                            (void)unsubmittedOpenWorkerListsPtr[wi]->Close();
                            unsubmittedOpenWorkerListsPtr[wi] = nullptr;
                        }
                    }
                    *unsubmittedOpenWorkerCountPtr = 0u;
                }
            }
            else
            {
                Phase1BTaskDesc* const tasksPtr = tasks.data();
                const std::size_t tasksCap = tasks.size();
                FiredodoD3D12MultiCorePool::instance().parallelRecordChunks(
                    taskCount, [&](std::size_t taskIdx, U32 /*workerSlot*/) noexcept {
                        if (taskIdx >= taskCount || taskIdx >= tasksCap) return;
                        auto& task = tasksPtr[taskIdx];
                        switch (task.kind)
                        {
                        case Phase1BTaskKind::OpaqueChunk:
                            recordOpaqueChunkOnList(task.cl, task.stats, task.beg, task.end, true, task.flag0);
                            break;
                        case Phase1BTaskKind::WaterAndAlpha:
                            recordWaterAndAlphaOnList(task.cl, task.stats, true);
                            break;
                        case Phase1BTaskKind::IndirectLitAndSky:
                            recordIndirectLitAndSky(task.cl, task.stats, true);
                            break;
                        }
                    }, cpuProbe);

                WorldSlotBitset mergedUpgrades{};
                WorldSlotBitset mergedNormals{};
                WorldSlotBitset mergedOthers{};
                mergeWorkerSceneStats(headStats, mergedUpgrades, mergedNormals, mergedOthers);
                for (std::size_t ti = 0u; ti < taskCount; ++ti)
                {
                    submitSceneLists[submitSceneListCount++] = tasks[ti].cl;
                    mergeWorkerSceneStats(tasks[ti].stats, mergedUpgrades, mergedNormals, mergedOthers);
                }
                flushMergedWorldSlotUsage(mergedUpgrades, mergedNormals, mergedOthers);

                WorkerSceneRecordStats epilogueInitStats{};
                initSceneGraphicsCmdListState(clEpilogue, epilogueInitStats, true, lastPbrEmissiveRgb);
                perf.rootDescTableCalls += epilogueInitStats.rootDescTableCalls;
                submitSceneLists[submitSceneListCount++] = clEpilogue;
                epilogueCmdList = clEpilogue;
                usedParallelPhase1B = true;
            }
        }

        if (!usedParallelPhase1B)
        {
            initSceneGraphicsCmdListState(headCl, headStats, true, lastPbrEmissiveRgb);
            if (indirectActiveThisFrame)
            {
                recordIndirectLitAndSky(headCl, headStats, false);
                recordWaterAndAlphaOnList(headCl, headStats, false);
            }
            else
            {
                recordOpaqueChunkOnList(headCl, headStats, 0u, sceneDrawViews.sortedOpaqueCount, false, true);
                recordWaterAndAlphaOnList(headCl, headStats, false);
            }
            WorldSlotBitset mergedUpgrades{};
            WorldSlotBitset mergedNormals{};
            WorldSlotBitset mergedOthers{};
            mergeWorkerSceneStats(headStats, mergedUpgrades, mergedNormals, mergedOthers);
            flushMergedWorldSlotUsage(mergedUpgrades, mergedNormals, mergedOthers);
            epilogueCmdList = headCl;
        }
        return true;
    }
} // namespace firedodo_d3d12_cutover
