// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_local_probes.cpp
 * @brief Local reflection probe selection, scene capture cache, and multi-probe planner (M4b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_local_probes_internal.h"
#include "firedodo_d3d12_scene_drawinfo_cache_internal.h"
#include "firedodo_d3d12_scene_material_and_trace_internal.h"
#include "firedodo_d3d12_scene_rigged_helpers_internal.h"
#include "firedodo_d3d12_scene_texture_resolver_internal.h"
#include "llagent.h"
#include "lldrawable.h"
#include "llface.h"
#include "llfetchedgltfmaterial.h"
#include "llsurface.h"
#include "llviewercontrol.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llviewertexturelist.h"
#include "llvlcomposition.h"
#include "llvolume.h"
#include "llvovolume.h"
#include "pipeline.h"
#include "firedodo_d3d12_cutover_probe_scene.h"
#include "firedodo_weather_daylight.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

extern bool gSnapshot;
extern bool gCubeSnapshot;
extern bool gHeadlessClient;

namespace firedodo_d3d12_cutover
{
    extern bool firedodoHasCachedProbePublication(U64 probeKey, U64 region) noexcept;
    extern U64 firedodoProbeLightingEpoch() noexcept;
} // namespace firedodo_d3d12_cutover

namespace firedodo_d3d12_scene
{
    namespace
    {
    struct CachedFastProbeEntry
    {
        std::uint64_t probeKey = 0u;
        std::uint64_t regionHandle = 0u;
        std::array<float, 3> capturedOrigin{0.0f, 0.0f, 0.0f};
        float capturedRadius = 0.0f;
        U32 capturedFrame = 0u;
        std::uint64_t capturedStaticArenaGen = 0u;
        S32 capturedNumObjects = -1;
        U32 capturedDeadObjects = 0u;
        std::uint64_t capturedLightingHash = 0u;
        std::shared_ptr<firedodo_native::CutoverProbeScene> scene;
    };

        static thread_local std::vector<CachedFastProbeEntry> sCachedProbeScenes;
        static thread_local std::uint64_t sPrimaryProbeLastKey = 0u;
        static thread_local std::array<float, 3> sPrimaryProbeLastOrigin{0.0f, 0.0f, 0.0f};
        static thread_local U64 sPrimaryProbeLastRegion = 0u;
        static thread_local std::uint64_t sPrimaryProbeLastStaticGen = 0u;
        static thread_local S32 sPrimaryProbeLastNumObjs = -1;
        static thread_local U32 sPrimaryProbeLastDeadObjs = 0u;
        static thread_local std::uint64_t sPrimaryProbeLastLightHash = 0u;
        static thread_local bool sPrimaryProbeWasSparse = false;
    } // namespace

    void firedodoSceneClearCachedProbeScenes() noexcept
    {
        sCachedProbeScenes.clear();
        sPrimaryProbeLastKey = 0u;
        sPrimaryProbeLastOrigin = {0.0f, 0.0f, 0.0f};
        sPrimaryProbeLastRegion = 0u;
        sPrimaryProbeLastStaticGen = 0u;
        sPrimaryProbeLastNumObjs = -1;
        sPrimaryProbeLastDeadObjs = 0u;
        sPrimaryProbeLastLightHash = 0u;
        sPrimaryProbeWasSparse = false;
    }

    void firedodoSceneHarvestLocalProbes(
        const SceneLocalProbesInput& in,
        SceneLocalProbesOutput& out)
    {
        using namespace firedodo_d3d12_cutover;
        auto& st = in.st;
        const auto& camOriginArr = in.camOriginArr;
        const U32 frameNum = in.frameNum;
        const float waterHeight = in.waterHeight;
        const bool planarMirrorActive = in.planarMirrorActive;
        const auto& planarMirrorPlaneWorld = in.planarMirrorPlaneWorld;
        const std::uint64_t sStaticArenaGeneration = in.staticArenaGeneration;
        auto* const sLocalProbeSeedProof = in.localProbeSeedProof;
        const auto& finalGroups = in.finalGroups;
        const auto& sLocalProbes = in.localProbes;
        const auto& sCachedManualProbeObjects = in.cachedManualProbeObjects;
        auto& sCachedStep2bCandidates = in.cachedStep2bCandidates;
        const auto& sFrameTerrainRegions = in.frameTerrainRegions;
        const auto& sCachedSunDirection = in.sunDirection;
        const auto& sCachedProbeLinearSun = in.probeLinearSun;
        const auto& sCachedProbeLinearAmb = in.probeLinearAmb;
        const auto& sCachedProbeLinearSky = in.probeLinearSky;
        const auto& sCachedWaterFogColor = in.waterFogColor;
        const auto* const sFramePunctualLights = in.punctualLights;

        auto resolveStep2bCachedObj = [&](CachedStep2bCandidate& ce) noexcept -> LLViewerObject* {
            return in.cb.resolveStep2bCachedObj(in.cb.ctx, ce);
        };

    LLViewerRegion* probeRegion = gAgent.getRegion();
    const U64 probeRegionHandle = probeRegion ? probeRegion->getHandle() : 0u;
    out.probeRegionHandle = probeRegionHandle;
    std::shared_ptr<firedodo_native::CutoverProbeScene>& probeScene = out.probeScene;
    probeScene.reset();
    const bool wantPrimaryProbeCapture =
        st.localProbeCaptureRequested.exchange(false, std::memory_order_relaxed) && probeRegionHandle != 0u;

    const std::uint64_t curProbeStaticGen = in.staticArenaGeneration;
    const std::uint64_t curGltfMatEpoch = in.gltfMatMutationEpoch;
    const std::uint64_t curProbeStaticVolEpoch = in.staticWorldVolumeOctreeEpoch;
    static thread_local U64 sCachedProbeDigestRegion = 0u;
    static thread_local std::uint64_t sCachedProbeDigestArenaGen = 0u;
    static thread_local std::uint64_t sCachedProbeDigestGltfEpoch = 0u;
    static thread_local std::uint64_t sCachedProbeDigestVolOctreeEpoch = 0u;
    static thread_local U32 sCachedProbeDigestFrame = 0u;
    static thread_local S32 sCachedProbeStaticVolCount = 0;
    static thread_local std::uint64_t sCachedProbeGltfMatDigest = 0u;
    static thread_local bool sHasLastProbeCamOrigin = false;
    static thread_local std::array<float, 3> sLastProbeCamOrigin{};
    static thread_local std::array<float, 3> sLastProbeCamFwd{0.0f, 1.0f, 0.0f};
    static thread_local U32 sProbeCamMotionTailFrames = 0u;
    const LLViewerCamera* pProbeCam = LLViewerCamera::getInstance();
    const LLVector3 pCamAtVec = pProbeCam ? pProbeCam->getAtAxis() : LLVector3(0.0f, 1.0f, 0.0f);
    const std::array<float, 3> curProbeCamFwd{pCamAtVec.mV[0], pCamAtVec.mV[1], pCamAtVec.mV[2]};
    bool probeCamMoving = false;
    if (sHasLastProbeCamOrigin)
    {
        const float pdx = camOriginArr[0] - sLastProbeCamOrigin[0];
        const float pdy = camOriginArr[1] - sLastProbeCamOrigin[1];
        const float pdz = camOriginArr[2] - sLastProbeCamOrigin[2];
        const float pMoveSq = pdx * pdx + pdy * pdy + pdz * pdz;
        const float pFwdDot =
            curProbeCamFwd[0] * sLastProbeCamFwd[0] +
            curProbeCamFwd[1] * sLastProbeCamFwd[1] +
            curProbeCamFwd[2] * sLastProbeCamFwd[2];
        // Round 11: Detect BOTH camera translation AND camera rotation so turning in place near
        // reflection probes does not unleash 350us/950us probe digest/capture scans.
        if (!std::isfinite(pMoveSq) || pMoveSq > 0.0025f ||
            !std::isfinite(pFwdDot) || pFwdDot < 0.9995f)
        {
            sProbeCamMotionTailFrames = 12u;
            probeCamMoving = true;
        }
        else if (sProbeCamMotionTailFrames > 0u)
        {
            --sProbeCamMotionTailFrames;
            probeCamMoving = true;
        }
    }
    sLastProbeCamOrigin = camOriginArr;
    sLastProbeCamFwd = curProbeCamFwd;
    sHasLastProbeCamOrigin = true;

    const bool hasAnyActiveProbeDemand = wantPrimaryProbeCapture || !sLocalProbes.empty();
    const bool probeEpochChangedDue =
        !probeCamMoving &&
        (sCachedProbeDigestVolOctreeEpoch != curProbeStaticVolEpoch) &&
        (frameNum < sCachedProbeDigestFrame || (frameNum - sCachedProbeDigestFrame) >= 180u);
    const bool probeGltfEpochChangedDue =
        !probeCamMoving &&
        (sCachedProbeDigestGltfEpoch != curGltfMatEpoch) &&
        (frameNum < sCachedProbeDigestFrame || (frameNum - sCachedProbeDigestFrame) >= 120u);
    const auto tHarvPostProbeStart = std::chrono::steady_clock::now();
    constexpr auto kHarvPostProbeFrameBudget = std::chrono::microseconds(3000);
    constexpr auto kHarvPostDigestBudget = std::chrono::microseconds(450);
    const bool enforceInteractiveProbeBudget =
        !gSnapshot && !gCubeSnapshot && !gHeadlessClient && (sLocalProbeSeedProof == nullptr);
    auto harvPostProbeBudgetExpired = [&]() noexcept -> bool {
        return enforceInteractiveProbeBudget &&
               (std::chrono::steady_clock::now() - tHarvPostProbeStart) >= kHarvPostProbeFrameBudget;
    };
    const bool hasWarmDigestForRegion =
        (sCachedProbeDigestFrame != 0u) && (sCachedProbeDigestRegion == probeRegionHandle);
    const bool needRefreshProbeStaticDigest =
        probeRegionHandle != 0u &&
        hasAnyActiveProbeDemand &&
        !(enforceInteractiveProbeBudget && probeCamMoving && hasWarmDigestForRegion) &&
        ((wantPrimaryProbeCapture && !probeCamMoving) ||
         !hasWarmDigestForRegion ||
         sCachedProbeDigestArenaGen != curProbeStaticGen ||
         probeGltfEpochChangedDue ||
         probeEpochChangedDue ||
         frameNum < sCachedProbeDigestFrame ||
         (!probeCamMoving && (frameNum - sCachedProbeDigestFrame) >= 600u));
    if (needRefreshProbeStaticDigest)
    {
        static thread_local FiredodoFlatStampSet<const LLViewerObject*, 8192u> sProbeFreshnessVisited;
        sProbeFreshnessVisited.clear();
        S32 staticVolCount = 0;
        std::uint64_t gltfDigestSum = 0u;
        std::uint64_t gltfDigestXor = 0u;
        bool digestScanAbortedByBudget = false;
        U32 digestCheckCounter = 0u;
        auto digestBudgetHit = [&]() noexcept -> bool {
            if (!enforceInteractiveProbeBudget || !hasWarmDigestForRegion) return false;
            if ((++digestCheckCounter & 63u) != 0u) return false;
            if ((std::chrono::steady_clock::now() - tHarvPostProbeStart) >= kHarvPostDigestBudget)
            {
                digestScanAbortedByBudget = true;
                return true;
            }
            return false;
        };
        auto splitMix64 = [](std::uint64_t x) noexcept -> std::uint64_t {
            x += 0x9E3779B97F4A7C15ULL;
            x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ULL;
            x = (x ^ (x >> 27u)) * 0x94D049BB133111EBULL;
            return x ^ (x >> 31u);
        };
        auto accumulateStaticProbeObj = [&](LLViewerObject* rawObj) noexcept {
            if (!rawObj || rawObj->isDead() || rawObj->getPCode() != LL_PCODE_VOLUME) return;
            if (sProbeFreshnessVisited.contains(rawObj)) return;
            sProbeFreshnessVisited.insert(rawObj);
            if (rawObj->isAttachment() || rawObj->isReflectionProbe()) return;
            const LLVOVolume* vov = fastAsVolume(rawObj);
            if (!vov || vov->isRiggedMesh() || vov->flagUsePhysics() || vov->isFlexible() || vov->isAnimatedObject())
            {
                return;
            }
            const LLDrawable* drw = rawObj->mDrawable.get();
            if (!drw || drw->isDead() || drw->isState(LLDrawable::FORCE_INVISIBLE | LLDrawable::RIGGED))
            {
                return;
            }
            ++staticVolCount;
            const std::uint64_t matStamp = computeDrawableGltfMatContentStamp(drw, rawObj);
            const std::uint64_t mixed = splitMix64(
                (static_cast<std::uint64_t>(static_cast<U32>(rawObj->getLocalID())) * 0x9E3779B97F4A7C15ULL) ^ matStamp);
            gltfDigestSum += mixed;
            gltfDigestXor ^= mixed;
        };
        if (probeRegion)
        {
            if (LLSpatialPartition* volPart = probeRegion->getSpatialPartition(LLViewerRegion::PARTITION_VOLUME);
                volPart && volPart->mOctree)
            {
                if (LLSpatialGroup* rootSg = static_cast<LLSpatialGroup*>(volPart->mOctree->getListener(0));
                    rootSg && !rootSg->isDead())
                {
                    static thread_local std::vector<LLSpatialGroup*> sFreshnessOctStack;
                    sFreshnessOctStack.clear();
                    sFreshnessOctStack.push_back(rootSg);
                    while (!sFreshnessOctStack.empty())
                    {
                        if (digestBudgetHit()) break;
                        LLSpatialGroup* sg = sFreshnessOctStack.back();
                        sFreshnessOctStack.pop_back();
                        if (!sg || sg->isDead()) continue;
                        for (auto eIt = sg->getDataBegin(), eEnd = sg->getDataEnd(); eIt != eEnd; ++eIt)
                        {
                            const LLViewerOctreeEntry* oe = eIt->get();
                            LLDrawable* d = oe ? static_cast<LLDrawable*>(oe->getDrawable()) : nullptr;
                            if (!d || d->isDead()) continue;
                            if (LLViewerObject* vo = d->getVObj())
                            {
                                accumulateStaticProbeObj(vo);
                            }
                            if (d->isSpatialBridge())
                            {
                                LLSpatialBridge* sb = static_cast<LLSpatialBridge*>(d);
                                if (sb->mOctree)
                                {
                                    if (LLSpatialGroup* brRoot = static_cast<LLSpatialGroup*>(sb->mOctree->getListener(0)))
                                    {
                                        sFreshnessOctStack.push_back(brRoot);
                                    }
                                }
                            }
                        }
                        if (const auto* octNode = sg->getOctreeNode())
                        {
                            const U32 childCnt = octNode->getChildCount();
                            for (U32 ci = 0u; ci < childCnt; ++ci)
                            {
                                if (const auto* childOct = octNode->getChild(ci))
                                {
                                    if (LLSpatialGroup* childSg = static_cast<LLSpatialGroup*>(childOct->getListener(0)))
                                    {
                                        sFreshnessOctStack.push_back(childSg);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (!digestScanAbortedByBudget)
        {
            for (CachedStep2bCandidate& c : sCachedStep2bCandidates)
            {
                if (digestBudgetHit()) break;
                if (c.pcode == LL_PCODE_VOLUME)
                {
                    accumulateStaticProbeObj(resolveStep2bCachedObj(c));
                }
            }
        }
        if (!digestScanAbortedByBudget && gObjectList.getNumObjects() <= 4096)
        {
            const S32 nAll = gObjectList.getNumObjects();
            for (S32 oi = 0; oi < nAll; ++oi)
            {
                if (digestBudgetHit()) break;
                LLViewerObject* vo = gObjectList.getObject(oi);
                if (vo && vo->getRegion() == probeRegion)
                {
                    accumulateStaticProbeObj(vo);
                }
            }
        }
        if (!digestScanAbortedByBudget)
        {
            sCachedProbeDigestRegion = probeRegionHandle;
            sCachedProbeDigestArenaGen = curProbeStaticGen;
            sCachedProbeDigestGltfEpoch = curGltfMatEpoch;
            sCachedProbeDigestVolOctreeEpoch = curProbeStaticVolEpoch;
            sCachedProbeDigestFrame = (frameNum != 0u) ? frameNum : 1u;
            sCachedProbeStaticVolCount = staticVolCount;
            sCachedProbeGltfMatDigest = gltfDigestSum ^ (gltfDigestXor * 1099511628211ULL);
        }
        else
        {
            // Retry later once frame has headroom; keep prior stable digest in the meantime.
            sCachedProbeDigestFrame = (frameNum != 0u) ? frameNum : 1u;
        }
    }
    const S32 curProbeNumObjects = sCachedProbeStaticVolCount;
    const U32 curProbeDeadObjects = 0u;
    // The light can change here before the renderer has thrown the old pictures away. Who asks in between is given an old
    // one, so the epoch is part of the hash, and everybody asks again when that is done.
    const std::uint64_t curProbeLightingHash = [&]() noexcept -> std::uint64_t {
        auto sanitizeV = [](const std::array<float, 3>& v, const std::array<float, 3>& fb) noexcept -> std::array<float, 3> {
            return (std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2])) ? v : fb;
        };
        const auto sd = sanitizeV(sCachedSunDirection, {0.351123f, 0.451444f, 0.822632f});
        const auto sc = sanitizeV(sCachedProbeLinearSun, {0.32f, 0.34f, 0.40f});
        const auto am = sanitizeV(sCachedProbeLinearAmb, {0.42f, 0.43f, 0.45f});
        const auto sk = sanitizeV(sCachedProbeLinearSky, {0.75f, 0.84f, 1.12f});
        const float vals[12] = {
            sd[0], sd[1], sd[2],
            sc[0], sc[1], sc[2],
            am[0], am[1], am[2],
            sk[0], sk[1], sk[2]};
        std::uint64_t h = 14695981039346656037ULL;
        for (float f : vals)
        {
            const std::int64_t q = static_cast<std::int64_t>(std::llround(static_cast<double>(f) * 32.0));
            h = (h ^ static_cast<std::uint64_t>(q)) * 1099511628211ULL;
        }
        h = (h ^ sCachedProbeGltfMatDigest) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(firedodo_d3d12_cutover::firedodoProbeLightingEpoch())) * 1099511628211ULL;
        // Include coarse arrival milestones for resident world textures and punctual light presence so
        // probes captured right after teleport refresh once the room loads, without thrashing on blinking club lights.
        const U32 residentTexBucket = std::min<U32>(st.residentWorldTexGpuCount >> 6u, 4u);
        h = (h ^ static_cast<std::uint64_t>(residentTexBucket)) * 1099511628211ULL;
        const std::size_t nPunctual = sFramePunctualLights ? sFramePunctualLights->size() : 0u;
        const U32 punctualPresenceBucket = (nPunctual == 0u) ? 0u : ((nPunctual < 4u) ? 1u : ((nPunctual < 16u) ? 2u : 3u));
        h = (h ^ static_cast<std::uint64_t>(punctualPresenceBucket)) * 1099511628211ULL;
        return (h != 0u) ? h : 1ULL;
    }();

    static thread_local std::array<std::uint64_t, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotKeys{};
    static thread_local std::array<U32, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotFrames{};
    static thread_local std::array<bool, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotSparse{};
    static thread_local std::array<std::array<float, 3>, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotOrigins{};
    static thread_local std::array<std::uint64_t, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotStaticGen{};
    static thread_local std::array<S32, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotNumObjs{};
    static thread_local std::array<U32, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotDeadObjs{};
    static thread_local std::array<std::uint64_t, kFiredodoMaxActiveMultiProbes> sMultiProbeSlotLightHash{};
    static thread_local U32 sLastMultiProbeCaptureFrame = 0u;
    static thread_local U64 sMultiProbeSlotRegion = 0u;
    if (sMultiProbeSlotRegion != probeRegionHandle)
    {
        sMultiProbeSlotKeys.fill(0u);
        sMultiProbeSlotFrames.fill(0u);
        sMultiProbeSlotSparse.fill(false);
        sMultiProbeSlotOrigins.fill({0.0f, 0.0f, 0.0f});
        sMultiProbeSlotStaticGen.fill(0u);
        sMultiProbeSlotNumObjs.fill(-1);
        sMultiProbeSlotDeadObjs.fill(0u);
        sMultiProbeSlotLightHash.fill(0u);
        sLastMultiProbeCaptureFrame = 0u;
        sMultiProbeSlotRegion = probeRegionHandle;
    }
    // R83 (C12): Honor RenderReflectionProbeDetail, RenderReflectionProbeLevel, and RenderReflectionProbeCount.
    static LLCachedControl<S32> sProbeDetailSetting(gSavedSettings, "RenderReflectionProbeDetail", 0);
    static LLCachedControl<S32> sProbeLevelSetting(gSavedSettings, "RenderReflectionProbeLevel", 1);
    static LLCachedControl<U32> sProbeCountSetting(gSavedSettings, "RenderReflectionProbeCount", 256u);
    const S32 probeDetail = sProbeDetailSetting();
    const S32 probeLevel = sProbeLevelSetting();
    const U32 probeCountCfg = sProbeCountSetting();
    const bool probesDisabled = (probeDetail < 0);
    const U32 maxMultiProbes = (probesDisabled || probeLevel <= 0 || probeCountCfg == 0u)
        ? 0u
        : std::min<U32>(kFiredodoMaxActiveMultiProbes, probeCountCfg);

    auto& plannedMultiProbes = out.plannedMultiProbes;
    plannedMultiProbes = {};
    U32& plannedMultiCount = out.plannedMultiCount;
    plannedMultiCount = 0u;
    if (maxMultiProbes > 0u)
    {
        std::array<const LocalProbeCandidate*, kFiredodoMaxActiveMultiProbes> topMultiCands{};
        U32 topCnt = 0u;
        for (const auto& lp : sLocalProbes)
        {
            if (lp.probeKey == 0u) continue;
            topMultiCands[topCnt++] = &lp;
            if (topCnt >= maxMultiProbes) break;
        }
        std::array<bool, kFiredodoMaxActiveMultiProbes> slotTaken{};
        std::array<bool, kFiredodoMaxActiveMultiProbes> candAssigned{};
        // Pass 1: keep probes pinned to their existing cubemap slot to avoid unnecessary recaptures
        for (U32 ci = 0u; ci < topCnt; ++ci)
        {
            for (U32 si = 0u; si < maxMultiProbes; ++si)
            {
                if (!slotTaken[si] && sMultiProbeSlotKeys[si] == topMultiCands[ci]->probeKey)
                {
                    slotTaken[si] = true;
                    candAssigned[ci] = true;
                    auto& dst = plannedMultiProbes[si];
                    dst.valid = true;
                    dst.probeKey = topMultiCands[ci]->probeKey;
                    dst.originWorld = topMultiCands[ci]->worldOrigin;
                    dst.posAndRadius = topMultiCands[ci]->posAndRadius;
                    dst.extentsAndAmbiance = topMultiCands[ci]->extentsAndAmbiance;
                    dst.invQuat = topMultiCands[ci]->invQuat;
                    dst.radius = topMultiCands[ci]->posAndRadius[3];
                    dst.nearClip = topMultiCands[ci]->nearClip;
                    dst.farClip = topMultiCands[ci]->farClip;
                    dst.ambiance = topMultiCands[ci]->ambianceRaw;
                    plannedMultiCount = std::max<U32>(plannedMultiCount, si + 1u);
                    break;
                }
            }
        }
        // Pass 2: assign new probes to free slots
        for (U32 ci = 0u; ci < topCnt; ++ci)
        {
            if (candAssigned[ci]) continue;
            for (U32 si = 0u; si < maxMultiProbes; ++si)
            {
                if (!slotTaken[si])
                {
                    slotTaken[si] = true;
                    candAssigned[ci] = true;
                    auto& dst = plannedMultiProbes[si];
                    dst.valid = true;
                    dst.probeKey = topMultiCands[ci]->probeKey;
                    dst.originWorld = topMultiCands[ci]->worldOrigin;
                    dst.posAndRadius = topMultiCands[ci]->posAndRadius;
                    dst.extentsAndAmbiance = topMultiCands[ci]->extentsAndAmbiance;
                    dst.invQuat = topMultiCands[ci]->invQuat;
                    dst.radius = topMultiCands[ci]->posAndRadius[3];
                    dst.nearClip = topMultiCands[ci]->nearClip;
                    dst.farClip = topMultiCands[ci]->farClip;
                    dst.ambiance = topMultiCands[ci]->ambianceRaw;
                    plannedMultiCount = std::max<U32>(plannedMultiCount, si + 1u);
                    break;
                }
            }
        }
    }

    S32 multiSlotToCapture = -1;
    if (!probesDisabled && probeRegionHandle != 0u)
    {
        const bool allowDynamicRecapture = (probeDetail >= 1);
        for (U32 si = 0u; si < plannedMultiCount; ++si)
        {
            const auto& pm = plannedMultiProbes[si];
            if (!pm.valid || pm.probeKey == 0u) continue;
            const bool keyChanged = (sMultiProbeSlotKeys[si] != pm.probeKey);
            const float odx = pm.originWorld[0] - sMultiProbeSlotOrigins[si][0];
            const float ody = pm.originWorld[1] - sMultiProbeSlotOrigins[si][1];
            const float odz = pm.originWorld[2] - sMultiProbeSlotOrigins[si][2];
            const float originMovedSq = odx * odx + ody * ody + odz * odz;
            const bool worldOrOriginChanged =
                (originMovedSq > (0.25f * 0.25f)) ||
                (sMultiProbeSlotStaticGen[si] != curProbeStaticGen) ||
                (std::abs(sMultiProbeSlotNumObjs[si] - curProbeNumObjects) > 32) ||
                (sMultiProbeSlotDeadObjs[si] != curProbeDeadObjects) ||
                (sMultiProbeSlotLightHash[si] != curProbeLightingHash);
            U64 ttlFrames = sMultiProbeSlotSparse[si] ? 600u : 1800u;
            if (probeDetail >= 2)
            {
                ttlFrames = sMultiProbeSlotSparse[si] ? 120u : 240u;
            }
            const bool cooldownElapsed =
                (frameNum < sLastMultiProbeCaptureFrame) ||
                ((probeDetail >= 2)
                    ? ((frameNum - sLastMultiProbeCaptureFrame) >= 30u)
                    : ((frameNum - sLastMultiProbeCaptureFrame) >= 120u));
            const bool lightingOrSparseChanged =
                sMultiProbeSlotSparse[si] ||
                (sMultiProbeSlotLightHash[si] != curProbeLightingHash);
            const bool ttlExpired =
                (sMultiProbeSlotFrames[si] == 0u) ||
                ((allowDynamicRecapture || lightingOrSparseChanged) &&
                 (sMultiProbeSlotSparse[si] || worldOrOriginChanged) &&
                 cooldownElapsed &&
                 ((frameNum - sMultiProbeSlotFrames[si]) >= (lightingOrSparseChanged ? 180u : ttlFrames) || wantPrimaryProbeCapture));
            if (keyChanged || ttlExpired)
            {
                multiSlotToCapture = static_cast<S32>(si);
                break;
            }
        }
    }

    if (!probesDisabled && (wantPrimaryProbeCapture || multiSlotToCapture >= 0) && probeRegionHandle != 0u)
    {
        auto unusedLegacyProbeCollector = &firedodo_native::collectCutoverProbeScene;
        (void)unusedLegacyProbeCollector;
        try
        {
            auto resolvePrimaryProbeAnchor = [&](
                std::uint64_t& outKey,
                std::array<float, 3>& outOrigin,
                float& outRadius,
                float& outNear,
                float& outFar) noexcept -> bool {
                outKey = 0u;
                const LLVector3 anchorPosition(camOriginArr.data());
                if (!probeRegion || !anchorPosition.isFinite()) return false;
                if (anchorPosition.lengthSquared() > 1048576.0f * 1048576.0f) return false;
                constexpr std::uint64_t kAutoProbeKeyBit = std::uint64_t{1} << 63;
                static LLCachedControl<bool> sRenderMirrors(gSavedSettings, "RenderMirrors", false);
                static LLCachedControl<bool> sRenderPlanarMirrors(gSavedSettings, "RenderPlanarMirrors", true);
                float nearestManualDist = std::numeric_limits<float>::infinity();
                for (const CachedManualProbeEntry& mp : sCachedManualProbeObjects)
                {
                    LLViewerObject* mpObj = gObjectList.findObject(mp.objectId);
                    const LLVOVolume* pVol = (mpObj && !mpObj->isDead()) ? fastAsVolume(mpObj) : nullptr;
                    if (!pVol || pVol->isDead() || pVol->getRegion() != probeRegion ||
                        pVol->isAttachment() || !pVol->isReflectionProbe())
                    {
                        continue;
                    }
                    const bool hasLiveDr = pVol->mDrawable.notNull() && !pVol->mDrawable->isDead();
                    const LLVector3 position = hasLiveDr ? pVol->getRenderPosition() : pVol->getPositionAgent();
                    const LLVector3 pScale = pVol->getScale();
                    const bool liveIsBox = pVol->getReflectionProbeIsBox();
                    const bool liveIsMirror = pVol->getReflectionProbeIsMirror();
                    if (liveIsMirror &&
                        liveIsBox &&
                        sRenderMirrors &&
                        sRenderPlanarMirrors &&
                        std::min({pScale.mV[0], pScale.mV[1], pScale.mV[2]}) < 1.0f)
                    {
                        if (!planarMirrorActive)
                        {
                            continue;
                        }
                        const LLQuaternion probeRot = resolveEffectiveProbeRotation(
                            pVol, hasLiveDr ? pVol->getRenderRotation() : pVol->getRotationEdit());
                        LLVector3 zNorm = LLVector3(0.0f, 0.0f, 1.0f) * probeRot;
                        zNorm.normalize();
                        const float nDot = std::fabs(
                            planarMirrorPlaneWorld[0] * zNorm.mV[0] +
                            planarMirrorPlaneWorld[1] * zNorm.mV[1] +
                            planarMirrorPlaneWorld[2] * zNorm.mV[2]);
                        const float halfZ = 0.5f * std::max(0.02f, pScale.mV[2]);
                        const LLVector3 frontPt = position + halfZ * zNorm;
                        const LLVector3 backPt = position - halfZ * zNorm;
                        auto evalPlaneDist = [&](const LLVector3& pt) noexcept -> float {
                            return std::fabs(
                                planarMirrorPlaneWorld[0] * pt.mV[0] +
                                planarMirrorPlaneWorld[1] * pt.mV[1] +
                                planarMirrorPlaneWorld[2] * pt.mV[2] +
                                planarMirrorPlaneWorld[3]);
                        };
                        const float minCopDist = std::min({evalPlaneDist(position), evalPlaneDist(frontPt), evalPlaneDist(backPt)});
                        if (nDot >= 0.99f && minCopDist <= 0.40f)
                        {
                            continue;
                        }
                    }
                    const LLVector3 halfScale = pScale * 0.5f;
                    const float smallestHalfExtent = std::min({halfScale.mV[0], halfScale.mV[1], halfScale.mV[2]});
                    if (!position.isFinite() || !halfScale.isFinite() || smallestHalfExtent <= 0.0f)
                    {
                        continue;
                    }
                    const float distance = (anchorPosition - position).length();
                    if (distance >= nearestManualDist) continue;
                    float radius = halfScale.mV[0];
                    if (liveIsBox)
                    {
                        const LLQuaternion probeRot = resolveEffectiveProbeRotation(
                            pVol, hasLiveDr ? pVol->getRenderRotation() : pVol->getRotationEdit());
                        const LLVector3 localOff = (anchorPosition - position) * ~probeRot;
                        const float hx = std::max(0.25f, halfScale.mV[0]) * 1.08f;
                        const float hy = std::max(0.25f, halfScale.mV[1]) * 1.08f;
                        const float hz = std::max(0.25f, halfScale.mV[2]) * 1.08f;
                        if (std::fabs(localOff.mV[0]) > hx ||
                            std::fabs(localOff.mV[1]) > hy ||
                            std::fabs(localOff.mV[2]) > hz)
                        {
                            continue;
                        }
                        radius = halfScale.magVec();
                    }
                    else
                    {
                        if (!std::isfinite(radius) || distance > radius) continue;
                    }
                    if (!std::isfinite(radius)) continue;
                    const std::uint64_t key = pVol->getID().getDigest64() & ~kAutoProbeKeyBit;
                    const float nearClip = std::max(0.1f, pVol->getReflectionProbeNearClip());
                    const float farClip = std::clamp(2.0f * radius, 64.0f, 256.0f);
                    if (key == 0u || !std::isfinite(nearClip) || nearClip >= farClip) continue;
                    nearestManualDist = distance;
                    outKey = key;
                    outOrigin = {position.mV[0], position.mV[1], position.mV[2]};
                    outRadius = radius;
                    outNear = nearClip;
                    outFar = farClip;
                }
                if (outKey == 0u)
                {
                    static thread_local bool sHasLastAutoProbeGrid = false;
                    static thread_local U64 sLastAutoProbeRegion = 0u;
                    static thread_local S32 sLastAutoProbeGridX = 0;
                    static thread_local S32 sLastAutoProbeGridY = 0;
                    static thread_local S32 sLastAutoProbeGridZ = 0;

                    // Snap automatic local probes to a 4m XY / 3m Z room grid centered at chest/room height
                    // (+1.5m inside each 3m vertical band) so indoor clubs/rooms capture the actual room
                    // interior instead of snapping through walls or above ceilings.
                    S32 gridX = static_cast<S32>(std::round(anchorPosition.mV[0] / 4.0f));
                    S32 gridY = static_cast<S32>(std::round(anchorPosition.mV[1] / 4.0f));
                    S32 gridZ = static_cast<S32>(std::floor(anchorPosition.mV[2] / 3.0f));
                    if (sHasLastAutoProbeGrid && sLastAutoProbeRegion == probeRegionHandle)
                    {
                        if (std::fabs(anchorPosition.mV[0] - static_cast<float>(sLastAutoProbeGridX) * 4.0f) <= 2.75f)
                        {
                            gridX = sLastAutoProbeGridX;
                        }
                        if (std::fabs(anchorPosition.mV[1] - static_cast<float>(sLastAutoProbeGridY) * 4.0f) <= 2.75f)
                        {
                            gridY = sLastAutoProbeGridY;
                        }
                        const float prevBandBaseZ = static_cast<float>(sLastAutoProbeGridZ) * 3.0f;
                        if (anchorPosition.mV[2] <= prevBandBaseZ + 3.50f &&
                            anchorPosition.mV[2] >= prevBandBaseZ - 0.50f)
                        {
                            gridZ = sLastAutoProbeGridZ;
                        }
                    }
                    sHasLastAutoProbeGrid = true;
                    sLastAutoProbeRegion = probeRegionHandle;
                    sLastAutoProbeGridX = gridX;
                    sLastAutoProbeGridY = gridY;
                    sLastAutoProbeGridZ = gridZ;

                    std::uint64_t key = probeRegionHandle;
                    for (const S32 cell : {gridX, gridY, gridZ})
                    {
                        key ^= static_cast<std::uint64_t>(static_cast<U32>(cell)) +
                            0x9e3779b97f4a7c15ULL + (key << 6u) + (key >> 2u);
                    }
                    outKey = key | kAutoProbeKeyBit;
                    outOrigin = {
                        static_cast<float>(gridX) * 4.0f,
                        static_cast<float>(gridY) * 4.0f,
                        static_cast<float>(gridZ) * 3.0f + 1.5f};
                    outRadius = 24.0f;
                    outNear = 0.1f;
                    outFar = 64.0f;
                }
                return outKey != 0u;
            };

            // The resolved source includes the current snapshot tile. Stale tiles retain the old visitor.
            const auto& probeGroups = finalGroups;
            auto collectFastLocalProbeScene = [&camOriginArr, probeRegion, probeRegionHandle, waterHeight, frameNum, curProbeStaticGen, curProbeNumObjects, curProbeDeadObjects, curProbeLightingHash, &resolvePrimaryProbeAnchor, &resolveStep2bCachedObj, &probeGroups, tHarvPostProbeStart, kHarvPostProbeFrameBudget, enforceInteractiveProbeBudget, &harvPostProbeBudgetExpired, &sCachedStep2bCandidates, &sCachedProbeLinearAmb, &sFrameTerrainRegions, &sCachedWaterFogColor, sFramePunctualLights, sLocalProbeSeedProof](
                std::uint64_t overrideKey,
                const std::array<float, 3>& overrideOrigin,
                float overrideRadius,
                float overrideNear,
                float overrideFar) -> std::shared_ptr<firedodo_native::CutoverProbeScene> {
                if (!assert_main_thread()) return {};
                const auto tProbeStart = std::chrono::steady_clock::now();
                const LLVector3 anchorPosition(camOriginArr.data());
                if (!probeRegion || !anchorPosition.isFinite()) return {};
                if (anchorPosition.lengthSquared() > 1048576.0f * 1048576.0f) return {};

                constexpr std::size_t kFastProbeCandidateCap = 512u;
                constexpr std::size_t kFastProbeVertCap = firedodo_native::CutoverProbeScene::maxVertices;
                constexpr std::size_t kFastProbeIdxCap = firedodo_native::CutoverProbeScene::maxIndices;
                constexpr std::size_t kFastProbeDrawCap = firedodo_native::CutoverProbeScene::maxDraws;
                constexpr std::size_t kFastProbePrimVertCap = kFastProbeVertCap - 85u;
                constexpr std::size_t kFastProbePrimIdxCap = kFastProbeIdxCap - 390u;
                constexpr std::size_t kFastProbePrimDrawCap = kFastProbeDrawCap - 2u;
                constexpr float kFastProbeCaptureMaxDist = 64.0f;

                auto scene = std::make_shared<firedodo_native::CutoverProbeScene>();
                if (overrideKey != 0u)
                {
                    scene->probeKey = overrideKey;
                    scene->origin = overrideOrigin;
                    scene->radius = std::max(0.5f, overrideRadius);
                    scene->nearClip = std::max(0.1f, overrideNear);
                    scene->farClip = std::max(scene->nearClip + 1.0f, overrideFar);
                }
                else
                {
                    if (!resolvePrimaryProbeAnchor(
                            scene->probeKey, scene->origin, scene->radius, scene->nearClip, scene->farClip))
                    {
                        return {};
                    }
                }

                // Reuse cached CutoverProbeScene in 0.00 ms ONLY when probe origin (<= 2.0m) AND static world/objects/lighting match.
                if (scene->probeKey != 0u)
                {
                    for (auto& cp : sCachedProbeScenes)
                    {
                        if (cp.probeKey == scene->probeKey &&
                            cp.regionHandle == probeRegionHandle &&
                            cp.scene != nullptr &&
                            !cp.scene->draws.empty())
                        {
                            const float dxP = cp.capturedOrigin[0] - scene->origin[0];
                            const float dyP = cp.capturedOrigin[1] - scene->origin[1];
                            const float dzP = cp.capturedOrigin[2] - scene->origin[2];
                            const float moveSq = dxP * dxP + dyP * dyP + dzP * dzP;
                            const U32 ageFrames = (frameNum >= cp.capturedFrame) ? (frameNum - cp.capturedFrame) : 999999u;
                            const bool sparseCaptureRetry = (cp.scene->draws.size() <= 4u && ageFrames >= 30u);
                            const bool objCountStable =
                                (std::abs(cp.capturedNumObjects - curProbeNumObjects) <= 32) &&
                                (cp.capturedDeadObjects == curProbeDeadObjects);
                            const bool worldUnchanged =
                                (cp.capturedStaticArenaGen == curProbeStaticGen) &&
                                objCountStable &&
                                (cp.capturedLightingHash == curProbeLightingHash);
                            if (!sparseCaptureRetry && worldUnchanged && moveSq <= (2.0f * 2.0f))
                            {
                                return std::make_shared<firedodo_native::CutoverProbeScene>(*cp.scene);
                            }
                            break;
                        }
                    }
                }

                const LLVector3 probeOrigin(scene->origin.data());
                const float maxCaptureDist = std::min(scene->farClip, kFastProbeCaptureMaxDist);
                static thread_local FiredodoFlatStampSet<const LLVOVolume*, 8192u> sProbeVisitedVols;
                sProbeVisitedVols.clear();
                static thread_local std::vector<FastProbeVolCand> sFastProbeCands;
                sFastProbeCands.clear();
                sFastProbeCands.reserve(kFastProbeCandidateCap);
                static thread_local std::unordered_map<std::uint64_t, U32> sProbeClusterCounts;
                sProbeClusterCounts.clear();
                const auto nearerCand = [](const FastProbeVolCand& a, const FastProbeVolCand& b) noexcept {
                    return a.distance < b.distance;
                };

                auto* const seedProof = sLocalProbeSeedProof;
                auto* const seedRow = seedProof && seedProof->count < seedProof->rows.size()
                    ? &seedProof->rows[seedProof->count++] : nullptr;
                if (seedRow)
                {
                    *seedRow = {};
                    seedRow->viewerFrame = frameNum;
                    seedRow->probeKey = scene->probeKey;
                }
                const auto noteWatchedObject = [seedProof, seedRow](const LLViewerObject* object, auto note) noexcept {
                    if (seedRow)
                    {
                        for (std::size_t i = 0; i < seedProof->watched.size(); ++i)
                        {
                            if (seedProof->watched[i] == object) note(seedRow->witnesses[i]);
                        }
                    }
                };
                using ProbeSource = FiredodoLocalProbeAdmissionSource;
                auto source = ProbeSource::VisibleGroups;
                auto tryAdmitProbeObj = [&probeOrigin, maxCaptureDist, &nearerCand, seedRow, &noteWatchedObject, &source](LLViewerObject* rawObj) noexcept {
                    if (!rawObj || rawObj->isDead() || rawObj->getPCode() != LL_PCODE_VOLUME) return;
                    if (seedRow && source == ProbeSource::VisibleGroups)
                    {
                        ++seedRow->seedCallbacks;
                        const U32 id = rawObj->getLocalID();
                        for (U32 shift = 0; shift < 32u; shift += 8u)
                        {
                            seedRow->orderedSeedDigest ^= (id >> shift) & 0xffu;
                            seedRow->orderedSeedDigest *= 1099511628211ull;
                        }
                        noteWatchedObject(rawObj, [](auto& witness) { ++witness.seedVisits; });
                    }
                    const LLVOVolume* object = static_cast<const LLVOVolume*>(rawObj);
                    if (sProbeVisitedVols.contains(object)) return;
                    sProbeVisitedVols.insert(object);
                    if (object->isAttachment() || object->isReflectionProbe() || object->flagUsePhysics() ||
                        object->isRiggedMesh() || object->isFlexible() || object->isAnimatedObject())
                    {
                        return;
                    }
                    const LLDrawable* drawable = object->mDrawable.get();
                    if (!drawable || drawable->isDead() ||
                        drawable->isState(LLDrawable::FORCE_INVISIBLE | LLDrawable::RIGGED))
                    {
                        return;
                    }
                    const LLVolume* volume = object->getVolumeConst();
                    if (!volume || (object->isSculpted() && (!object->isMesh() || !volume->isMeshAssetLoaded())))
                    {
                        return;
                    }
                    const LLVector3 position = object->getRenderPosition();
                    const LLVector3 scale = object->getScale();
                    if (!position.isFinite() || !scale.isFinite() ||
                        std::min({scale.mV[0], scale.mV[1], scale.mV[2]}) <= 0.0f)
                    {
                        return;
                    }
                    const float boundsRadius = std::max(0.5f * scale.length(), drawable->getRadius());
                    const float centerDist = (position - probeOrigin).length();
                    const float surfDist = std::max(0.0f, centerDist - boundsRadius);
                    if (!std::isfinite(boundsRadius) || !std::isfinite(centerDist) || surfDist > maxCaptureDist)
                    {
                        return;
                    }

                    // Prevent hundreds of stacked/overlapping large structural wall panels from tying at distance=0
                    // and crowding interior furniture/props out of the probe candidate cap.
                    const bool isLarge = (boundsRadius >= 3.0f);
                    const float posStep = isLarge ? 2.0f : 0.5f;
                    const float scaleStep = isLarge ? 1.0f : 0.5f;
                    auto hashMixI64 = [](std::uint64_t& h, std::int64_t v) noexcept {
                        std::uint64_t x = static_cast<std::uint64_t>(v) + 0x9e3779b97f4a7c15ULL;
                        x = (x ^ (x >> 30u)) * 0xbf58476d1ce4e5b9ULL;
                        x = (x ^ (x >> 27u)) * 0x94d049bb133111ebULL;
                        h ^= x + (h << 6u) + (h >> 2u);
                    };
                    std::uint64_t clusterKey = isLarge ? 0x517cc1b727220a95ULL : 0x2545f4914f6cdd1dULL;
                    hashMixI64(clusterKey, std::llround(position.mV[0] / posStep));
                    hashMixI64(clusterKey, std::llround(position.mV[1] / posStep));
                    hashMixI64(clusterKey, std::llround(position.mV[2] / posStep));
                    hashMixI64(clusterKey, std::llround(scale.mV[0] / scaleStep));
                    hashMixI64(clusterKey, std::llround(scale.mV[1] / scaleStep));
                    hashMixI64(clusterKey, std::llround(scale.mV[2] / scaleStep));
                    U32& bucketCount = sProbeClusterCounts[clusterKey];
                    const U32 bucketCap = isLarge ? 2u : 4u;
                    if (bucketCount >= bucketCap)
                    {
                        return;
                    }
                    ++bucketCount;

                    const bool enclosesProbe = (centerDist < boundsRadius);
                    const float priorityDist = enclosesProbe ? (centerDist * 0.85f) : centerDist;
                    (void)nearerCand;
                    sFastProbeCands.push_back(FastProbeVolCand{object, position, scale, priorityDist});
                    noteWatchedObject(rawObj, [source](auto& witness) {
                        if (witness.firstAdmission == ProbeSource::Unseen) witness.firstAdmission = source;
                    });
                };

                {
                    ScopedTlsViewerObjCallback scopedProbeAdmit{tryAdmitProbeObj};
                    const bool explicitSeed = firedodoVisitLocalProbeSeedDrawables(
                        probeGroups, &ScopedTlsViewerObjCallback::onDrawable, seedProof && seedProof->forceLegacy);
                    if (seedRow)
                    {
                        seedRow->explicitReads = explicitSeed ? 1u : 0u;
                        seedRow->legacyReads = explicitSeed ? 0u : 1u;
                    }
                }
                source = ProbeSource::Step2b;
                U32 probeStep2bVisits = 0u;
                for (CachedStep2bCandidate& c : sCachedStep2bCandidates)
                {
                    if (((++probeStep2bVisits & 127u) == 0u) && harvPostProbeBudgetExpired())
                    {
                        break;
                    }
                    if (c.pcode == LL_PCODE_VOLUME)
                    {
                        tryAdmitProbeObj(resolveStep2bCachedObj(c));
                    }
                }
                source = ProbeSource::RegionalOctree;
                if (LLSpatialPartition* probeVolPart = probeRegion->getSpatialPartition(LLViewerRegion::PARTITION_VOLUME);
                    probeVolPart && probeVolPart->mOctree)
                {
                    if (LLSpatialGroup* rootSg = static_cast<LLSpatialGroup*>(probeVolPart->mOctree->getListener(0));
                        rootSg && !rootSg->isDead())
                    {
                        static thread_local std::vector<LLSpatialGroup*> sProbeOctreeStack;
                        sProbeOctreeStack.clear();
                        sProbeOctreeStack.push_back(rootSg);
                        const float maxDistSq = maxCaptureDist * maxCaptureDist;
                        U32 probeOctVisits = 0u;
                        while (!sProbeOctreeStack.empty())
                        {
                            if (((++probeOctVisits & 31u) == 0u) && harvPostProbeBudgetExpired())
                            {
                                break;
                            }
                            LLSpatialGroup* sg = sProbeOctreeStack.back();
                            sProbeOctreeStack.pop_back();
                            if (!sg || sg->isDead()) continue;
                            if (const LLVector4a* sgExt = sg->getExtents())
                            {
                                const F32* bMin = sgExt[0].getF32ptr();
                                const F32* bMax = sgExt[1].getF32ptr();
                                if (bMin && bMax &&
                                    std::isfinite(bMin[0]) && std::isfinite(bMin[1]) && std::isfinite(bMin[2]) &&
                                    std::isfinite(bMax[0]) && std::isfinite(bMax[1]) && std::isfinite(bMax[2]) &&
                                    bMin[0] <= bMax[0] && bMin[1] <= bMax[1] && bMin[2] <= bMax[2])
                                {
                                    const float cx = std::clamp(probeOrigin.mV[0], bMin[0], bMax[0]);
                                    const float cy = std::clamp(probeOrigin.mV[1], bMin[1], bMax[1]);
                                    const float cz = std::clamp(probeOrigin.mV[2], bMin[2], bMax[2]);
                                    const float dx = probeOrigin.mV[0] - cx;
                                    const float dy = probeOrigin.mV[1] - cy;
                                    const float dz = probeOrigin.mV[2] - cz;
                                    if ((dx * dx + dy * dy + dz * dz) > maxDistSq)
                                    {
                                        continue;
                                    }
                                }
                            }
                            for (auto eIt = sg->getDataBegin(), eEnd = sg->getDataEnd(); eIt != eEnd; ++eIt)
                            {
                                const LLViewerOctreeEntry* octEntry = eIt->get();
                                LLDrawable* d = octEntry ? static_cast<LLDrawable*>(octEntry->getDrawable()) : nullptr;
                                if (!d || d->isDead()) continue;
                                if (LLViewerObject* vobj = d->getVObj())
                                {
                                    tryAdmitProbeObj(vobj);
                                }
                                if (d->isSpatialBridge())
                                {
                                    LLSpatialBridge* sb = static_cast<LLSpatialBridge*>(d);
                                    if (sb->mOctree)
                                    {
                                        if (LLSpatialGroup* brRoot = static_cast<LLSpatialGroup*>(sb->mOctree->getListener(0)))
                                        {
                                            sProbeOctreeStack.push_back(brRoot);
                                        }
                                    }
                                }
                            }
                            if (const auto* octNode = sg->getOctreeNode())
                            {
                                const U32 childCnt = octNode->getChildCount();
                                for (U32 ci = 0u; ci < childCnt; ++ci)
                                {
                                    if (const auto* childOct = octNode->getChild(ci))
                                    {
                                        if (LLSpatialGroup* childSg = static_cast<LLSpatialGroup*>(childOct->getListener(0)))
                                        {
                                            sProbeOctreeStack.push_back(childSg);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                if (!harvPostProbeBudgetExpired() &&
                    (sFastProbeCands.size() < 4u || ((scene->probeKey >> 63u) == 0u && sCachedStep2bCandidates.empty())) &&
                    gObjectList.getNumObjects() <= 16384)
                {
                    source = ProbeSource::ObjectList;
                    const S32 numObjs = gObjectList.getNumObjects();
                    for (S32 oi = 0; oi < numObjs; ++oi)
                    {
                        if ((oi & 63) == 0 && harvPostProbeBudgetExpired())
                        {
                            break;
                        }
                        tryAdmitProbeObj(gObjectList.getObject(oi));
                    }
                }

                if (sFastProbeCands.size() > kFastProbeCandidateCap)
                {
                    std::nth_element(
                        sFastProbeCands.begin(),
                        sFastProbeCands.begin() + kFastProbeCandidateCap,
                        sFastProbeCands.end(),
                        nearerCand);
                    sFastProbeCands.resize(kFastProbeCandidateCap);
                }
                std::sort(sFastProbeCands.begin(), sFastProbeCands.end(), nearerCand);

                scene->vertices.reserve(std::min<std::size_t>(kFastProbeVertCap, 16384u));
                scene->indices.reserve(std::min<std::size_t>(kFastProbeIdxCap, 49152u));
                scene->draws.reserve(kFastProbeDrawCap);

                const auto tDrawCollectStart = std::chrono::steady_clock::now();
                const auto maxProbeCollectBudget = enforceInteractiveProbeBudget
                    ? std::chrono::microseconds(2500)
                    : ((scene->probeKey != 0u && sPrimaryProbeLastKey == scene->probeKey && !sPrimaryProbeWasSparse)
                           ? std::chrono::microseconds(4500)
                           : std::chrono::microseconds(12000));
                const auto budgetOriginTime = enforceInteractiveProbeBudget ? tDrawCollectStart : tProbeStart;
                bool anyDeferredProbeFaces = false;
                for (S32 facePass = 0; facePass < 2 && scene->draws.size() < kFastProbePrimDrawCap; ++facePass)
                {
                    if (facePass > 0 && !anyDeferredProbeFaces)
                    {
                        break;
                    }
                    for (auto it = sFastProbeCands.begin(); it != sFastProbeCands.end() && scene->draws.size() < kFastProbePrimDrawCap; ++it)
                    {
                        if ((enforceInteractiveProbeBudget || !scene->draws.empty()) &&
                            (std::chrono::steady_clock::now() - budgetOriginTime) >= maxProbeCollectBudget)
                        {
                            break;
                        }
                        const LLQuaternion rotation = it->object->getRenderRotation();
                        if (!rotation.isFinite()) continue;
                        const LLDrawable* drawable = it->object->mDrawable.get();
                        const LLVolume* volume = it->object->getVolumeConst();
                        if (!drawable || !volume) continue;
                        const LLVector3 inverseScale(
                            1.0f / it->scale.mV[0],
                            1.0f / it->scale.mV[1],
                            1.0f / it->scale.mV[2]);
                        const S32 faceCount = std::min(volume->getNumVolumeFaces(), static_cast<S32>(it->object->getNumTEs()));
                        constexpr S32 kProbePass1MaxFaces = 8;
                        const S32 fiStart = (facePass == 0) ? 0 : kProbePass1MaxFaces;
                        const S32 fiEnd = (facePass == 0) ? std::min(faceCount, kProbePass1MaxFaces) : faceCount;
                        if (facePass == 0 && faceCount > kProbePass1MaxFaces)
                        {
                            anyDeferredProbeFaces = true;
                        }
                        for (S32 fi = fiStart; fi < fiEnd && scene->draws.size() < kFastProbePrimDrawCap; ++fi)
                        {
                        if (((fi & 3) == 0) &&
                            (enforceInteractiveProbeBudget || !scene->draws.empty()) &&
                            (std::chrono::steady_clock::now() - budgetOriginTime) >= maxProbeCollectBudget)
                        {
                            break;
                        }
                        const U8 teIdx = static_cast<U8>(fi);
                        const LLTextureEntry* entry = it->object->getTE(teIdx);
                        if (!entry) continue;
                        const LLFace* face = (fi < drawable->getNumFaces()) ? drawable->getFace(fi) : nullptr;
                        const LLVolumeFace& geometry = volume->peekVolumeFace(fi);
                        if (geometry.hasWeights() ||
                            geometry.mNumVertices < 3 || geometry.mNumVertices > 6144 ||
                            geometry.mNumIndices < 3 || geometry.mNumIndices > 24576 ||
                            (geometry.mNumIndices % 3) != 0 ||
                            entry->hasMedia() || entry->getTexGen() != LLTextureEntry::TEX_GEN_DEFAULT ||
                            (face && face->isState(LLFace::RIGGED)))
                        {
                            continue;
                        }
                        const std::size_t vertexCount = static_cast<std::size_t>(geometry.mNumVertices);
                        const std::size_t indexCount = static_cast<std::size_t>(geometry.mNumIndices);
                        if (scene->vertices.size() > kFastProbePrimVertCap ||
                            scene->indices.size() > kFastProbePrimIdxCap ||
                            vertexCount > kFastProbePrimVertCap - scene->vertices.size() ||
                            indexCount > kFastProbePrimIdxCap - scene->indices.size())
                        {
                            continue;
                        }

                        const LLGLTFMaterial* material = sanitizeLiveGltfMat(
                            entry->getGLTFRenderMaterial()
                                ? entry->getGLTFRenderMaterial()
                                : entry->getGLTFMaterial());
                        const LLViewerTexture* texture = nullptr;
                        LLColor4 color = entry->getColor();
                        std::array<float, 4> drawEmissiveAndFullbright{0.0f, 0.0f, 0.0f, 0.0f};
                        const auto srgbToLinDraw = [](float v) noexcept -> float {
                            if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
                            const float c = std::clamp(v, 0.0f, 1.0f);
                            return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
                        };
                        LLVector2 uvScale(entry->getScaleS(), entry->getScaleT());
                        LLVector2 uvOffset(entry->getOffsetS(), entry->getOffsetT());
                        float uvRotation = entry->getRotation();
                        if (material)
                        {
                            if (material->mBaseColor.mV[3] < 0.05f ||
                                (material->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND &&
                                 material->mBaseColor.mV[3] < 0.20f &&
                                 !it->object->getReflectionProbeIsMirror()))
                            {
                                continue;
                            }
                            const auto role = LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR;
                            const LLUUID& imageId = material->mTextureId[role];
                            if (material->mAlphaMode != LLGLTFMaterial::ALPHA_MODE_OPAQUE &&
                                isBuiltInInvisibleTexId(imageId))
                            {
                                continue;
                            }
                            if (imageId.notNull())
                            {
                                texture = face ? face->getTexture(LLRender::BASECOLOR_MAP) : nullptr;
                                if (!texture || texture->getID() != imageId)
                                {
                                    texture = LLViewerTextureManager::findFetchedTexture(imageId, TEX_LIST_STANDARD);
                                }
                                if (!texture || texture->getID() != imageId)
                                {
                                    texture = nullptr;
                                }
                            }
                            color = material->mBaseColor;
                            const float emR = (std::isfinite(material->mEmissiveColor.mV[0]) && material->mEmissiveColor.mV[0] > 0.0f) ? material->mEmissiveColor.mV[0] : 0.0f;
                            const float emG = (std::isfinite(material->mEmissiveColor.mV[1]) && material->mEmissiveColor.mV[1] > 0.0f) ? material->mEmissiveColor.mV[1] : 0.0f;
                            const float emB = (std::isfinite(material->mEmissiveColor.mV[2]) && material->mEmissiveColor.mV[2] > 0.0f) ? material->mEmissiveColor.mV[2] : 0.0f;
                            if (std::max({emR, emG, emB}) > 1e-4f)
                            {
                                const float emTexScale = material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].isNull() ? 1.0f : 0.45f;
                                drawEmissiveAndFullbright[0] = std::clamp(emR * emTexScale, 0.0f, 32.0f);
                                drawEmissiveAndFullbright[1] = std::clamp(emG * emTexScale, 0.0f, 32.0f);
                                drawEmissiveAndFullbright[2] = std::clamp(emB * emTexScale, 0.0f, 32.0f);
                            }
                            if (entry->getFullbright())
                            {
                                drawEmissiveAndFullbright[3] = 1.0f;
                            }
                            const auto& transform = material->mTextureTransform[role];
                            uvScale = transform.mScale;
                            uvOffset = transform.mOffset;
                            uvRotation = transform.mRotation;
                        }
                        else
                        {
                            const bool allowGlassOrMirrorAlpha =
                                (color.mV[3] >= 0.20f && color.mV[3] < 0.999f) || it->object->getReflectionProbeIsMirror();
                            if (color.mV[3] < 0.05f || (color.mV[3] < 0.999f && !allowGlassOrMirrorAlpha)) continue;
                            const LLMaterial* legacy = entry->getMaterialParams().get();
                            const auto alphaMode = legacy ? legacy->getDiffuseAlphaMode() : LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT;
                            const U32 pool = face ? face->getPoolType() : 0u;
                            texture = it->object->getTEImage(teIdx);
                            // A wall whose texture has an alpha channel but no holes is filed as a cut-out or as
                            // blended. Without it the picture would look straight through the building.
                            const bool solidInAlphaPool =
                                (pool == LLDrawPool::POOL_ALPHA ||
                                 pool == LLDrawPool::POOL_ALPHA_MASK ||
                                 pool == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK) &&
                                color.mV[3] >= 0.999f &&
                                SceneWorldTexResolver::worldTextureIsSolid(texture);
                            if (alphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND && !allowGlassOrMirrorAlpha &&
                                !solidInAlphaPool)
                            {
                                continue;
                            }
                            if (face && alphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT &&
                                pool != LLDrawPool::POOL_SIMPLE && pool != LLDrawPool::POOL_FULLBRIGHT &&
                                pool != LLDrawPool::POOL_BUMP && pool != LLDrawPool::POOL_MATERIALS &&
                                !(pool == LLDrawPool::POOL_ALPHA && allowGlassOrMirrorAlpha) &&
                                !solidInAlphaPool)
                            {
                                continue;
                            }
                            if (texture != nullptr && isBuiltInInvisibleTexId(texture->getID()))
                            {
                                continue;
                            }
                            // Convert legacy sRGB tint to linear HDR to match probe sourceShader lighting.
                            color.mV[0] = srgbToLinDraw(color.mV[0]);
                            color.mV[1] = srgbToLinDraw(color.mV[1]);
                            color.mV[2] = srgbToLinDraw(color.mV[2]);
                            const bool isLegacyFullbright = entry->getFullbright() || (pool == LLDrawPool::POOL_FULLBRIGHT);
                            const float legacyGlow = std::isfinite(entry->getGlow()) ? std::clamp(entry->getGlow(), 0.0f, 2.0f) : 0.0f;
                            if (isLegacyFullbright)
                            {
                                drawEmissiveAndFullbright[3] = 1.0f;
                            }
                            if (legacyGlow > 1e-4f)
                            {
                                const float glowBoost = legacyGlow * 2.25f;
                                drawEmissiveAndFullbright[0] = std::clamp(color.mV[0] * glowBoost, 0.0f, 32.0f);
                                drawEmissiveAndFullbright[1] = std::clamp(color.mV[1] * glowBoost, 0.0f, 32.0f);
                                drawEmissiveAndFullbright[2] = std::clamp(color.mV[2] * glowBoost, 0.0f, 32.0f);
                            }
                        }
                        if (texture && (texture->getType() == LLViewerTexture::MEDIA_TEXTURE ||
                                        texture->getID() == IMG_INVISIBLE || texture->getID() == IMG_TRANSPARENT))
                        {
                            continue;
                        }
                        if (!uvScale.isFinite() || !uvOffset.isFinite() || !std::isfinite(uvRotation) ||
                            !std::all_of(color.mV, color.mV + 4, [](float c) { return std::isfinite(c); }))
                        {
                            continue;
                        }
                        geometry.open();
                        if (!geometry.mPositions || !geometry.mNormals || !geometry.mTexCoords || !geometry.mIndices)
                        {
                            continue;
                        }
                        if (std::any_of(geometry.mIndices, geometry.mIndices + indexCount,
                                        [vertexCount](U16 index) { return index >= vertexCount; }))
                        {
                            continue;
                        }

                        const std::size_t firstVertex = scene->vertices.size();
                        const float cosine = std::cos(uvRotation);
                        const float sine = std::sin(uvRotation);
                        bool validFaceVerts = true;
                        for (std::size_t vi = 0u; vi < vertexCount; ++vi)
                        {
                            const LLVector3 localPos(geometry.mPositions[vi].getF32ptr());
                            const LLVector3 position = localPos.scaledVec(it->scale) * rotation + it->position;
                            LLVector3 normal = LLVector3(geometry.mNormals[vi].getF32ptr()).scaledVec(inverseScale) * rotation;
                            const LLVector2& uv = geometry.mTexCoords[vi];
                            float u = 0.0f;
                            float v = 0.0f;
                            if (material)
                            {
                                const float s = uv.mV[0] * uvScale.mV[0];
                                const float t = (1.0f - uv.mV[1]) * uvScale.mV[1];
                                u = s * cosine + t * sine + uvOffset.mV[0];
                                v = 1.0f - (-s * sine + t * cosine + uvOffset.mV[1]);
                            }
                            else
                            {
                                const float s = uv.mV[0] - 0.5f;
                                const float t = uv.mV[1] - 0.5f;
                                u = (s * cosine + t * sine) * uvScale.mV[0] + uvOffset.mV[0] + 0.5f;
                                v = (-s * sine + t * cosine) * uvScale.mV[1] + uvOffset.mV[1] + 0.5f;
                            }
                            const float normalLen = normal.normalize();
                            if (!position.isFinite() || !normal.isFinite() || !std::isfinite(normalLen) || normalLen <= 0.0f ||
                                !std::isfinite(u) || !std::isfinite(v))
                            {
                                scene->vertices.resize(firstVertex);
                                validFaceVerts = false;
                                break;
                            }
                            scene->vertices.push_back({
                                {position.mV[0], position.mV[1], position.mV[2]},
                                {normal.mV[0], normal.mV[1], normal.mV[2]},
                                {u, v},
                                {255u, 255u, 255u, 255u}});
                        }
                        if (!validFaceVerts) continue;

                        firedodo_native::CutoverProbeDraw draw{};
                        draw.firstIndex = static_cast<U32>(scene->indices.size());
                        draw.indexCount = static_cast<U32>(indexCount);
                        draw.baseVertex = static_cast<S32>(firstVertex);
                        draw.baseColor = {color.mV[0], color.mV[1], color.mV[2], std::clamp(color.mV[3], 0.0f, 1.0f)};
                        draw.emissiveAndFullbright = drawEmissiveAndFullbright;
                        if (texture)
                        {
                            draw.textureKey = texture->getNativeCopyTextureResource();
                            if (draw.textureKey == 0u)
                            {
                                draw.textureKey = reinterpret_cast<std::uintptr_t>(texture);
                            }
                        }
                        scene->indices.insert(scene->indices.end(), geometry.mIndices, geometry.mIndices + indexCount);
                        scene->draws.push_back(draw);
                        noteWatchedObject(it->object, [](auto& witness) { ++witness.primitiveDraws; });
                        }
                    }
                }

                // Wave B (3.6): Include local terrain heightfield & water color in reflection probe cubemap captures
                {
                    constexpr U32 kProbeTerrGrid = 9u;
                    const U32 terrVertCount = kProbeTerrGrid * kProbeTerrGrid;
                    const U32 terrIdxCount = (kProbeTerrGrid - 1u) * (kProbeTerrGrid - 1u) * 6u;
                    if (scene->draws.size() + 2u <= kFastProbeDrawCap &&
                        scene->vertices.size() + terrVertCount + 4u <= kFastProbeVertCap &&
                        scene->indices.size() + terrIdxCount + 6u <= kFastProbeIdxCap)
                    {
                        const LLVector3 regOrigin = probeRegion->getOriginAgent();
                        LLSurface& land = const_cast<LLViewerRegion*>(probeRegion)->getLand();
                        LLVLComposition* comp = const_cast<LLViewerRegion*>(probeRegion)->getComposition();
                        const float span = std::clamp(scene->farClip, 32.0f, 96.0f);
                        const float step = (2.0f * span) / static_cast<float>(kProbeTerrGrid - 1u);
                        const std::size_t firstTerrVert = scene->vertices.size();
                        const std::size_t firstTerrIdx = scene->indices.size();
                        float minTerrZ = 1e30f;
                        std::array<float, 3> terrTint = {0.36f, 0.38f, 0.30f};
                        if (!sFrameTerrainRegions.empty())
                        {
                            const auto& tr0 = sFrameTerrainRegions[0];
                            terrTint = {
                                std::clamp(0.5f * (tr0.baseColorFactor[0][0] + tr0.baseColorFactor[1][0]) * 0.45f, 0.08f, 0.85f),
                                std::clamp(0.5f * (tr0.baseColorFactor[0][1] + tr0.baseColorFactor[1][1]) * 0.48f, 0.08f, 0.85f),
                                std::clamp(0.5f * (tr0.baseColorFactor[0][2] + tr0.baseColorFactor[1][2]) * 0.40f, 0.08f, 0.85f)};
                        }
                        std::uint64_t terrTexKey = 0u;
                        if (comp)
                        {
                            const LLUUID detId1 = comp->getDetailAssetID(1);
                            if (detId1.notNull())
                            {
                                if (LLViewerFetchedTexture* det1 = LLViewerTextureManager::findFetchedTexture(detId1, TEX_LIST_STANDARD))
                                {
                                    terrTexKey = det1->getNativeCopyTextureResource();
                                    if (terrTexKey == 0u) terrTexKey = reinterpret_cast<std::uintptr_t>(det1);
                                    terrTint = {1.0f, 1.0f, 1.0f};
                                }
                            }
                        }
                        const float regW = std::max(256.0f, probeRegion->getWidth());
                        for (U32 gy = 0u; gy < kProbeTerrGrid; ++gy)
                        {
                            for (U32 gx = 0u; gx < kProbeTerrGrid; ++gx)
                            {
                                const float wx = scene->origin[0] - span + static_cast<float>(gx) * step;
                                const float wy = scene->origin[1] - span + static_cast<float>(gy) * step;
                                const float rx = std::clamp(wx - regOrigin.mV[0], 0.0f, regW - 0.01f);
                                const float ry = std::clamp(wy - regOrigin.mV[1], 0.0f, regW - 0.01f);
                                const float wz = land.resolveHeightRegion(rx, ry);
                                const float safeZ = std::isfinite(wz) ? wz : 20.0f;
                                minTerrZ = std::min(minTerrZ, safeZ);
                                LLVector3 nrm = land.resolveNormalGlobal(LLVector3d(
                                    probeRegion->getOriginGlobal().mdV[0] + rx,
                                    probeRegion->getOriginGlobal().mdV[1] + ry,
                                    0.0));
                                if (!nrm.isFinite() || nrm.normalize() < 1e-4f) nrm.setVec(0.0f, 0.0f, 1.0f);
                                scene->vertices.push_back({
                                    {wx, wy, safeZ},
                                    {nrm.mV[0], nrm.mV[1], nrm.mV[2]},
                                    {rx * (1.0f / 16.0f), ry * (1.0f / 16.0f)},
                                    {255u, 255u, 255u, 255u}});
                            }
                        }
                        for (U32 gy = 0u; gy + 1u < kProbeTerrGrid; ++gy)
                        {
                            for (U32 gx = 0u; gx + 1u < kProbeTerrGrid; ++gx)
                            {
                                const U32 i00 = gy * kProbeTerrGrid + gx;
                                const U32 i10 = i00 + 1u;
                                const U32 i01 = (gy + 1u) * kProbeTerrGrid + gx;
                                const U32 i11 = i01 + 1u;
                                scene->indices.push_back(i00); scene->indices.push_back(i10); scene->indices.push_back(i11);
                                scene->indices.push_back(i00); scene->indices.push_back(i11); scene->indices.push_back(i01);
                            }
                        }
                        firedodo_native::CutoverProbeDraw terrDraw{};
                        terrDraw.firstIndex = static_cast<U32>(firstTerrIdx);
                        terrDraw.indexCount = terrIdxCount;
                        terrDraw.baseVertex = static_cast<S32>(firstTerrVert);
                        terrDraw.textureKey = terrTexKey;
                        terrDraw.baseColor = {terrTint[0], terrTint[1], terrTint[2], 1.0f};
                        scene->draws.push_back(terrDraw);

                        if (waterHeight > minTerrZ - 0.05f &&
                            scene->origin[2] >= waterHeight - 0.25f &&
                            scene->origin[2] <= waterHeight + 48.0f)
                        {
                            const auto srgbToLinProbe = [](float v) noexcept -> float {
                                if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
                                const float c = std::clamp(v, 0.0f, 1.0f);
                                return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
                            };
                            const std::size_t firstWaterV = scene->vertices.size();
                            const std::size_t firstWaterI = scene->indices.size();
                            const float x0 = scene->origin[0] - span;
                            const float x1 = scene->origin[0] + span;
                            const float y0 = scene->origin[1] - span;
                            const float y1 = scene->origin[1] + span;
                            scene->vertices.push_back({{x0, y0, waterHeight}, {0.f, 0.f, 1.f}, {0.f, 0.f}, {255u, 255u, 255u, 255u}});
                            scene->vertices.push_back({{x1, y0, waterHeight}, {0.f, 0.f, 1.f}, {1.f, 0.f}, {255u, 255u, 255u, 255u}});
                            scene->vertices.push_back({{x1, y1, waterHeight}, {0.f, 0.f, 1.f}, {1.f, 1.f}, {255u, 255u, 255u, 255u}});
                            scene->vertices.push_back({{x0, y1, waterHeight}, {0.f, 0.f, 1.f}, {0.f, 1.f}, {255u, 255u, 255u, 255u}});
                            scene->indices.insert(scene->indices.end(), {0u, 1u, 2u, 0u, 2u, 3u});
                            firedodo_native::CutoverProbeDraw wDraw{};
                            wDraw.firstIndex = static_cast<U32>(firstWaterI);
                            wDraw.indexCount = 6u;
                            wDraw.baseVertex = static_cast<S32>(firstWaterV);
                            // CutoverProbeRuntime shades in linear space; convert sRGB EEP water fog
                            // without additive neon bias so legacy glass never picks up a bright cyan/green tint.
                            wDraw.baseColor = {
                                std::clamp(srgbToLinProbe(sCachedWaterFogColor[0]) * 0.65f, 0.002f, 0.25f),
                                std::clamp(srgbToLinProbe(sCachedWaterFogColor[1]) * 0.65f, 0.004f, 0.25f),
                                std::clamp(srgbToLinProbe(sCachedWaterFogColor[2]) * 0.65f, 0.006f, 0.28f),
                                1.0f};
                            scene->draws.push_back(wDraw);
                        }
                    }
                }

                if (scene->draws.empty()) return {};

                // Populate up to CutoverProbeScene::maxLights (24) closest/brightest local punctual lights
                // affecting this probe volume so indoor rooms/clubs with colored point & spot lights capture
                // rich walls/ceilings/floors instead of pitch-black reflections.
                scene->lights.clear();
                if (sFramePunctualLights && !sFramePunctualLights->empty())
                {
                    struct ProbeLightRank
                    {
                        float score = 0.0f;
                        firedodo_native::CutoverProbeLight light{};
                    };
                    static thread_local std::vector<ProbeLightRank> sProbeLightRanks;
                    sProbeLightRanks.clear();
                    sProbeLightRanks.reserve(sFramePunctualLights->size());
                    const float probeReach = std::max(scene->radius, maxCaptureDist);
                    for (const auto& pl : *sFramePunctualLights)
                    {
                        const float lRad = pl.posCamRelAndRadius[3];
                        if (!std::isfinite(lRad) || lRad <= 0.05f) continue;
                        const float wx = pl.posCamRelAndRadius[0] + camOriginArr[0];
                        const float wy = pl.posCamRelAndRadius[1] + camOriginArr[1];
                        const float wz = pl.posCamRelAndRadius[2] + camOriginArr[2];
                        if (!std::isfinite(wx) || !std::isfinite(wy) || !std::isfinite(wz)) continue;
                        const float dx = wx - scene->origin[0];
                        const float dy = wy - scene->origin[1];
                        const float dz = wz - scene->origin[2];
                        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                        if (!std::isfinite(d) || (d - lRad) > probeReach) continue;
                        const float lr = std::isfinite(pl.colorLinearAndFalloff[0]) ? std::max(0.0f, pl.colorLinearAndFalloff[0]) : 0.0f;
                        const float lg = std::isfinite(pl.colorLinearAndFalloff[1]) ? std::max(0.0f, pl.colorLinearAndFalloff[1]) : 0.0f;
                        const float lb = std::isfinite(pl.colorLinearAndFalloff[2]) ? std::max(0.0f, pl.colorLinearAndFalloff[2]) : 0.0f;
                        const float luma = std::max({lr, lg, lb});
                        if (luma <= 1e-4f) continue;
                        const float falloff = std::isfinite(pl.colorLinearAndFalloff[3])
                            ? std::clamp(pl.colorLinearAndFalloff[3], 0.0f, 4.0f)
                            : 1.0f;
                        const float sdx = std::isfinite(pl.spotDirAndCosCutoff[0]) ? pl.spotDirAndCosCutoff[0] : 0.0f;
                        const float sdy = std::isfinite(pl.spotDirAndCosCutoff[1]) ? pl.spotDirAndCosCutoff[1] : 0.0f;
                        const float sdz = std::isfinite(pl.spotDirAndCosCutoff[2]) ? pl.spotDirAndCosCutoff[2] : -1.0f;
                        const float scos = std::isfinite(pl.spotDirAndCosCutoff[3]) ? pl.spotDirAndCosCutoff[3] : -2.0f;
                        ProbeLightRank r{};
                        r.score = (luma * lRad) / std::max(1.0f, d);
                        r.light.posAndRadius = {wx, wy, wz, lRad};
                        r.light.colorLinearAndFalloff = {lr, lg, lb, falloff};
                        r.light.spotDirAndCosCutoff = {sdx, sdy, sdz, scos};
                        sProbeLightRanks.push_back(r);
                    }
                    if (sProbeLightRanks.size() > firedodo_native::CutoverProbeScene::maxLights)
                    {
                        std::partial_sort(
                            sProbeLightRanks.begin(),
                            sProbeLightRanks.begin() + firedodo_native::CutoverProbeScene::maxLights,
                            sProbeLightRanks.end(),
                            [](const ProbeLightRank& a, const ProbeLightRank& b) noexcept {
                                return a.score > b.score;
                            });
                        sProbeLightRanks.resize(firedodo_native::CutoverProbeScene::maxLights);
                    }
                    scene->lights.reserve(sProbeLightRanks.size());
                    for (const auto& r : sProbeLightRanks)
                    {
                        scene->lights.push_back(r.light);
                    }
                }
                bool updatedExistingProbeCache = false;
                for (auto& cp : sCachedProbeScenes)
                {
                    if (cp.probeKey == scene->probeKey && cp.regionHandle == probeRegionHandle)
                    {
                        cp.capturedOrigin = scene->origin;
                        cp.capturedRadius = scene->radius;
                        cp.capturedFrame = frameNum;
                        cp.capturedStaticArenaGen = curProbeStaticGen;
                        cp.capturedNumObjects = curProbeNumObjects;
                        cp.capturedDeadObjects = curProbeDeadObjects;
                        cp.capturedLightingHash = curProbeLightingHash;
                        cp.scene = scene;
                        updatedExistingProbeCache = true;
                        break;
                    }
                }
                if (!updatedExistingProbeCache)
                {
                    if (sCachedProbeScenes.size() >= 16u)
                    {
                        std::size_t oldestIdx = 0u;
                        for (std::size_t ci = 1u; ci < sCachedProbeScenes.size(); ++ci)
                        {
                            if (sCachedProbeScenes[ci].capturedFrame < sCachedProbeScenes[oldestIdx].capturedFrame)
                            {
                                oldestIdx = ci;
                            }
                        }
                        sCachedProbeScenes[oldestIdx] = CachedFastProbeEntry{
                            scene->probeKey,
                            probeRegionHandle,
                            scene->origin,
                            scene->radius,
                            frameNum,
                            curProbeStaticGen,
                            curProbeNumObjects,
                            curProbeDeadObjects,
                            curProbeLightingHash,
                            scene};
                    }
                    else
                    {
                        sCachedProbeScenes.push_back(CachedFastProbeEntry{
                            scene->probeKey,
                            probeRegionHandle,
                            scene->origin,
                            scene->radius,
                            frameNum,
                            curProbeStaticGen,
                            curProbeNumObjects,
                            curProbeDeadObjects,
                            curProbeLightingHash,
                            scene});
                    }
                }
                if (seedRow) seedRow->collected = true;
                return scene;
            };

            auto sanitizeProbeVec3 = [](const std::array<float, 3>& value, const std::array<float, 3>& fallback) noexcept -> std::array<float, 3> {
                return (std::isfinite(value[0]) && std::isfinite(value[1]) && std::isfinite(value[2]))
                    ? value
                    : fallback;
            };
            auto assignSanitizedProbeLighting = [&](firedodo_native::CutoverProbeScene& dst) noexcept {
                dst.sunDirection = sanitizeProbeVec3(sCachedSunDirection, {0.351123f, 0.451444f, 0.822632f});
                dst.sunColor = sanitizeProbeVec3(sCachedProbeLinearSun, {0.32f, 0.34f, 0.40f});
                dst.ambient = sanitizeProbeVec3(sCachedProbeLinearAmb, {0.42f, 0.43f, 0.45f});
                dst.skyColor = sanitizeProbeVec3(sCachedProbeLinearSky, {0.75f, 0.84f, 1.12f});
                auto srgbChToLin = [](float v) noexcept -> float {
                    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
                    const float c = std::clamp(v, 0.0f, 5.0f);
                    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
                };
                const float rawSignedHdr = in.eepSunColorAndIntensity[3];
                const float skyHdr = std::isfinite(rawSignedHdr) ? std::max(std::fabs(rawSignedHdr), 0.05f) : 1.0f;
                const bool sunUp = (!std::isfinite(rawSignedHdr) || rawSignedHdr >= 0.0f);
                const auto& dl = st.weatherDaylight;
                dst.skyZenithAndOvercast = {
                    srgbChToLin(in.eepSkyZenithAndMoon[0]) * skyHdr,
                    srgbChToLin(in.eepSkyZenithAndMoon[1]) * skyHdr,
                    srgbChToLin(in.eepSkyZenithAndMoon[2]) * skyHdr,
                    std::clamp(dl.closed, 0.0f, 1.0f)};
                dst.skyHorizonAndSunUp = {
                    srgbChToLin(in.eepSkyHorizonAndHaze[0]) * skyHdr,
                    srgbChToLin(in.eepSkyHorizonAndHaze[1]) * skyHdr,
                    srgbChToLin(in.eepSkyHorizonAndHaze[2]) * skyHdr,
                    sunUp ? 1.0f : 0.0f};
                dst.skyCloudColorAndCov = {
                    srgbChToLin(in.eepCloudColorAndDensity[0]) * skyHdr,
                    srgbChToLin(in.eepCloudColorAndDensity[1]) * skyHdr,
                    srgbChToLin(in.eepCloudColorAndDensity[2]) * skyHdr,
                    std::isfinite(in.eepCloudColorAndDensity[3])
                        ? std::clamp(in.eepCloudColorAndDensity[3], 0.0f, 1.0f)
                        : 0.0f};
                const float skySum =
                    dst.skyZenithAndOvercast[0] + dst.skyZenithAndOvercast[1] + dst.skyZenithAndOvercast[2] +
                    dst.skyHorizonAndSunUp[0] + dst.skyHorizonAndSunUp[1] + dst.skyHorizonAndSunUp[2];
                const bool skyDomeValid = (skySum > 1e-4f) || (dl.closed > 1e-3f);
                dst.skyOvercastDaylightAndValid = {
                    std::max(0.0f, dl.onWhite[0]),
                    std::max(0.0f, dl.onWhite[1]),
                    std::max(0.0f, dl.onWhite[2]),
                    skyDomeValid ? 1.0f : 0.0f};
            };

            if (wantPrimaryProbeCapture)
            {
                std::uint64_t candKey = 0u;
                std::array<float, 3> candOrigin{0.0f, 0.0f, 0.0f};
                float candRadius = 32.0f;
                float candNear = 0.1f;
                float candFar = 64.0f;
                if (resolvePrimaryProbeAnchor(candKey, candOrigin, candRadius, candNear, candFar))
                {
                    const float pdx = candOrigin[0] - sPrimaryProbeLastOrigin[0];
                    const float pdy = candOrigin[1] - sPrimaryProbeLastOrigin[1];
                    const float pdz = candOrigin[2] - sPrimaryProbeLastOrigin[2];
                    const float pMoveSq = pdx * pdx + pdy * pdy + pdz * pdz;
                    const bool primaryUnchanged =
                        (sPrimaryProbeLastKey == candKey) &&
                        (sPrimaryProbeLastRegion == probeRegionHandle) &&
                        !sPrimaryProbeWasSparse &&
                        (pMoveSq <= (2.0f * 2.0f)) &&
                        (sPrimaryProbeLastStaticGen == curProbeStaticGen) &&
                        (std::abs(sPrimaryProbeLastNumObjs - curProbeNumObjects) <= 32) &&
                        (sPrimaryProbeLastDeadObjs == curProbeDeadObjects) &&
                        (sPrimaryProbeLastLightHash == curProbeLightingHash);
                    if (!primaryUnchanged)
                    {
                        const bool primaryHasCachedGpuCube =
                            (sLocalProbeSeedProof == nullptr) &&
                            firedodo_d3d12_cutover::firedodoHasCachedProbePublication(candKey, probeRegionHandle);
                        if (primaryHasCachedGpuCube)
                        {
                            auto fastBindScene = std::make_shared<firedodo_native::CutoverProbeScene>();
                            fastBindScene->probeKey = candKey;
                            fastBindScene->origin = candOrigin;
                            fastBindScene->radius = std::max(0.5f, candRadius);
                            fastBindScene->nearClip = std::max(0.1f, candNear);
                            fastBindScene->farClip = std::max(fastBindScene->nearClip + 1.0f, candFar);
                            probeScene = std::move(fastBindScene);
                            sPrimaryProbeLastKey = candKey;
                            sPrimaryProbeLastOrigin = candOrigin;
                            sPrimaryProbeLastRegion = probeRegionHandle;
                            sPrimaryProbeLastStaticGen = curProbeStaticGen;
                            sPrimaryProbeLastNumObjs = curProbeNumObjects;
                            sPrimaryProbeLastDeadObjs = curProbeDeadObjects;
                            sPrimaryProbeLastLightHash = curProbeLightingHash;
                            sPrimaryProbeWasSparse = false;
                        }
                        else if (!(enforceInteractiveProbeBudget && probeCamMoving && frameNum > 300u))
                        {
                            for (auto itCp = sCachedProbeScenes.begin(); itCp != sCachedProbeScenes.end(); ++itCp)
                            {
                                if (itCp->probeKey == candKey && itCp->regionHandle == probeRegionHandle)
                                {
                                    const float cdx = itCp->capturedOrigin[0] - candOrigin[0];
                                    const float cdy = itCp->capturedOrigin[1] - candOrigin[1];
                                    const float cdz = itCp->capturedOrigin[2] - candOrigin[2];
                                    if ((cdx * cdx + cdy * cdy + cdz * cdz) > (2.0f * 2.0f) ||
                                        itCp->capturedStaticArenaGen != curProbeStaticGen ||
                                        std::abs(itCp->capturedNumObjects - curProbeNumObjects) > 32 ||
                                        itCp->capturedDeadObjects != curProbeDeadObjects ||
                                        itCp->capturedLightingHash != curProbeLightingHash)
                                    {
                                        sCachedProbeScenes.erase(itCp);
                                    }
                                    break;
                                }
                            }
                            probeScene = collectFastLocalProbeScene(candKey, candOrigin, candRadius, candNear, candFar);
                            if (probeScene)
                            {
                                assignSanitizedProbeLighting(*probeScene);
                                sPrimaryProbeLastKey = candKey;
                                sPrimaryProbeLastOrigin = candOrigin;
                                sPrimaryProbeLastRegion = probeRegionHandle;
                                sPrimaryProbeLastStaticGen = curProbeStaticGen;
                                sPrimaryProbeLastNumObjs = curProbeNumObjects;
                                sPrimaryProbeLastDeadObjs = curProbeDeadObjects;
                                sPrimaryProbeLastLightHash = curProbeLightingHash;
                                sPrimaryProbeWasSparse = (probeScene->draws.size() <= 4u);
                            }
                            else
                            {
                                sPrimaryProbeWasSparse = true;
                                LL_INFOS("Firedodo") << "D3D12LocalProbe stage=noGeometry" << LL_ENDL;
                            }
                        }
                    }
                }
                else
                {
                    LL_INFOS("Firedodo") << "D3D12LocalProbe stage=noGeometry" << LL_ENDL;
                }
            }
            if (multiSlotToCapture >= 0 &&
                !(enforceInteractiveProbeBudget && needRefreshProbeStaticDigest) &&
                !harvPostProbeBudgetExpired())
            {
                const std::size_t mIdx = static_cast<std::size_t>(multiSlotToCapture);
                auto& targetSlot = plannedMultiProbes[mIdx];
                const bool multiHasCachedGpuCube =
                    (sLocalProbeSeedProof == nullptr) &&
                    firedodo_d3d12_cutover::firedodoHasCachedProbePublication(targetSlot.probeKey, probeRegionHandle);
                if (multiHasCachedGpuCube)
                {
                    auto fastBindScene = std::make_shared<firedodo_native::CutoverProbeScene>();
                    fastBindScene->probeKey = targetSlot.probeKey;
                    fastBindScene->origin = targetSlot.originWorld;
                    fastBindScene->radius = std::max(0.5f, targetSlot.radius);
                    fastBindScene->nearClip = std::max(0.1f, targetSlot.nearClip);
                    fastBindScene->farClip = std::max(fastBindScene->nearClip + 1.0f, targetSlot.farClip);
                    targetSlot.capturedScene = std::move(fastBindScene);
                    sMultiProbeSlotKeys[mIdx] = targetSlot.probeKey;
                    sMultiProbeSlotFrames[mIdx] = frameNum;
                    sMultiProbeSlotSparse[mIdx] = false;
                    sMultiProbeSlotOrigins[mIdx] = targetSlot.originWorld;
                    sMultiProbeSlotStaticGen[mIdx] = curProbeStaticGen;
                    sMultiProbeSlotNumObjs[mIdx] = curProbeNumObjects;
                    sMultiProbeSlotDeadObjs[mIdx] = curProbeDeadObjects;
                    sMultiProbeSlotLightHash[mIdx] = curProbeLightingHash;
                    sLastMultiProbeCaptureFrame = frameNum;
                }
                else if (!(enforceInteractiveProbeBudget && probeCamMoving && frameNum > 300u))
                {
                    for (auto itCp = sCachedProbeScenes.begin(); itCp != sCachedProbeScenes.end(); ++itCp)
                    {
                        if (itCp->probeKey == targetSlot.probeKey && itCp->regionHandle == probeRegionHandle)
                        {
                            const float cdx = itCp->capturedOrigin[0] - targetSlot.originWorld[0];
                            const float cdy = itCp->capturedOrigin[1] - targetSlot.originWorld[1];
                            const float cdz = itCp->capturedOrigin[2] - targetSlot.originWorld[2];
                            if ((cdx * cdx + cdy * cdy + cdz * cdz) > (2.0f * 2.0f) ||
                                itCp->capturedStaticArenaGen != curProbeStaticGen ||
                                std::abs(itCp->capturedNumObjects - curProbeNumObjects) > 32 ||
                                itCp->capturedDeadObjects != curProbeDeadObjects ||
                                itCp->capturedLightingHash != curProbeLightingHash)
                            {
                                sCachedProbeScenes.erase(itCp);
                            }
                            break;
                        }
                    }
                    auto mpScene = collectFastLocalProbeScene(
                        targetSlot.probeKey,
                        targetSlot.originWorld,
                        targetSlot.radius,
                        targetSlot.nearClip,
                        targetSlot.farClip);
                    const bool capturedSparse = (!mpScene || mpScene->draws.size() <= 4u);
                    if (mpScene)
                    {
                        assignSanitizedProbeLighting(*mpScene);
                        targetSlot.capturedScene = std::move(mpScene);
                    }
                    sMultiProbeSlotKeys[mIdx] = targetSlot.probeKey;
                    sMultiProbeSlotFrames[mIdx] = frameNum;
                    sMultiProbeSlotSparse[mIdx] = capturedSparse;
                    sMultiProbeSlotOrigins[mIdx] = targetSlot.originWorld;
                    sMultiProbeSlotStaticGen[mIdx] = curProbeStaticGen;
                    sMultiProbeSlotNumObjs[mIdx] = curProbeNumObjects;
                    sMultiProbeSlotDeadObjs[mIdx] = curProbeDeadObjects;
                    sMultiProbeSlotLightHash[mIdx] = curProbeLightingHash;
                    sLastMultiProbeCaptureFrame = frameNum;
                }
            }
        }
        catch (...)
        {
            probeScene.reset();
            LL_WARNS("Firedodo") << "D3D12LocalProbe stage=collectException" << LL_ENDL;
        }
    }
    }
} // namespace firedodo_d3d12_scene
